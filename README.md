# SCV2 wireless telemetry (current source configuration)

The tested image is **2.2.0-readonly-rc2**, built with pinned
`espressif32@7.0.1`. Its AP name is `SCV2-Bridge-<last 3 AP MAC bytes>`; the default
password remains `33013401`. USB debug prints its SSID, stable bridge ID and
source fingerprint. OTA is disabled by default. This candidate passed a bus-off
physical UART/Wi-Fi, reconnect, dashboard and raw-recording trial. It is not a
tagged release; powered-robot and RF range testing remain separate checks.
The exact tested [full/application binaries, hashes and flash profile](releases/bringup-2026-12-09/README.md)
are committed directly in this repository, without CI rebuilding them.

The receiver now uses bulk reads with a 1024-byte callback budget and yields
one RTOS tick after each pass/error. PlatformIO sets its event-task priority to
2; the framework default was 24, above the Wi-Fi task. Queue-discard scratch is
static rather than a large temporary on the 2 KiB UART event stack. These bounds
keep faulty or sustained RX from monopolizing the CPU. No STM32 firmware or
control scheduling changes are involved.

Status also reports raw `rx_bytes`, `filtered_lines`, `uart_errors`,
`capture_calls`, `max_capture_us`, `rx_stack_free_bytes`, and `rx_task_priority`.
The elapsed capture maximum includes preemption and excludes the deliberate
one-tick delay; it is not a measurement of total CPU utilization. Stack reserve
is measured periodically on the actual UART task (ESP-IDF reports bytes).

`http://192.168.4.1/status` is a bounded read-only JSON endpoint reporting bridge
version/source ID, MAC identity, boot ID, uptime, capture/drop counts and ages.
Age -1 means no corresponding record has been received. Bridge presence does
not imply STM32 telemetry presence. HTTP clients have a 250 ms service deadline;
this is a debugger status endpoint, not a general web server.

UART1 TCP forwards **T1, T2 and D1** inside unchanged W1 envelopes. D1 contains
STM32 identity and calibration excitation diagnostics; use a D1-aware dashboard.
No network input is forwarded to the STM32. The ESP USB console is bridge debug
output, not a second STM32 telemetry stream. UART capture remains independent of
network sending, with the existing bounded queue/backpressure policy.

Host regression checks: `powershell -ExecutionPolicy Bypass -File scripts/test-wireless.ps1`
on Windows with MSVC and the sibling dashboard Python environment. These execute
the production header's capture/TCP/HTTP logic with fake I/O, not a radio model.
Use `platformio run` to compile the actual ESP image. The desktop repository's
`scripts/prepare-firmware-bundle.py` packages already-built STM32/ESP candidates
with the repo-owned target profiles, full ESP image, identities and checksums.
Its full ESP provisioning image overwrites NVS; an application-only update is a
separate operation. Packaging never programs hardware or publishes a release.

The current ESP32 build enables `SCV2_WIRELESS_TCP` for UART1 and disables raw
UDP broadcasting. The v2.0 image described later is historical UDP firmware;
the September v2.1 published release uses TCP but lacks the new D1/status features.

UART1 remains 921600 baud, 8-N-1. Join the configured AP and select
**Wi-Fi TCP (100 ms)** in the updated SCV2 dashboard, `192.168.4.1:8881`.
This endpoint supports one receive-only viewer and does not forward TCP input
to the controller. `PROTOCOL_TCP` controls the legacy transparent servers;
it is independent of `SCV2_WIRELESS_TCP`. UART1 is reserved by the new mode.

Build with `platformio run`. Its `.pio/build/esp32dev/firmware.bin` is an
**application image at 0x10000**, not the complete-at-0x0 image described for
the historical release below. No device is flashed by the build command.

The older v2.1 locally prepared trial artifact was
`.pio/build/scv2-wireless-100ms/ESP-Serial-Bridge-scv2-tcp-100ms-full.bin`.
It combines bootloader, partitions, OTA boot data, and the new application;
flash that **complete image at 0x0**. The same trial directory contains
`firmware.bin` (application only, 0x10000) and its ELF. Trial files are ignored
build outputs, not a published release.

Each LF-terminated wireless line wraps one unchanged T1, T2 or D1 record:

