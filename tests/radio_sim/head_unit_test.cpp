#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include "changer.h"
#include "virtual_esp32.h"

namespace {

using ec::Changer;
using Playback = Changer::Playback;
constexpr int64_t ms = 1000;
constexpr int64_t second = 1000 * ms;

struct Message {
  Message(unsigned priority, unsigned address, unsigned first, unsigned second = 0, unsigned third = 0)
      : priority(priority), address(address), first(first), second(second), third(third) {}
  unsigned priority, address, first, second, third;
};

const Message presence{3, 30, 153};
const Message status{3, 30, 9};
const Message select{3, 44, 99};
const Message deselect{3, 44, 3};
const Message stop{3, 30, 145};
const Message accOff{1, 40, 63};
const Message accOn{1, 40, 63, 5};

const Message mechanism{1, 26, 137, 192, 1};
const Message stopped{1, 26, 1, 64};
const Message seekingDone{1, 26, 129, 4};
const Message playing{1, 26, 129, 1};
const Message trackOne{2, 26, 177};
const Message minuteZero{2, 26, 65};
const Message secondZero{2, 26, 73};

void require(bool condition, const std::string &reason) {
  if (!condition) throw std::runtime_error(reason);
}

// Independent reference encoder using Schmitt's field order, even length and parity.
std::string referenceFrame(Message message, size_t datagramBits = 0) {
  std::string bits;
  const auto append = [&bits](unsigned value, unsigned width) {
    for (unsigned bit = 0; bit < width; ++bit) {
      bits += (value & (1u << bit)) ? '1' : '0';
    }
  };
  append(message.priority, 2);
  append(message.address, 6);
  append(message.first, 8);
  append(message.second, 8);
  append(message.third, 8);
  const auto significant = bits.find_last_of('1') + 1;
  if (datagramBits == 0) datagramBits = std::max<size_t>(8, significant + significant % 2);
  require(datagramBits >= significant, "Captured data extends past the reported bit length");
  bits.resize(datagramBits);
  const bool parity = std::count(bits.begin(), bits.end(), '1') % 2 != 0;
  return "1" + bits + (parity ? '1' : '0');
}

struct Observed {
  int64_t at;
  std::string bits;
  bool transmitted;
};

std::vector<Observed> *capture;

void observe(const ec::Packet &packet, int64_t at, bool transmitted) {
  capture->push_back({at, referenceFrame({packet.priority(), packet.address(), packet.payload(0),
                                        packet.payload(1), packet.payload(2)}, packet.bitCount), transmitted});
}

class Bench {
public:
  explicit Bench(bool transmit = true) : changer(bus), transmit_(transmit) {
    sim::reset();
    require(bus.begin(transmit) == ESP_OK, "Could not initialize the virtual bus");
    capture = &log_;
    bus.setFrameObserver(observe);
  }

  ~Bench() { capture = nullptr; }

  int64_t send(Message message, sim::Timing timing = {}) {
    return sendRaw(referenceFrame(message), true, timing);
  }

  int64_t sendRaw(const std::string &bits, bool valid, sim::Timing timing = {}) {
    return scheduleRaw(sim::now() + 20 * ms, bits, valid, timing);
  }

  int64_t scheduleRaw(int64_t start, const std::string &bits, bool valid, sim::Timing timing = {}) {
    if (valid) expectedRx_.push_back({start, bits, false});
    return sim::radioFrame(start, bits, timing);
  }

  void run(int64_t duration) {
    const int64_t until = sim::now() + duration;
    int iterationsAtSameTime = 0;
    while (sim::now() < until) {
      const auto before = sim::now();
      if (transmit_) {
        changer.runOnce(until);
      } else {
        ec::ReceivedFrame ignored;
        bus.waitForEvent(until, ignored);
      }
      if (sim::now() == before) {
        require(++iterationsAtSameTime < 20000, "Firmware stopped making progress on the virtual clock");
      } else {
        iterationsAtSameTime = 0;
      }
    }
  }

  void expect(std::initializer_list<Message> replies) {
    for (const auto &reply : replies) {
      expectWire(referenceFrame(reply), 0, ec::noDeadline);
    }
    const auto &sent = sim::transmissions();
    require(checkedTx_ == sent.size(), checkedTx_ < sent.size()
            ? "Unexpected reply " + sent[checkedTx_].bits : "Incorrect reply count");
  }

