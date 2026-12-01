#pragma once

#include <initializer_list>
#include "ec_bus.h"

namespace ec {

class Changer {
public:
  enum class Playback { Stopped, Starting, Playing, Paused };

  explicit Changer(Bus &bus) : bus_(bus) {}
  void runOnce(int64_t deadline = noDeadline);
  void enableTestPlayback() { testPlayback_ = true; }
  bool testPlaybackAllowed() const { return !accessoryReported_ || accessoryOn_; }
  Playback playback() const { return playback_; }
  void setTestPlayback(bool play, int64_t now);
  bool audioWanted(bool startupGrace) const {
    return accessoryOn_ || playback_ != Playback::Stopped ||
           (!accessoryReported_ && startupGrace);
  }

private:
  enum class ReplyKind { Command, Presence, StartPlayback, StatusQuery, TestPlaybackStatus };

  struct Step {
    Step() = default;
    Step(uint16_t delayMs, uint8_t priority, uint8_t first,
         uint8_t second = 0, uint8_t third = 0)
        : delayMs(delayMs), packet(Packet::make(priority, 26, first, second, third)) {}

    uint16_t delayMs = 0;
    Packet packet;
  };

  struct Reply {
    bool active() const { return count != 0; }

    static constexpr size_t maxSteps = 9;
    Step steps[maxSteps];
    ReplyKind kind = ReplyKind::Command;
    size_t count = 0;
    size_t next = 0;
    int64_t due = 0;
  };

  void handle(const Packet &packet, int64_t now);
  bool schedule(ReplyKind kind, int64_t now, std::initializer_list<Step> steps);
  int64_t nextDeadline() const;
  void serviceReplies(int64_t now);
  void finishReply(Reply &reply, bool sent, int64_t now);
  void stopPlayback(int64_t now);
  void seek(bool minutes, uint8_t bcd, int64_t now);
  uint32_t playbackSeconds(int64_t now) const;

  Bus &bus_;
  Reply replies_[8];
  uint8_t presenceStage_ = 0;
  bool accessoryOn_ = false;
  bool accessoryReported_ = false;
  bool testPlayback_ = false;
  Playback playback_ = Playback::Stopped;
  uint8_t currentTrack_ = 1;
  uint32_t positionSeconds_ = 0;
  uint32_t displayedMinute_ = 0;
  int64_t positionAt_ = 0;
  int64_t nextHeartbeat_ = 0;
  int64_t seekUpdatedAt_ = 0;
  uint8_t seekParts_[2] = {};
  uint8_t receivedSeekParts_ = 0;
};

}  // namespace ec
