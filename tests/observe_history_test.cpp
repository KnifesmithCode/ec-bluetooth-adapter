#include <assert.h>
#include "../ECcomm_adapter/observe_history.h"

using ec::Packet;
using ec::observe_wifi::FrameHistory;

int main() {
  FrameHistory history;
  FrameHistory::Page page;
  history.readAfter(0, page);
  assert(page.oldest == 0 && page.latest == 0);
  assert(page.first == 1 && page.count == 0 && !page.more && page.lost == 0);

  const Packet packet = Packet::make(1, 40, 63, 5);
  const uint64_t count = FrameHistory::capacity + 40;
  for (uint64_t sequence = 1; sequence <= count; ++sequence) {
    history.append(packet, static_cast<int64_t>(sequence * 2000), sequence % 2 == 0);
  }
  history.readAfter(0, page);
  assert(page.oldest == 41 && page.latest == count);
  assert(page.first == 41 && page.count == FrameHistory::batchSize && page.more && page.lost == 0);
  assert(page.entries[0].startedAt == 41 * 2000);
  assert(page.entries[0].packet.datagram == packet.datagram);

  history.readAfter(20, page);
  assert(page.first == 41 && page.lost == 20);
  history.readAfter(40, page);
  assert(page.first == 41 && page.lost == 0);

  uint64_t cursor = 40;
  do {
    history.readAfter(cursor, page);
    assert(page.first == cursor + 1 && page.lost == 0);
    for (size_t index = 0; index < page.count; ++index) {
      const uint64_t sequence = page.first + index;
      assert(page.entries[index].startedAt == static_cast<int64_t>(sequence * 2000));
      assert(page.entries[index].packet.bitCount == packet.bitCount);
      assert(page.entries[index].transmitted == (sequence % 2 == 0));
    }
    cursor += page.count;
  } while (page.more);
  assert(cursor == count);
  history.readAfter(cursor, page);
  assert(page.oldest == 41 && page.latest == count);
  assert(page.first == count + 1 && page.count == 0 && !page.more && page.lost == 0);

  history.readAfter(count + 1, page);
  assert(page.first == 41 && page.count == FrameHistory::batchSize && page.lost == 0);
}