  void expectWire(const std::string &bits, int64_t earliest, int64_t latest) {
    const auto &sent = sim::transmissions();
    require(checkedTx_ < sent.size(), "Missing reply " + bits);
    const auto &actual = sent[checkedTx_++];
    require(actual.bits == bits, "Expected reply " + bits + ", got " + actual.bits);
    require(actual.startedAt >= earliest && actual.startedAt <= latest,
            "Reply " + bits + " was outside its timing window at " + std::to_string(actual.startedAt) + " us");
    require(actual.quietUs >= 15 * ms, "Adapter transmitted before 15 ms of bus quiet");
  }

  void checkCapture() const {
    size_t rx = 0;
    size_t tx = 0;
    for (const auto &frame : log_) {
      if (frame.transmitted) {
        const auto &wire = sim::transmissions();
        require(tx < wire.size() && wire[tx].bits == frame.bits && wire[tx].startedAt == frame.at,
                "TX capture does not match the virtual wire");
        ++tx;
      } else {
        require(rx < expectedRx_.size() && expectedRx_[rx].bits == frame.bits &&
                expectedRx_[rx].at == frame.at, "Unexpected RX capture (echo, noise, or wrong timestamp)");
        ++rx;
      }
    }
    require(rx == expectedRx_.size(), "The firmware missed a radio frame");
    require(tx == sim::transmissions().size(), "The firmware missed a TX capture");
  }

