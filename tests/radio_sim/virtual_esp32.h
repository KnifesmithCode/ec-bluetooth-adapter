#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sim {

struct Timing {
  Timing(int zero = 111, int one = 667, int bit = 1000) : zeroUs(zero), oneUs(one), bitUs(bit) {}
  int zeroUs;
  int oneUs;
  int bitUs;
};

struct Transmission {
  int64_t startedAt;
  int64_t endedAt;
  int64_t quietUs;
  std::string bits;
};

void reset();
int64_t now();
int64_t radioFrame(int64_t start, const std::string &bits, Timing timing = {});
void holdRadioLine(int64_t start, int64_t end);
void advanceWithoutFirmware(int64_t until);
void failNextTransmission();
bool txInactive();
unsigned droppedEdges();
unsigned txAttempts();
const std::vector<Transmission> &transmissions();

}  // namespace sim
