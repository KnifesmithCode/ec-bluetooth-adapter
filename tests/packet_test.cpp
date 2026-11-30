#include <assert.h>
#include <string>

#include "../ECcomm_adapter/packet.h"

namespace {

using namespace ec;
constexpr int64_t startAt = 3000;

std::string encode(const Packet &packet) {
  std::string bits;
  for (uint8_t i = 0; i < packet.bitCount + 2; ++i) {
    bits += packet.wireBit(i) ? '1' : '0';
  }
  return bits;
}

int64_t feed(FrameDecoder &decoder, const std::string &bits, int64_t start) {
  ReceivedFrame unused;
  for (char bit : bits) {
    const int64_t width = bit == '1' ? onePulseUs : (bit == '0' ? zeroPulseUs : 350);
    assert(!decoder.accept({start, true}, unused));
    assert(!decoder.accept({start + width, false}, unused));
    start += bitPeriodUs;
  }
  return start;
}

void expectFrame(FrameDecoder &decoder, int64_t now, int64_t start, const Packet &expected) {
  ReceivedFrame frame;
  assert(decoder.finishIfIdle(now, frame));
  assert(frame.startedAt == start);
  assert(frame.packet.datagram == expected.datagram);
  assert(frame.packet.bitCount == expected.bitCount);
  assert(!decoder.finishIfIdle(now, frame));
}

void expectRejected(const std::string &bits) {
  FrameDecoder decoder;
  decoder.reset({0, false});
  const int64_t end = feed(decoder, bits, startAt);
  ReceivedFrame frame;
  assert(!decoder.finishIfIdle(end + frameGapUs, frame));
}

}  // namespace

int main() {
  const Packet power = Packet::make(1, 40, 63, 5);
  // The LSB-first power status example in Schmitt's protocol description.
  const std::string known = "1" "10000101" "11111100" "1010" "1";
  assert(encode(power) == known);
  FrameDecoder decoder;
  decoder.reset({0, false});
  const int64_t powerEnd = feed(decoder, known, startAt);
  expectFrame(decoder, powerEnd + frameGapUs, startAt, power);

  const Packet max = Packet::make(3, 30, 201, 255, 255);
  const std::string maxBits = encode(max);
  assert(maxBits.size() == maxFrameBits);
  const int64_t maxStart = powerEnd + 15000;
  const int64_t maxEnd = feed(decoder, maxBits, maxStart);
  expectFrame(decoder, maxEnd + frameGapUs, maxStart, max);

  std::string corrupt = known;
  corrupt.back() = '0';
  expectRejected(corrupt);
  corrupt = known;
  corrupt[0] = '0';
  expectRejected(corrupt);
  corrupt = known;
  corrupt[4] = '?';
  expectRejected(corrupt);
  expectRejected(known.substr(0, known.size() - 1));
  expectRejected(maxBits + "00");
  expectRejected(encode(Packet::make(0, 30, 201)));

  // Recover from a stuck-active line, then receive the first complete frame.
  decoder.reset({0, false});
  ReceivedFrame frame;
  assert(!decoder.accept({startAt, true}, frame));
  assert(!decoder.finishIfIdle(startAt + 30000, frame));
  assert(!decoder.accept({startAt + 40000, false}, frame));
  const int64_t recoveredAt = startAt + 55000;
  const int64_t recoveredEnd = feed(decoder, known, recoveredAt);
  expectFrame(decoder, recoveredEnd + frameGapUs, recoveredAt, power);

  // Queued edges can reach the decoder before the task runs the idle deadline.
  decoder.reset({0, false});
  const int64_t nextStart = feed(decoder, known, startAt) + 2000;
  assert(decoder.accept({nextStart, true}, frame));
  assert(frame.packet.datagram == power.datagram);
  assert(!decoder.accept({nextStart + onePulseUs, false}, frame));
  const int64_t nextEnd = feed(decoder, maxBits.substr(1), nextStart + bitPeriodUs);
  expectFrame(decoder, nextEnd + frameGapUs, nextStart, max);
}
