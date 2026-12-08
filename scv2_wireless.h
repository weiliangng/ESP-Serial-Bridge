#pragma once

// UART callbacks run on Arduino's UART event task. Network I/O stays in loop().
// No network operation or allocation is allowed in the capture callback. Work
// is byte-bounded and followed by one RTOS tick of cooperative delay.
#include <WiFi.h>
#include <esp_timer.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <lwip/sockets.h>
#include <atomic>
#include <errno.h>
#include "scv2_protocol.h"

namespace Scv2Wireless {
constexpr size_t RECORD_BYTES = 640;
constexpr size_t QUEUE_RECORDS = 64;
constexpr size_t BATCH_BYTES = 16384;
constexpr uint64_t MAX_QUEUE_AGE_US = 500000;
constexpr size_t CAPTURE_BUDGET_BYTES = 1024;
static_assert(SCV2_BATCH_MS > 0 && SCV2_BATCH_MS <= 200, "Batch interval must be 1..200 ms");

struct Record {
    uint64_t capturedUs;
    uint16_t length;
    char text[RECORD_BYTES];
};

static QueueHandle_t records;
static StaticQueue_t queueControl;
static uint8_t queueStorage[QUEUE_RECORDS * sizeof(Record)];
static Record capturing = {};
static bool discardToNewline = true;  // attaching halfway through a line is normal
static std::atomic<uint32_t> dropped{0};
static std::atomic<uint32_t> captured{0}, lastRecordMs{0}, lastPowerRecordMs{0};
static std::atomic<bool> recordSeen{false}, powerRecordSeen{false};
static std::atomic<uint32_t> rxBytes{0}, filteredLines{0}, uartErrors{0};
static std::atomic<uint32_t> captureCalls{0}, maxCaptureUs{0}, rxStackBytes{0}, rxPriority{0};
static uint32_t bootId;
static WiFiServer server(SERIAL1_TCP_PORT);
static WiFiClient client;
static char batch[BATCH_BYTES];
static size_t batchLength = 0, sent = 0;
static uint64_t batchStartedUs = 0, nextBatchUs = 0;
static char apName[33], deviceId[13];

static void prepareIdentity() {
    uint8_t mac[6];
    WiFi.softAPmacAddress(mac);
    snprintf(deviceId, sizeof(deviceId), "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
#ifdef SCV2_UNIQUE_AP
    snprintf(apName, sizeof(apName), "SCV2-Bridge-%02X%02X%02X", mac[3], mac[4], mac[5]);
#else
    snprintf(apName, sizeof(apName), "%s", SSID);
#endif
}

static void captureError(hardwareSerial_error_t error) {
    if (error == UART_NO_ERROR) return;
    capturing.length = 0;
    discardToNewline = true;
    // UART errors can lose an unknown number of lines; count the error event.
    dropped.fetch_add(1, std::memory_order_relaxed);
    uartErrors.fetch_add(1, std::memory_order_relaxed);
    vTaskDelay(1); // malformed/stuck RX must not monopolize the event task
}

static void capture(HardwareSerial& uart) {
    static uint8_t chunk[256];
    static Record oldest; // sole UART-event-task scratch, not 656 bytes on its 2 KiB stack
    static uint32_t lastStackSampleMs;
    const uint64_t started = static_cast<uint64_t>(esp_timer_get_time());
    size_t processed = 0;
    while (processed < CAPTURE_BUDGET_BYTES) {
        const int available = uart.available();
        if (available <= 0) break;
        size_t wanted = static_cast<size_t>(available);
        if (wanted > sizeof(chunk)) wanted = sizeof(chunk);
        if (wanted > CAPTURE_BUDGET_BYTES - processed) wanted = CAPTURE_BUDGET_BYTES - processed;
        const size_t count = uart.read(chunk, wanted);
        if (!count) break;
        processed += count;
        for (size_t i = 0; i < count; ++i) {
        const uint8_t value = chunk[i];
        if (value == '\n') {
            if (!discardToNewline && Scv2Protocol::isTelemetry(capturing.text, capturing.length)) {
                capturing.capturedUs = static_cast<uint64_t>(esp_timer_get_time());
                lastRecordMs.store(millis(), std::memory_order_relaxed);
                recordSeen.store(true, std::memory_order_release);
                if (capturing.text[0] == 'T') {
                    lastPowerRecordMs.store(millis(), std::memory_order_relaxed);
                    powerRecordSeen.store(true, std::memory_order_release);
                }
                captured.fetch_add(1, std::memory_order_release);
                if (xQueueSend(records, &capturing, 0) != pdTRUE) {
                    if (xQueueReceive(records, &oldest, 0) == pdTRUE)
                        dropped.fetch_add(1, std::memory_order_relaxed);
                    if (xQueueSend(records, &capturing, 0) != pdTRUE)
                        dropped.fetch_add(1, std::memory_order_relaxed);
                }
            } else if (!discardToNewline && capturing.length) {
                filteredLines.fetch_add(1, std::memory_order_relaxed);
            }
            capturing.length = 0;
            discardToNewline = false;
        } else if (!discardToNewline && value != '\r') {
            if (capturing.length < RECORD_BYTES - 1) {
                capturing.text[capturing.length++] = static_cast<char>(value);
            } else {
                capturing.length = 0;
                discardToNewline = true;
                dropped.fetch_add(1, std::memory_order_relaxed);
            }
        }
        }
    }
    rxBytes.fetch_add(static_cast<uint32_t>(processed), std::memory_order_relaxed);
    captureCalls.fetch_add(1, std::memory_order_relaxed);
    const uint32_t elapsed = static_cast<uint32_t>(esp_timer_get_time() - started);
    if (elapsed > maxCaptureUs.load(std::memory_order_relaxed))
        maxCaptureUs.store(elapsed, std::memory_order_relaxed);
    const uint32_t now = millis();
    if (static_cast<uint32_t>(now - lastStackSampleMs) >= 1000) {
        lastStackSampleMs = now;
        // ESP-IDF's Xtensa StackType_t is uint8_t: this API reports bytes.
        rxStackBytes.store(uxTaskGetStackHighWaterMark(nullptr), std::memory_order_relaxed);
        rxPriority.store(uxTaskPriorityGet(nullptr), std::memory_order_relaxed);
    }
    // xQueueReceive may have a backlog of UART events. Merely taskYIELD() would
    // only help equal-priority tasks; blocking one tick also lets loop() run.
    vTaskDelay(1);
}

static void beginCapture(HardwareSerial& uart) {
    bootId = esp_random();
    records = xQueueCreateStatic(QUEUE_RECORDS, sizeof(Record), queueStorage, &queueControl);
    uart.setRxTimeout(1);
    uart.setRxFIFOFull(64);
    uart.onReceiveError(captureError);
    uart.onReceive([&uart]() { capture(uart); });
}

static void beginNetwork() {
    server.begin();
    server.setNoDelay(true);
}

// One bounded, read-only HTTP status client. No WebServer wait loops, dynamic
// response Strings, or HTTP-to-UART path. A partial/slow client expires in 250 ms.
static WiFiServer statusServer(80);
static WiFiClient statusClient;
static char statusRequest[128], statusResponse[1024];
static size_t requestLength = 0, responseLength = 0, responseSent = 0;
static uint32_t statusStartedMs;
static bool statusRequestLine;
static bool statusHeaderTruncated;
static unsigned statusInputBytes;

static void beginStatus() { statusServer.begin(); }

static void pollStatus() {
    const uint32_t now = millis();
    if (statusServer.hasClient()) {
        WiFiClient incoming = statusServer.available();
        if (statusClient.connected()) incoming.stop();
        else {
            statusClient.stop();
            statusClient = incoming;
            requestLength = responseLength = responseSent = 0;
            statusRequestLine = true;
            statusHeaderTruncated = false;
            statusInputBytes = 0;
            statusStartedMs = now;
        }
    }
    if (!statusClient.connected()) return;
    if (static_cast<uint32_t>(now - statusStartedMs) >= 250) {
        statusClient.stop();
        return;
    }
    // Bound work even if a peer continuously sends data.
    for (unsigned i = 0; !responseLength && i < sizeof(statusRequest) && statusClient.available(); ++i) {
        const int c = statusClient.read();
        if (c < 0) break;
        if (++statusInputBytes > 2048) {
            statusClient.stop();
            return;
        }
        if (requestLength >= sizeof(statusRequest) - 1) {
            if (statusRequestLine) {
                statusClient.stop();
                return;
            }
            statusHeaderTruncated = true;
            requestLength = 0;
        }
        statusRequest[requestLength++] = static_cast<char>(c);
        if (c == '\n') {
            statusRequest[requestLength] = '\0';
            if (statusRequestLine) {
                if (strcmp(statusRequest, "GET /status HTTP/1.1\r\n") != 0 &&
                    strcmp(statusRequest, "GET /status HTTP/1.0\r\n") != 0) {
                    statusClient.stop(); // no state-changing endpoints
                    return;
                }
                statusRequestLine = false;
                requestLength = 0;
                continue;
            }
            const bool endOfHeaders = !statusHeaderTruncated && strcmp(statusRequest, "\r\n") == 0;
            requestLength = 0;
            statusHeaderTruncated = false;
            if (!endOfHeaders) continue;
            // Signed -1 is unknown, not an enormous apparent age.
            const bool seen = recordSeen.load(std::memory_order_acquire);
            const bool powerSeen = powerRecordSeen.load(std::memory_order_acquire);
            const uint32_t recordMs = lastRecordMs.load(std::memory_order_relaxed);
            const uint32_t powerMs = lastPowerRecordMs.load(std::memory_order_relaxed);
            const uint32_t sampleMs = millis(); // read after timestamps to avoid underflow on preemption
            const size_t headerSpace = 128;
            const int n = snprintf(statusResponse + headerSpace, sizeof(statusResponse) - headerSpace,
                "{\"schema\":1,\"firmware\":\"%s\",\"source_id\":\"%s\",\"device_id\":\"%s\",\"ssid\":\"%s\","
                "\"boot_id\":%lu,\"uptime_ms\":%lu,\"tcp_port\":%u,\"read_only\":true,"
                "\"uart_baud\":%lu,\"records\":%lu,\"drops\":%lu,\"uart_age_ms\":%ld,\"telemetry_age_ms\":%ld,"
                "\"rx_bytes\":%lu,\"filtered_lines\":%lu,\"uart_errors\":%lu,\"capture_calls\":%lu,"
                "\"max_capture_us\":%lu,\"rx_stack_free_bytes\":%lu,\"rx_task_priority\":%lu}\n",
                VERSION, SCV2_SOURCE_ID, deviceId, apName,
                static_cast<unsigned long>(bootId), static_cast<unsigned long>(sampleMs),
                SERIAL1_TCP_PORT, static_cast<unsigned long>(UART_BAUD1),
                static_cast<unsigned long>(captured.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(dropped.load(std::memory_order_relaxed)),
                seen ? static_cast<long>(static_cast<uint32_t>(sampleMs - recordMs)) : -1L,
                powerSeen ? static_cast<long>(static_cast<uint32_t>(sampleMs - powerMs)) : -1L,
                static_cast<unsigned long>(rxBytes.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(filteredLines.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(uartErrors.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(captureCalls.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(maxCaptureUs.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(rxStackBytes.load(std::memory_order_relaxed)),
                static_cast<unsigned long>(rxPriority.load(std::memory_order_relaxed)));
            if (n <= 0 || static_cast<size_t>(n) >= sizeof(statusResponse) - headerSpace) {
                statusClient.stop();
                return;
            }
            const int header = snprintf(statusResponse, headerSpace,
                "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
                static_cast<unsigned>(n));
            if (header <= 0 || static_cast<size_t>(header) >= headerSpace) {
                statusClient.stop();
                return;
            }
            memmove(statusResponse + header, statusResponse + headerSpace, n);
            responseLength = static_cast<size_t>(header + n);
        }
    }
    if (!responseLength) return;
    const int count = ::send(statusClient.fd(), statusResponse + responseSent,
                             responseLength - responseSent, MSG_DONTWAIT);
    if (count > 0) {
        responseSent += static_cast<size_t>(count);
        if (responseSent == responseLength) statusClient.stop();
    } else if (count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
        statusClient.stop();
    }
}

static void disconnect() {
    client.stop();
    // A partially transmitted line is never resumed on a different connection.
    batchLength = sent = 0;
}

static void poll() {
    uint64_t now = static_cast<uint64_t>(esp_timer_get_time());
    if (server.hasClient()) {
        WiFiClient incoming = server.available();
        if (client.connected()) {
            incoming.stop(); // this endpoint deliberately supports one telemetry viewer
        } else {
            disconnect();
            client = incoming;
            client.setNoDelay(true);
            Record old;
            // Start with data captured after this connection, not an offline backlog.
            while (xQueuePeek(records, &old, 0) == pdTRUE && old.capturedUs < now)
                xQueueReceive(records, &old, 0);
            nextBatchUs = now + SCV2_BATCH_MS * 1000ULL;
        }
    }
    if (!client.connected()) {
        disconnect();
        return;
    }
    // This endpoint is telemetry-only: never forward network input to the MCU.
    if (client.available()) {
        uint8_t ignored[128];
        client.read(ignored, sizeof(ignored));
    }
    if (!batchLength && now >= nextBatchUs) {
        batchStartedUs = now;
        nextBatchUs = now + SCV2_BATCH_MS * 1000ULL;
        Record record;
        // Reserve space for the largest envelope + line before removing a record.
        // Every line is self-contained even when TCP splits/coalesces these writes.
        while (batchLength + RECORD_BYTES + 96 <= sizeof(batch) &&
               xQueueReceive(records, &record, 0) == pdTRUE) {
            const uint64_t preparedUs = static_cast<uint64_t>(esp_timer_get_time());
            if (preparedUs - record.capturedUs > MAX_QUEUE_AGE_US) {
                dropped.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            const int header = snprintf(batch + batchLength, sizeof(batch) - batchLength,
                "W1,%lu,%llu,%llu,%lu,", static_cast<unsigned long>(bootId),
                static_cast<unsigned long long>(record.capturedUs),
                static_cast<unsigned long long>(preparedUs),
                static_cast<unsigned long>(dropped.load(std::memory_order_relaxed)));
            batchLength += static_cast<size_t>(header);
            memcpy(batch + batchLength, record.text, record.length);
            batchLength += record.length;
            batch[batchLength++] = '\n';
        }
    }
    if (!batchLength) return;
    if (now - batchStartedUs >= SCV2_PENDING_MAX_MS * 1000ULL) {
        disconnect();
        return;
    }
    // WiFiClient::write may block/retry. A nonblocking send keeps OTA and the
    // accept loop responsive, and explicitly retains any unsent suffix.
    const int count = ::send(client.fd(), batch + sent, batchLength - sent, MSG_DONTWAIT);
    if (count > 0) {
        sent += static_cast<size_t>(count);
        if (sent == batchLength) batchLength = sent = 0;
    } else if (count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
        disconnect();
    }
}
} // namespace Scv2Wireless
