# GM Entertainment & Comfort Bluetooth Adapter

The adapter emulates a CD changer on the GM Entertainment & Comfort bus and plays Bluetooth A2DP audio through an I²S DAC. The original implementation was tested in a 2003 Buick Regal. [Stuart Schmitt’s E&C bus specification](https://stuartschmitt.com/e_and_c_bus/bus_description.html) and [message reference](https://stuartschmitt.com/e_and_c_bus/messages.html)

The firmware is in `ECcomm_adapter`. The `Fusion 360` folder contains the enclosure CAD.

## Build

Build for a Classic Bluetooth ESP32 with `pio run -e esp32dev`. The PlatformIO environment pins Espressif32 7.0.1 with Arduino-ESP32 2.0.17. For Arduino IDE, use the same Arduino-ESP32 core and open `ECcomm_adapter/ECcomm_adapter.ino`.

The sketch bundles ESP32-A2DP **1.8.12** (upstream commit `7da8b6e`) and uses the ESP-IDF SBC decoder and the library’s legacy I²S output. The release’s managed codec API requires ESP-IDF 5.5 or later and AudioTools. AAC sink negotiation also needs ESP-IDF 6.1 or later. [ESP32-A2DP release notes](https://github.com/pschatzmann/ESP32-A2DP/releases/tag/v1.8.12) and [codec requirements](https://github.com/pschatzmann/ESP32-A2DP/blob/v1.8.12/src/config.h)

E&C RX and TX use GPIO22 and GPIO23 through the inverting E&C transceiver. I²S uses GPIO27 for bit clock, GPIO12 for word select and GPIO14 for audio data. Define `EC_BUS_TRACE` to enable packet logging at 115200 baud.

## Operating modes

Open the USB serial monitor at 115200 baud with line endings enabled. The firmware prints the active mode at boot. Send one command per line.

| Command | Effect |
| --- | --- |
| `mode` | Show the active mode. |
| `observe` | Log valid E&C frames with a boot-relative timestamp, priority, address, three payload bytes and datagram bit count. Unused payload bits are zero. The TX pin stays an input with a pull-down. Bluetooth and I²S stay off. |
| `emulate` | Enable the CD changer emulator and the `Buick Regal` Bluetooth sink. This is the factory default. |
| `tone` | Enable the CD changer emulator, a 400 Hz test tone on the I²S DAC, and the Wi-Fi log viewer. Bluetooth stays off. Available in the Wi-Fi build. |

Mode changes are saved in flash and take effect after an automatic restart. A fresh adapter boots in emulation mode, so set `observe` over USB and confirm the boot message before connecting it to a bus you want to monitor passively.

## Wireless logs and playback diagnostics

The default firmware leaves out the hotspot and web viewer. To upload a build with `EC_OBSERVE_WIFI=1`, run `pio run -e esp32-observe-wifi -t upload`. This target uses the Minimal SPIFFS layout to fit both Wi-Fi and Bluetooth on a 4 MB ESP32. The saved operating mode and hotspot password use the same NVS partition in both layouts.

1. Open the USB serial monitor at 115200 baud and select `observe` for passive capture or `tone` for playback diagnostics. The hotspot starts automatically on every boot into either mode.
2. Join the `EC-Observe-xxxxxx` network using the password printed in the serial monitor. The adapter generates its own password and saves it in flash.
3. Open the address printed in the serial monitor, usually `http://192.168.4.1/`.

**ESP32 buffer** shows the device’s current 256-frame rolling window, its sequence range and how many of those frames the page has fetched. If the connection drops, the page labels the range as last confirmed.

**Browser history** keeps up to 8,192 received frames in the open tab, including across ESP32 restarts. It labels frames still in the device window and frames held only in the browser, and marks missing sequence ranges and reboot boundaries. Use **Older**, **Newer** and **Latest** to browse. Reloading or closing the tab clears its history. Gaps count numbered frames that expired before the tab fetched them.

**Export to CSV** downloads all loaded frames from the selected view in capture order, even while disconnected. The CSV includes the hex boot ID, frame number, time since boot in microseconds, RX or TX direction, raw message fields, and where the frame was held at export time. In a Browser history export, `missing_from` and `missing_to` give the inclusive range of any recorded gap immediately before that row, within the same boot.

Use **Message format** in either view to switch between decimal fields, Stuart Schmitt’s compact decimal notation (such as `1-40-63-5`), datagram bytes in hex, least-significant-bit-first wire bits, and decoded meaning for selected messages. Hex zero-pads the last byte when the frame ends partway through it. **Bits** gives the exact datagram length. The wire view reconstructs the start and parity bits from the validated frame. The decoded view includes the raw compact message. The browser renders all of these formats from the same captured data. [E&C frame format](https://stuartschmitt.com/e_and_c_bus/bus_description.html) and [observed message meanings](https://stuartschmitt.com/e_and_c_bus/messages.html)

In `observe` mode, the web viewer is read-only. In `tone` mode, select the CD changer on the radio or click **Play** in the viewer. The adapter plays a low-level stereo sine wave through the DAC. **Pause** silences the tone and freezes the changer's playback clock. Selecting another radio source, a changer stop command, or an accessory-off report stops playback. The **Direction** column marks received frames as **RX** and replies sent by the adapter as **TX**.

The hotspot stays on in these modes, including while the car is parked. Use `emulate` over serial to return to the CD changer and Bluetooth sink with the hotspot off.

## Bus timing and parked power

GPIO interrupts timestamp both receive edges. The decoder checks start-pulse width, bit timing, frame length and parity before dispatching a command. The RMT peripheral generates transmit pulses after a 15 ms idle interval. Response sequences and playback updates use deadlines, so the receiver can process new commands between transmissions. [E&C framing and carrier sense](https://stuartschmitt.com/e_and_c_bus/bus_description.html)

After a valid accessory-off report, the firmware disconnects Bluetooth, disables Bluetooth scanning and uses an 80 MHz CPU clock with the GPIO receiver armed. A valid accessory-on or changer-select frame restores Bluetooth and the active CPU clock. Without a power report, Bluetooth has a 30-second startup window for pairing and then parks until the bus requests it.

GPIO22 can wake this ESP32 from light sleep. The CPU and digital capture stop during light sleep, so the first E&C edge can be lost while the chip resumes. Deep sleep also reboots the ESP32, and waking directly from the bus would require an RTC-capable input. This firmware keeps capture running during parked standby to preserve the first frame. [ESP32 GPIO reference](https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32/api-reference/peripherals/gpio.html) and [ESP32 sleep modes](https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32/api-reference/system/sleep_modes.html)

The ESP32 datasheet lists about 0.8 mA in light sleep and 10 µA in deep sleep with the RTC timer and memory retained. Keep the higher draw of a running CPU in mind when sizing for extended parking. The draw at the 12 V input depends on the regulator, DAC, E&C transceiver and other board loads. A continuous 1 mA at the battery uses 0.72 Ah in 30 days. At 10 mA, it uses 7.2 Ah. Measure the complete adapter after it parks and compare the added draw with the vehicle’s parked-current budget. [ESP32 datasheet, current by power mode](https://documentation.espressif.com/esp32_datasheet_en.html)

## Verification

### Software radio bench

The simulator compiles the firmware's `Bus` and `Changer` with a virtual GPIO, RMT transmitter, interrupt queue and clock. A simulated radio drives independently encoded pulses into the receive ISR and checks the returned waveform. The suite covers discovery and disc data, the first request after two hours of virtual parked time, radio and test-tone playback state, passive capture, TX echo suppression, malformed frames, a stuck line, queue overflow and a transmit error. The frame format and message meanings come from published observations. The reply sequences and timing windows are test expectations for this adapter. [E&C framing](https://stuartschmitt.com/e_and_c_bus/bus_description.html) and [message reference](https://stuartschmitt.com/e_and_c_bus/messages.html)

Run from the repository root with a C++11 compiler. The commands below work in Linux or WSL.

```sh
mkdir -p .pio
c++ -std=c++11 -Wall -Wextra -Werror -Itests/radio_sim/sdk -IECcomm_adapter \
    tests/radio_sim/head_unit_test.cpp tests/radio_sim/virtual_esp32.cpp \
    ECcomm_adapter/changer.cpp ECcomm_adapter/ec_bus.cpp -o .pio/head_unit_test
./.pio/head_unit_test
./.pio/head_unit_test --replay tests/radio_sim/reference-status.trace
```

To compare against an OEM capture you already have, use `--replay` with its radio traffic and expected changer replies in the example's format. All timestamps are microseconds relative to the start of the run. `RX <time> <bits>` injects a frame at its recorded start time. `TX <earliest> <latest> <bits>` requires the next reply to begin in that window. Each bit string includes the start and parity bits in on-wire order. `END <time>` sets how long to watch for extra replies. The checked-in sample is derived from the protocol reference. A trace of the target radio would provide a separate check of its actual timing and message sequence.

The virtual bench checks firmware protocol behavior under modeled timing. Electrical behavior, ESP32 scheduling under Wi-Fi or Bluetooth load, audio output, and parked current require physical measurements.

### Additional checks

Run the host framing regression with a C++11-capable compiler, for example `c++ -std=c++11 tests/packet_test.cpp -o packet_test && ./packet_test`.

Check the wireless log history independently with `c++ -std=c++11 tests/observe_history_test.cpp -o observe_history_test && ./observe_history_test`.

On the bench, send a single valid request after a long parked interval and verify its reply on the first attempt. Repeat with the first frame starting during the accessory-off transition, with a connected phone and while streaming. Capture RX and TX to check framing and timing, and measure the adapter’s parked current at the battery input.

After an A2DP update, check Bluetooth playback, pause and resume, then confirm the phone reconnects after an accessory-off/on cycle.

To check observe-only mode, send a changer status request on the bench. Confirm that it appears in the serial monitor and that GPIO23 stays low throughout. Send `emulate` and repeat the request to verify the changer replies.

With the wireless build in `observe`, compare the same bench frames in the web and serial logs. Disconnect the browser long enough for more than 256 frames to arrive, reconnect, and check the gap in **Browser history**. Reboot into `observe` and check that **ESP32 buffer** switches to the new capture while the open tab keeps the previous boot’s frames. Check the 12 V current with the hotspot idle and while viewing frames.

In `tone`, select the changer on the radio and check for a clean 400 Hz tone while the page shows the selection as **RX** and the changer replies as **TX**. Pause and resume from the viewer, check that the radio's clock freezes and resumes, and confirm that switching sources or turning accessory power off silences the output. Compare the web log with a bus capture while Wi-Fi is active.

## TODO

- Implement steering-wheel (and head unit) button control
- Fix timing so that the head unit displays the correct time for a song (may be impossible due to changing song lengths)
- Allow fast-forwarding from the head unit (again, may be impossible due to changing song lengths)