  ec::Bus bus;
  Changer changer;

private:
  bool transmit_;
  size_t checkedTx_ = 0;
  std::vector<Observed> log_;
  std::vector<Observed> expectedRx_;
};

void discovery() {
  Bench radio;
  // Published power status example, followed by the firmware's cold and warm presence sequences.
  const std::string published = "1" "10000101" "11111100" "1010" "1";
  require(referenceFrame(accOn) == published, "Reference encoder disagrees with Schmitt's example");
  radio.sendRaw(published, true);
  radio.run(70 * ms);
  radio.expect({});
  radio.send(presence);
  radio.run(250 * ms);
  radio.expect({{1, 26, 9, 192, 1}, {1, 26, 1, 132}, {1, 26, 1, 4}});
  radio.send(presence);
  radio.run(180 * ms);
  radio.expect({mechanism, stopped});
  radio.send(presence);
  radio.run(150 * ms);
  radio.expect({{1, 26, 137, 80, 1}});
  radio.send({3, 30, 153, 63});
  radio.run(600 * ms);
  radio.expect({{1, 26, 29, 4}, {2, 26, 169}, {2, 26, 209}, {2, 26, 89, 8},
                {2, 26, 97, 33}, {2, 26, 233, 43}, {2, 26, 25, 49}, {1, 26, 137, 80, 1}, stopped});
  radio.checkCapture();
}

void parkedWake() {
  Bench radio;
  require(radio.changer.audioWanted(true), "Startup grace did not allow audio");
  radio.send(accOff, {90, 600, 910});
  radio.run(2 * 60 * 60 * second);
  require(!radio.changer.audioWanted(false), "Accessory-off failed to park audio");
  radio.expect({});
  const auto requestEnd = radio.send(status, {180, 740, 1090});
  radio.run(300 * ms);
  radio.expect({mechanism, stopped, trackOne, minuteZero});
  const int64_t firstReply = sim::transmissions().front().startedAt;
  require(firstReply >= requestEnd && firstReply <= requestEnd + 20 * ms,
          "Reply to the first parked request missed the test's turnaround window");
  radio.send(accOn);
  radio.run(65 * ms);
  require(radio.changer.audioWanted(false), "Accessory-on did not restore audio demand");
  radio.checkCapture();
}

void playback() {
  Bench radio;
  radio.send(accOn);
  radio.run(65 * ms);
  radio.send(select);
  radio.run(2200 * ms);
  radio.expect({seekingDone, seekingDone, playing, trackOne, minuteZero, secondZero});
  require(radio.changer.playback() == Playback::Playing, "Radio selection did not start playback");
  radio.run(1100 * ms);
  radio.expect({{2, 26, 73, 1}});
  radio.send({3, 30, 49, 18});  // BCD track 12.
  radio.run(180 * ms);
  radio.expect({{2, 26, 49, 9}});
  radio.send(deselect);
  radio.run(2 * second);
  radio.expect({});
  require(radio.changer.playback() == Playback::Stopped, "Radio deselection did not stop playback");
  radio.send(select);
  radio.run(350 * ms);
  radio.expect({seekingDone, seekingDone});
  radio.send(stop);
  radio.run(2500 * ms);
  radio.expect({stopped});
  require(radio.changer.playback() == Playback::Stopped, "Radio stop failed to cancel pending playback");
  radio.checkCapture();
}

void toneControls() {
  Bench radio;
  radio.changer.enableTestPlayback();
  radio.send(accOn);
  radio.run(65 * ms);
  radio.changer.setTestPlayback(true, sim::now());
  radio.run(3200 * ms);
  radio.expect({playing, {2, 26, 73, 1}, {2, 26, 73, 2}, {2, 26, 73, 3}});
  radio.changer.setTestPlayback(false, sim::now());
  radio.run(5 * second);
  radio.expect({seekingDone});
  require(radio.changer.playback() == Playback::Paused, "Pause did not hold the playback state");
  radio.send(status);
  radio.run(225 * ms);
  radio.expect({mechanism, seekingDone, trackOne, minuteZero});
  radio.changer.setTestPlayback(true, sim::now());
  radio.run(1250 * ms);
  radio.expect({playing, {2, 26, 73, 4}});
  radio.send(accOff);
  radio.run(100 * ms);
  radio.changer.setTestPlayback(true, sim::now());
  radio.send(select);
  radio.run(3 * second);
  radio.expect({});
  require(radio.changer.playback() == Playback::Stopped, "Accessory-off did not quiet the tone mode");
  radio.checkCapture();
}

void seekAndMinuteRollover() {
  Bench radio;
  radio.changer.enableTestPlayback();
  radio.changer.setTestPlayback(true, sim::now());
  radio.run(65 * ms);
  radio.expect({playing});
  radio.send({3, 30, 49, 26});  // Invalid BCD track.
  radio.run(65 * ms);
  radio.expect({});
  radio.send({3, 30, 65, 2});  // BCD minute 1 after a zero flag bit.
  radio.run(65 * ms);
  radio.send({3, 30, 201, 94, 1});  // BCD second 57 after the two-bit value 2.
  radio.run(3200 * ms);
  // The first update advertises the changed minute before seconds updates resume.
  radio.expect({{2, 26, 65, 1}, {2, 26, 73, 89}, {2, 26, 65, 2}});
  radio.checkCapture();
}

void busyAndMalformedBus() {
  Bench radio;
  std::string badParity = referenceFrame(status);
  badParity.back() = badParity.back() == '1' ? '0' : '1';
  radio.sendRaw(badParity, false);
  radio.run(80 * ms);
  std::string badPulse = referenceFrame(status);
  badPulse[9] = '?';
  radio.sendRaw(badPulse, false);
  radio.run(80 * ms);
  radio.expect({});
  const auto requestEnd = radio.send(status);
  sim::holdRadioLine(requestEnd + 5 * ms, requestEnd + 350 * ms);
  radio.run(500 * ms);
  radio.expect({});
  require(sim::txAttempts() == 0, "Adapter attempted to transmit while the bus was stuck active");
  radio.send(status);
  radio.run(275 * ms);
  radio.expect({mechanism, stopped, trackOne, minuteZero});
  radio.checkCapture();
}

void recoverLostEdges() {
  Bench radio;
  int64_t end = 20 * ms;
  for (int copy = 0; copy < 5; ++copy) {
    end = sim::radioFrame(end, referenceFrame(status)) + 20 * ms;
  }
  sim::advanceWithoutFirmware(end);
  require(sim::droppedEdges() > 0, "Fault injection did not fill the GPIO queue");
  radio.run(30 * ms);
  radio.expect({});
  radio.send(status);
  radio.run(275 * ms);
  radio.expect({mechanism, stopped, trackOne, minuteZero});
  radio.checkCapture();
}

void recoverTransmitFailure() {
  Bench radio;
  sim::failNextTransmission();
  radio.send(status);
  radio.run(300 * ms);
  require(sim::txAttempts() == 1 && sim::txInactive(), "RMT failure did not leave TX inactive");
  radio.send(status);
  radio.run(300 * ms);
  radio.expect({});
  require(sim::txAttempts() == 1, "Adapter retried after disabling the transmitter");
  radio.checkCapture();
}

void passiveObserve() {
  Bench radio(false);
  require(sim::txInactive(), "Observe mode did not configure the TX pin as inactive");
  radio.send(accOn);
  radio.run(65 * ms);
  radio.send(status);
  radio.run(200 * ms);
  radio.expect({});
  require(sim::txAttempts() == 0, "Observe mode attempted to drive the bus");
  radio.checkCapture();
}

bool framedBits(const std::string &bits) {
  return bits.size() >= 10 && bits.size() <= 34 && bits.size() % 2 == 0 &&
         bits.front() == '1' && bits.find_first_not_of("01") == std::string::npos &&
         std::count(bits.begin() + 1, bits.end(), '1') % 2 == 0;
}

void replay(const char *path) {
  struct ExpectedReply {
    int64_t earliest, latest;
    std::string bits;
  };
  constexpr int64_t maxDuration = 24 * 60 * 60 * second;
  Bench radio;
  std::ifstream file(path);
  require(file.is_open(), "Could not open the trace");
  std::vector<ExpectedReply> expected;
  int64_t lastRxEnd = 0;
  int64_t end = 0;
  std::string line;
  for (unsigned lineNumber = 1; std::getline(file, line); ++lineNumber) {
    std::istringstream row(line.substr(0, line.find('#')));
    std::string type, bits, extra;
    if (!(row >> type)) continue;
    const std::string where = "Invalid trace at line " + std::to_string(lineNumber);
    int64_t at;
    require(end == 0 && bool(row >> at) && at > 0 && at < maxDuration, where);
    if (type == "RX") {
      require(bool(row >> bits) && framedBits(bits) && at > lastRxEnd, where);
      lastRxEnd = radio.scheduleRaw(at, bits, true);
    } else if (type == "TX") {
      int64_t latest;
      require(bool(row >> latest >> bits) && framedBits(bits) && latest >= at && latest < maxDuration &&
              (expected.empty() || (at >= expected.back().earliest && latest >= expected.back().latest)), where);
      expected.push_back({at, latest, bits});
    } else {
      require(type == "END" && at > lastRxEnd && (expected.empty() || at > expected.back().latest), where);
      end = at;
    }
    require(!(row >> extra), where);
  }
  require(file.eof() && end > 0 && lastRxEnd > 0, "Trace needs radio input and an END timestamp");
  radio.run(end);
  for (const auto &reply : expected) radio.expectWire(reply.bits, reply.earliest, reply.latest);
  radio.expect({});
  radio.checkCapture();
}

}  // namespace