```text
W1,<boot_id>,<capture_us>,<prepared_us>,<bridge_drops>,T1,<unchanged fields>\n
```

The 32-bit boot ID distinguishes ESP restarts. Both timestamps are 64-bit ESP
monotonic microseconds: UART line completion and batch preparation respectively.
The dashboard uses capture time exclusively for graph spacing and sample Hz,
so receiving a batch does not collapse ten samples onto one time coordinate.
The normal source spacing is approximately 10 ms; actual UART timing jitter
is retained. This timestamps UART receipt, not MCU acquisition. A stalled UART
callback can still compress observed timestamps; the design does not invent
missing sample times or require changing the SCV2 `T1` schema.

Capture runs in Arduino's UART event task, independently of socket sending.
An 8 KiB UART RX buffer feeds a 64-record queue; a full queue drops the oldest
record. The main loop prepares up to 16 KiB every `SCV2_BATCH_MS` (default 100)
and uses nonblocking sends with retained partial-write suffixes. Overlong
records and UART errors resynchronize at LF. Queue records older than 500 ms
are dropped before sending, and a batch pending for `SCV2_PENDING_MAX_MS`
(500) closes the connection. A new client starts with newly captured data.

`bridge_drops` counts queue/age/overlong drops and UART error events since boot,
modulo 2^32. Errors may represent several lost records. It does not count
offline data discarded on attach or all data abandoned on disconnect; use
`T1.seq` gaps for end-to-end continuity. TCP retransmits within a connection,
but does not recover UART losses or resume a previous connection's backlog.
Socket buffers can add latency beyond the application limits; absolute
delivery age cannot be known from ESP timestamps alone.

## Hardware trial

After flashing both updated artifacts, check **ESP: … Hz** and **gaps** while
running normally, then briefly interrupt Wi-Fi and reconnect. The graph should
retain capture spacing across delayed batches, show sequence gaps where data
was discarded, and reset its timeline on an ESP reboot. The new path has been
compile-tested and the dashboard tested using simulated fragmented/reconnected
TCP streams; RF performance and UART timing still require a physical trial.

# Yuri's Notes (upstream / legacy modes)

This fork is compatible with both the ESP32 and ESP8266.

Because the ESP8266 has some idiosyncrasies with its hardware serial ports, I used SoftwareSerial to implement the ESP8266 bridge.  It is limited to ~115200 baud and will likely prove less reliable than an ESP32. `BLUETOOTH` (hardware limitation) and `PROTOCOL_UDP` (software limitation) are not available on the ESP8266.

As is, the sketch will compile, build, and upload without errors for the ESP32.  Edit `config.h` to configure and build for ESP8266.

There are many configurable parameters in `config.h`. Edit to suit your needs - inline comments should provide clarity.

## Major update, Apr 2023:
* Fixed compatibility with Arduino framework 2.0
* Added compatibility with PlatformIO.
* Implemented `PROTOCOL_UDP` (UDP broadcast)
* `PROTOCOL_TCP` and `PROTOCOL_UDP` can be used simultaneously, though doing so may result in serial traffic conflicts if your client connections are not managed carefully.
* Added `ESP32-Serial-WiFi-Client.ino` in a separate sketch folder to make an ESP32 TCP or UDP client that connects to the ESP-Serial-Bridge. Edit `client_config.h` and upload to a second board.
* Multiple bugs (possible buffer overruns) are fixed in the latest commit(s).
* Latest commits also include some styling/readability edits, though I can easily admit that it isn't the "prettiest" of C++ projects.

# ESP32-Serial-Bridge

## Prebuilt release

The current ESP32 DevKit build is available as a single, complete flash image in
[`releases/v2.0-esp32-b808213`](releases/v2.0-esp32-b808213). It is derived from
source revision `b808213ef88063a63280170b72387edf6b119964` and is intended for a
standard 4 MB ESP32 Dev Module.

### Flash with ESPWebTool

Use Chrome or Edge and a USB data cable. The browser must support Web Serial.

