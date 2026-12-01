#include "changer.h"

#include <Arduino.h>
#include <algorithm>
#include "esp_timer.h"

namespace ec {
namespace {

constexpr int64_t secondUs = 1000000;
constexpr int64_t replyTimeoutUs = 250000;
RTC_DATA_ATTR bool batteryDisconnected = true;

uint8_t encodeBcd(uint32_t value) {
  value %= 100;
  return ((value / 10) << 4) | (value % 10);
}

bool decodeBcd(uint8_t encoded, uint8_t &value) {
  const uint8_t tens = encoded >> 4;
  const uint8_t ones = encoded & 15;
  if (tens > 9 || ones > 9) {
    return false;
  }
  value = 10 * tens + ones;
  return true;
}

#ifdef EC_BUS_TRACE
void trace(char direction, const Packet &packet) {
  if (Serial.availableForWrite() >= 32) {
    Serial.printf("%c %u-%u-%u-%u-%u\n", direction, unsigned(packet.priority()),
                  unsigned(packet.address()), unsigned(packet.payload(0)),
                  unsigned(packet.payload(1)), unsigned(packet.payload(2)));
  }
}
#else
void trace(char, const Packet &) {}
#endif

Packet trackFrame(uint8_t track) {
  const uint8_t bcd = encodeBcd(track);
  return Packet::make(2, 26, 49 | ((bcd & 1) << 7), bcd >> 1);
}

}  // namespace

void Changer::runOnce(int64_t deadline) {
  ReceivedFrame frame;
  if (bus_.waitForEvent(std::min(deadline, nextDeadline()), frame)) {
    handle(frame.packet, frame.endedAt);
    trace('<', frame.packet);
  }
  serviceReplies(esp_timer_get_time());
}

bool Changer::schedule(ReplyKind kind, int64_t now, std::initializer_list<Step> steps) {
  if (steps.size() == 0 || steps.size() > Reply::maxSteps) {
    return false;
  }
  for (Reply &reply : replies_) {
    if (!reply.active()) {
      std::copy(steps.begin(), steps.end(), reply.steps);
      reply.kind = kind;
      reply.count = steps.size();
      reply.next = 0;
      reply.due = now + int64_t(reply.steps[0].delayMs) * 1000;
      return true;
    }
  }
  return false;
}

int64_t Changer::nextDeadline() const {
  const int64_t ready = bus_.transmitAt();
  int64_t deadline = noDeadline;
  for (const Reply &reply : replies_) {
    if (reply.active()) {
      const int64_t sendOrExpire = std::min(std::max(reply.due, ready),
                                           reply.due + replyTimeoutUs);
      deadline = std::min(deadline, sendOrExpire);
    }
  }
  if (playback_ == Playback::Playing) {
    deadline = std::min(deadline, std::max(nextHeartbeat_, ready));
  }
  return deadline;
}

void Changer::finishReply(Reply &reply, bool sent, int64_t now) {
  reply.count = 0;
  if (reply.kind == ReplyKind::Presence && sent) {
    if (presenceStage_ == 0) {
      batteryDisconnected = false;
    }
    if (presenceStage_ < 2) {
      ++presenceStage_;
    }
  } else if (reply.kind == ReplyKind::StartPlayback) {
    if (sent) {
      playback_ = Playback::Playing;
      displayedMinute_ = positionSeconds_ / 60;
      positionAt_ = now;
      nextHeartbeat_ = now + secondUs;
    } else {
      stopPlayback(now);
    }
  }
}

void Changer::serviceReplies(int64_t now) {
  Reply *due = nullptr;
  for (Reply &reply : replies_) {
    if (!reply.active()) {
      continue;
    }
    if (now >= reply.due + replyTimeoutUs) {
      finishReply(reply, false, now);
    } else if (reply.due <= now && (!due || reply.due < due->due)) {
      due = &reply;
    }
  }
  if (now < bus_.transmitAt()) {
    return;
  }
  if (due) {
    Packet packet = due->steps[due->next].packet;
    if (due->kind == ReplyKind::StartPlayback && packet.priority() == 2) {
      // A track or seek command may have arrived during the startup delay.
      switch (packet.payload(0)) {
        case 177: packet = trackFrame(currentTrack_); break;
        case 65: packet = Packet::make(2, 26, 65, encodeBcd(positionSeconds_ / 60)); break;
        case 73: packet = Packet::make(2, 26, 73, encodeBcd(positionSeconds_ % 60)); break;
      }
    }
    if (testPlayback_ && due->kind == ReplyKind::StatusQuery && due->next == 1) {
      // A page command can change playback between the steps of this reply.
      if (playback_ == Playback::Playing) {
        packet = Packet::make(1, 26, 129, 1);
      } else if (playback_ == Playback::Paused) {
        packet = Packet::make(1, 26, 129, 4);
      }
    }
    const Bus::SendResult result = bus_.send(packet);
    if (result == Bus::SendResult::Deferred) {
      return;
    }
    const int64_t completedAt = esp_timer_get_time();
    if (result == Bus::SendResult::Failed) {
      Serial.println("E&C transmitter stopped after an RMT error");
      finishReply(*due, false, completedAt);
      stopPlayback(completedAt);
      return;
    }
    trace('>', packet);
    if (++due->next == due->count) {
      finishReply(*due, true, completedAt);
    } else {
      due->due = completedAt + int64_t(due->steps[due->next].delayMs) * 1000;
    }
    return;
  }

  if (playback_ == Playback::Playing && now >= nextHeartbeat_) {
    const uint32_t seconds = playbackSeconds(now);
    const uint32_t minute = seconds / 60;
    const bool minuteChanged = minute != displayedMinute_;
    const Packet heartbeat = Packet::make(2, 26, minuteChanged ? 65 : 73,
                                          encodeBcd(minuteChanged ? minute : seconds % 60));
    const Bus::SendResult result = bus_.send(heartbeat);
    if (result == Bus::SendResult::Sent) {
      displayedMinute_ = minute;
      // Skip missed updates and stay aligned to the playback clock.
      nextHeartbeat_ = positionAt_ + ((now - positionAt_) / secondUs + 1) * secondUs;
      trace('>', heartbeat);
    } else if (result == Bus::SendResult::Failed) {
      Serial.println("E&C transmitter stopped after an RMT error");
      stopPlayback(now);
    }
  }
}

void Changer::stopPlayback(int64_t now) {
  positionSeconds_ = playbackSeconds(now);
  playback_ = Playback::Stopped;
  receivedSeekParts_ = 0;
  for (Reply &reply : replies_) {
    if (reply.kind == ReplyKind::StartPlayback || reply.kind == ReplyKind::TestPlaybackStatus) {
      reply.count = 0;
    }
  }
}

void Changer::setTestPlayback(bool play, int64_t now) {
  if (!testPlayback_ || (play && (!testPlaybackAllowed() || playback_ == Playback::Playing)) ||
      (!play && playback_ != Playback::Playing && playback_ != Playback::Starting)) {
    return;
  }
  stopPlayback(now);
  if (play) {
    playback_ = Playback::Playing;
    displayedMinute_ = positionSeconds_ / 60;
    positionAt_ = now;
    nextHeartbeat_ = now + secondUs;
    schedule(ReplyKind::TestPlaybackStatus, now, {{0, 1, 129, 1}});
  } else {
    playback_ = Playback::Paused;
    schedule(ReplyKind::TestPlaybackStatus, now, {{0, 1, 129, 4}});
  }
}

uint32_t Changer::playbackSeconds(int64_t now) const {
  return positionSeconds_ +
         (playback_ == Playback::Playing && now > positionAt_ ? (now - positionAt_) / secondUs : 0);
}

void Changer::seek(bool minutes, uint8_t bcd, int64_t now) {
  const size_t index = minutes ? 1 : 0;
  uint8_t value;
  if (!decodeBcd(bcd, value) || (!minutes && value > 59)) {
    receivedSeekParts_ = 0;
    return;
  }
  if (now - seekUpdatedAt_ > secondUs) {
    receivedSeekParts_ = 0;
  }
  seekUpdatedAt_ = now;
  seekParts_[index] = value;
  receivedSeekParts_ |= 1 << index;
  if (receivedSeekParts_ == 3) {
    positionSeconds_ = seekParts_[1] * 60u + seekParts_[0];
    positionAt_ = now;
    nextHeartbeat_ = now + secondUs;
    receivedSeekParts_ = 0;
  }
}

void Changer::handle(const Packet &packet, int64_t now) {
  const uint8_t first = packet.payload(0);
  const uint8_t second = packet.payload(1);
  const uint8_t third = packet.payload(2);
  if (packet.priority() == 1 && packet.address() == 40 && first == 63) {
    const bool accessoryOn = second & 4;
    accessoryReported_ = true;
    if (!accessoryOn) {
      stopPlayback(now);
      if (accessoryOn_) {
        presenceStage_ = 0;
        for (Reply &reply : replies_) {
          reply.count = 0;
        }
      }
    }
    accessoryOn_ = accessoryOn;
    return;
  }
  if (packet.priority() != 3) {
    return;
  }
  if (packet.address() == 44) {
    if (first == 3) {  // No auxiliary audio selected.
      stopPlayback(now);
    } else if (first == 99 && playback_ == Playback::Stopped &&
               (!testPlayback_ || testPlaybackAllowed())) {
      // Two done-seeking replies, then playing, track 1, and 00:00.
      if (schedule(ReplyKind::StartPlayback, now,
                   {{10, 1, 129, 4}, {80, 1, 129, 4}, {1500, 1, 129, 1},
                    {20, 2, 177}, {15, 2, 65}, {15, 2, 73}})) {
        playback_ = Playback::Starting;
        currentTrack_ = 1;
        positionSeconds_ = 0;
        receivedSeekParts_ = 0;
      }
    }
    return;
  }
  if (packet.address() != 30) {
    return;
  }

  switch (first) {
    case 153:
      if (second == 0) {  // Module presence.
        for (const Reply &reply : replies_) {
          if (reply.active() && reply.kind == ReplyKind::Presence) {
            return;
          }
        }
        if (presenceStage_ == 0 && batteryDisconnected) {
          schedule(ReplyKind::Presence, now,
                   {{0, 1, 9, 192, 1}, {30, 1, 1, 132}, {30, 1, 1, 4}});
        } else if (presenceStage_ == 0) {
          schedule(ReplyKind::Presence, now, {{0, 1, 9, 192, 1}, {30, 1, 1, 64}});
        } else if (presenceStage_ == 1) {
          schedule(ReplyKind::Presence, now, {{0, 1, 137, 192, 1}, {30, 1, 1, 64}});
        } else {
          schedule(ReplyKind::Presence, now, {{0, 1, 137, 80, 1}});
        }
      } else if (second == 63) {  // Upload the synthetic disc's data.
        schedule(ReplyKind::Command, now,
                 {{0, 1, 29, 4}, {30, 2, 169}, {30, 2, 209}, {30, 2, 89, 8},
                  {30, 2, 97, 33}, {30, 2, 233, 43}, {30, 2, 25, 49},
                  {30, 1, 137, 80, 1}, {30, 1, 1, 64}});
      }
      break;
    case 217:  // Load disc.
      schedule(ReplyKind::Command, now, {{0, 1, 1, 4}, {30, 2, 169}});
      break;
    case 145:  // Stop playback, including a selection still in progress.
      stopPlayback(now);
      schedule(ReplyKind::Command, now, {{0, 1, 1, 64}});
      break;
    case 93:  // Random mode.
    case 221:
      schedule(ReplyKind::Command, now,
               {{0, 1, 157, uint8_t((second << 2) | (first == 221 ? 3 : 0)),
                 uint8_t(second >> 6)}});
      break;
    case 49:  // Load track.
      if (decodeBcd(second, currentTrack_)) {
        receivedSeekParts_ = 0;
        schedule(ReplyKind::Command, now,
                 {{0, 2, trackFrame(currentTrack_).payload(0), uint8_t(second >> 1)}});
      }
      break;
    case 201:  // Seek, seconds.
      seek(false, (second >> 2) | ((third & 3) << 6), now);
      break;
    case 65:  // Seek, minutes.
      seek(true, (second >> 1) | ((third & 1) << 7), now);
      break;
    case 9: {  // Request status, track, and minute.
      const Packet track = trackFrame(currentTrack_);
      schedule(ReplyKind::StatusQuery, now,
               {{0, 1, 137, 192, 1}, {15, 1, 1, 64},
                {15, 2, track.payload(0), track.payload(1)},
                {15, 2, 65, encodeBcd(playbackSeconds(now) / 60)}});
      break;
    }
  }
}

}  // namespace ec
