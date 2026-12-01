#pragma once

#include <stddef.h>
#include "packet.h"

namespace ec {
namespace observe_wifi {

class FrameHistory {
public:
  static constexpr size_t capacity = 256;
  static constexpr size_t batchSize = 24;

  struct Entry {
    int64_t startedAt;
    Packet packet;
    bool transmitted;
  };

  struct Page {
    uint64_t oldest;
    uint64_t latest;
    uint64_t first;
    uint64_t lost;
    size_t count;
    bool more;
    Entry entries[batchSize];
  };

  void append(const Packet &packet, int64_t startedAt, bool transmitted) {
    entries_[(next_ - 1) % capacity] = {startedAt, packet, transmitted};
    ++next_;
  }

  // A zero cursor requests all available history. Frame numbers start at one.
  void readAfter(uint64_t after, Page &page) const {
    const uint64_t oldest = next_ > capacity ? next_ - capacity : 1;
    page.oldest = next_ == 1 ? 0 : oldest;
    page.latest = next_ - 1;
    const uint64_t requested = after && after < next_ ? after + 1 : oldest;
    page.first = requested < oldest ? oldest : requested;
    page.lost = page.first - requested;
    uint64_t available = next_ - page.first;
    page.more = available > batchSize;
    page.count = page.more ? batchSize : available;
    for (size_t i = 0; i < page.count; ++i) {
      page.entries[i] = entries_[(page.first + i - 1) % capacity];
    }
  }

private:
  Entry entries_[capacity];
  uint64_t next_ = 1;
};

}  // namespace observe_wifi
}  // namespace ec