1. Plug the ESP32 into the computer and open
   [ESPWebTool](https://esptool.spacehuhn.com/).
2. Click the green **CONNECT** button.
3. Allow serial-device access if the browser asks for permission. In the port
   chooser, select the ESP32's USB-to-UART port. On Windows this will usually be
   named **Silicon Labs CP210x USB to UART Bridge (COMx)** for a CP2102/CP2102B
   board. The COM number will vary. If no CP210x port appears, install the
   [Silicon Labs CP210x VCP driver](https://www.silabs.com/software-and-tools/usb-to-uart-bridge-vcp-drivers)
   and check that the USB cable supports data.
4. Select the port, then try these connection methods in order. Return to step
   2 before each retry:
   - **Method 1 - automatic reset:** Do not press either board button; click
     **Connect** in the browser's port chooser. This worked on the CP210x ESP32
     used to verify this release.
   - **Method 2 - hold BOOT:** Hold **BOOT**, click **Connect**, and keep holding
     **BOOT** until ESPWebTool either connects or reports an error. Then release
     it.
   - **Method 3 - manual bootloader reset:** Hold **BOOT**, press and release
     **EN/RESET**, and click **Connect** while continuing to hold **BOOT**.
     Release **BOOT** when ESPWebTool connects or reports an error. Do not hold
     **EN/RESET** by itself; the ESP32 cannot communicate while reset is held.
     This is the sequence described in Espressif's
     [manual bootloader guidance](https://docs.espressif.com/projects/esptool/en/latest/esp32/advanced-topics/boot-mode-selection.html#manual-bootloader).
5. After ESPWebTool connects, add only
   `ESP-Serial-Bridge-v2.0-esp32-b808213.bin`, set its address to exactly `0x0`,
   and click **Program**. Wait for flashing to finish before unplugging the
   board.

![ESPWebTool start screen showing the green Connect button](espwebtool-home.png)

The `.bin` file is a single complete image containing the bootloader, partition
table, OTA boot data, and application. Do not add the individual build files or
use any address other than `0x0`.

The release is an immutable snapshot of the current build configuration. Its
Wi-Fi/AP settings are intentionally retained from `config.h`: this is a
single-device bridge configuration, not a multi-device deployment. Run only
one such bridge in the same local setup at a time, because every flashed unit
uses the same AP identity and static address (`192.168.4.1`).

Connect to the bridge access point with:

| Setting | Value |
| --- | --- |
| SSID | `3301` |
| Password | `33013401` |

Transparent WiFi (TCP) to all three UART Bridge, supports both AP and STATION WiFi modes. The .ino file is the code for the ESP32. Use Arduino IDE for ESP32 to compile and upload it to the ESP32.
I made this project in order to connect Flight equipment devices devices like (Radio, Vario FLARM), to a Flight Computer (Kobo, Smartphones etc.),  but it is not limited to that. You can use it wherever you want, but on your own risk. Read license file for more details.                                  

===============================================================

Used Libraries: (must be installed in the arduino IDE):

https://github.com/espressif/arduino-esp32


===============================================================

In some cases the memorylayout is to small for this scetch.
If you face this problem you can either disable Bluetooth by removing
#define BLUETOOTH
in config.h 
or change the partition size as described here:
https://desire.giesecke.tk/index.php/2018/04/20/change-partition-size-arduino-ide/

Arduino hardware configuration:

https://github.com/AlphaLima/ESP32-Serial-Bridge/blob/master/Settings.jpg

===============================================================

example usecases:

https://www.youtube.com/watch?v=K2Hia06IMtk

https://www.youtube.com/watch?v=GoSxlQvuAhg

# Hardware
here is the wiring diagram recomendation:
![Recommended ESP32-to-MAX3232 wiring](ESP32-SerialBridge.jpg)
Pinning                                                                                     
COM0 Rx <-> GPIO21                                                                               
COM0 Tx <-> GPIO01                                                                                 
COM1 Rx <-> GPIO16                                                                               
COM1 Tx <-> GPIO17                                                                              
COM2 Rx <-> GPIO15                                                                               
COM2 Tx <-> GPIO04                                                                              

NOTE: The PIN assignment has changed and may not look straigt forward (other PINs are marke as Rx/Tx), but this assignment allows to flash via USB also with hooked MAX3232 serial drivers.

I recomend to start your project with a Node32s or compatible evaluation board. For a TTL to RS232 level conversion search google for "TTL RS3232 Converter"



https://tech.scargill.net/wp-content/uploads/2017/05/ESP326.jpg


