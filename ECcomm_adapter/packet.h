#pragma once

#include <stdint.h>

// Based on the GM E&C interface by Stuart V. Schmitt (copyright 2016).
// Distributed under GPLv3 or later. See COPYING and
// https://stuartschmitt.com/e_and_c_bus/.
namespace ec {

constexpr uint16_t zeroPulseUs = 111;
constexpr uint16_t onePulseUs = 667;
constexpr uint16_t bitPeriodUs = 1000;
constexpr uint16_t frameGapUs = 1200;
constexpr uint8_t maxFrameBits = 34;
constexpr int64_t noDeadline = INT64_MAX;

inline bool hasOddParity(uint32_t bits) {
  bool odd = false;
  while (bits) {
    odd = !odd;
    bits &= bits - 1;  // Clear the lowest set bit.
  }
  return odd;
}

struct Packet {
  uint32_t datagram = 0;
  uint8_t bitCount = 0;

  static Packet make(uint8_t priority, uint8_t address, uint8_t first,
                     uint8_t second = 0, uint8_t third = 0) {
    Packet packet;
    packet.datagram = (priority & 3u) | ((address & 63u) << 2) |
                      (uint32_t(first) << 8) | (uint32_t(second) << 16) |
                      (uint32_t(third) << 24);
    packet.bitCount = 10;
    while (packet.bitCount < 32 && (packet.datagram >> packet.bitCount)) {
      packet.bitCount += 2;
    }
    return packet;
  }

  uint8_t priority() const { return datagram & 3; }
  uint8_t address() const { return (datagram >> 2) & 63; }
  uint8_t payload(uint8_t index) const { return datagram >> (8 * (index + 1)); }
  bool parity() const { return hasOddParity(datagram); }

  bool wireBit(uint8_t index) const {
    if (index == 0) {
      return true;
    }
    if (index == bitCount + 1) {
      return parity();
    }
    return (datagram >> (index - 1)) & 1u;
  }
};

struct Edge {
  int64_t at;
  bool high;
};

struct ReceivedFrame {
  Packet packet;
  int64_t startedAt;
  int64_t endedAt;
};

class FrameDecoder {
public:
  void reset(Edge line) {
    previousEdge_ = line;
    receiving_ = false;
  }

  bool lineHigh() const { return previousEdge_.high; }
  int64_t lastEdgeAt() const { return previousEdge_.at; }

  int64_t deadline() const {
    return receiving_ ? previousEdge_.at + frameGapUs : noDeadline;
  }

  bool finishIfIdle(int64_t now, ReceivedFrame &frame) {
    if (!receiving_ || now < deadline()) {
      return false;
    }
    receiving_ = false;
    // Start and parity surround an even datagram of 8–32 bits.
    if (lineHigh() || count_ < 10 || count_ % 2 != 0 || !(datagram_ & 3u) ||
        hasOddParity(datagram_) != lastBit_) {
      return false;
    }
    frame.packet.datagram = datagram_;
    frame.packet.bitCount = count_ - 2;
    frame.startedAt = startedAt_;
    frame.endedAt = previousEdge_.at;
    return true;
  }

  bool accept(Edge edge, ReceivedFrame &frame) {
    // A later edge may arrive before the task has processed the idle deadline.
    const bool complete = finishIfIdle(edge.at, frame);
    const int64_t duration = edge.at - previousEdge_.at;
    if (edge.high == previousEdge_.high) {
      receiving_ = false;  // Missed an edge.
    } else if (edge.high) {
      if (duration >= frameGapUs) {
        startedAt_ = edge.at;
        datagram_ = 0;
        count_ = 0;
        receiving_ = true;
      } else if (receiving_) {
        const int64_t period = edge.at - lastRiseAt_;
        receiving_ = period >= 850 && period <= 1150;
      }
      lastRiseAt_ = edge.at;
    } else if (receiving_) {
      const bool one = duration >= 500 && duration <= 800;
      const bool zero = duration >= 45 && duration <= 220;
      if ((!one && !zero) || (count_ == 0 && !one) || count_ == maxFrameBits) {
        receiving_ = false;
      } else {
        // Commit the previous bit only after another bit arrives. The last
        // pulse is parity, leaving at most 32 shifts into the datagram.
        if (count_ >= 2 && lastBit_) {
          datagram_ |= uint32_t(1) << (count_ - 2);
        }
        lastBit_ = one;
        ++count_;
      }
    }
    previousEdge_ = edge;
    return complete;
  }

private:
  Edge previousEdge_ = {};
  int64_t startedAt_ = 0;
  int64_t lastRiseAt_ = 0;
  uint32_t datagram_ = 0;
  uint8_t count_ = 0;
  bool receiving_ = false;
  bool lastBit_ = false;
};

}  // namespace ec
