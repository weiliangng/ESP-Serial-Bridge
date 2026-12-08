# Connected-UART bench verification, 2026-12-09

Bridge candidate: `2.2.0-readonly-rc2`, source ID `d365e15571deb721`.
STM32 image remains `2DF9BBF6`; its control code was not changed or reflashed
for this fix. DC bus was off throughout; no load or switching test was requested.

## Finding and correction

The first candidate booted and served HTTP without STM32 UART connected. With
UART connected, association/service requests failed and the USB log contained
repeating startup fragments. ROM access confirmed the same programmed ESP32.
The precise origin of every repeated serial fragment was not isolated.

The receiver had unbounded byte-at-a-time draining in Arduino's UART event task,
whose framework default priority is 24. Queue-full handling also used a roughly
656-byte automatic scratch record on that task's 2048-byte stack. This made the
receiver unnecessarily vulnerable to sustained input and scheduler starvation.

The new receiver reads chunks, stops after 1024 bytes per callback, yields one
RTOS tick after each pass/error, and runs at priority 2. Queue-discard scratch is
static. No new RTOS task or unbounded allocation was added. New HTTP diagnostics
expose byte/error counts, callback elapsed maximum, actual priority and stack
reserve. The 8 KiB UART buffer and 64-record bounded queue are retained.

The combined correction restored clean startup and working network services
with the same physical UART connection. This is evidence for the receiver fix,
not a claim that the individual effects of priority, bulk reads and stack
reduction were independently measured.

## Results

| Check | Observed result |
| --- | --- |
| Real TCP capture | 1495 T2 + 15 D1 records in 15.03 s; zero sequence gaps / parse errors |
| TCP reconnection | 294 T2 + 3 D1 in 3.01 s; zero gaps/errors; same ESP boot ID |
| Actual dashboard | 100.001 Hz; 1091 displayed/history samples, zero sequence gaps |
| Automatic raw recorder | 1101 T2 + 11 D1; zero recorder drops/errors or decode errors |
| Wireless mutations | Calibration menu remains disabled |
| UART diagnostics | Zero UART errors / filtered lines |
| Receiver task | Actual priority 2; minimum unused stack 1148 bytes |
| Capture elapsed maximum | 926 us, including preemption and excluding deliberate delay |
| Calibration | Same four parameters, checkpoint 10, accepted evidence 440 |
| Network cleanup | Original PC network restored; temporary Wi-Fi profiles removed |

The host test also exercises capture framing, queue/age overflow, partial TCP
writes, HTTP bounds, slow clients and a sustained RX burst. It asserts that the
callback returns at its byte budget and HTTP can progress with RX still queued.

The cumulative drop counter includes deliberate offline queue eviction. It was
stable during each active direct capture, with zero active sequence gaps; an
offline cumulative total alone is not an active-stream failure count.

These are bus-off bench results. They do not establish powered-robot EMI/range,
long-wire UART integrity, arbitrary sustained overload performance or hardware
calibration accuracy. Learned values stayed fixed because feedback/learning were
held while the bus was off; flat idle traces are not proof of convergence.

Local evidence is in the sibling dashboard's `.build/readonly-review/`, including
raw Wi-Fi logs, `physical-wifi-primary-test.json`, `live-dashboard-wifi.json`,
`live-wifi-dashboard.png` and the final MCU runtime snapshot. The candidate bundle
is `.build/firmware-candidates/readonly-2026-12-09-rxfix/` with hashes and target
profiles. No public release was published.
