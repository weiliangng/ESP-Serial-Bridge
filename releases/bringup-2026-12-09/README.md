# bringup-2026-12-09

For a factory ESP32-WROOM/esp32dev with 4 MiB flash, program ESP_Bridge_Full.bin at 0x0 (DIO, 40 MHz). This replaces NVS. ESP_Bridge_Application.bin belongs at 0x10000 only when the matching partition/bootloader layout is already installed. No eFuse writes. AP: SCV2-Bridge-<last three AP MAC bytes>, password 33013401. TCP 8881, HTTP /status. UART RX GPIO16, 921600 baud, common ground; network input is discarded.

Keep the DC bus off while programming/resetting. See manifest.json, the target profile and SHA256SUMS before programming. These are the exact bench-tested images, published directly without CI or release tags. Telemetry/boot was checked with the DC bus off; this is not robot-load qualification. No device-specific calibration or private run logs are included.