int main(int argc, char **argv) {
  if (argc == 3 && std::string(argv[1]) == "--replay") {
    try {
      replay(argv[2]);
      std::cout << "PASS  " << argv[2] << '\n';
      return 0;
    } catch (const std::exception &error) {
      std::cerr << "FAIL  " << argv[2] << ": " << error.what() << '\n';
      return 1;
    }
  }
  if (argc != 1) {
    std::cerr << "Usage: head_unit_test [--replay TRACE]\n";
    return 2;
  }
  const struct Scenario { const char *name; void (*run)(); } scenarios[] = {
    {"Cold discovery and disc data", discovery},
    {"First request after two hours parked", parkedWake},
    {"Radio playback, track selection, and interrupted startup", playback},
    {"Test-tone play, pause, resume, and accessory-off", toneControls},
    {"Seek, invalid BCD track, and playback minute rollover", seekAndMinuteRollover},
    {"Bad parity, malformed pulses, and a stuck-active bus", busyAndMalformedBus},
    {"GPIO queue overflow and first clean frame", recoverLostEdges},
    {"RMT failure leaves receive capture active", recoverTransmitFailure},
    {"Observe-only capture stays passive", passiveObserve},
  };
  unsigned failed = 0;
  for (const auto &scenario : scenarios) {
    try {
      scenario.run();
      std::cout << "PASS  " << scenario.name << '\n';
    } catch (const std::exception &error) {
      ++failed;
      std::cerr << "FAIL  " << scenario.name << " at " << sim::now() << " us: " << error.what() << '\n';
    }
  }
  return failed ? 1 : 0;
}
