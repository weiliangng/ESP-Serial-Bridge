#pragma once

// UART callbacks run on Arduino's UART event task. Network I/O stays in loop().
// No network operation, allocation, or wait is allowed in the capture callback.
#include <WiFi.h>
#include <esp_timer.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <lwip/sockets.h>
#include <atomic>
#include <errno.h>

namespace Scv2Wireless {
constexpr size_t RECORD_BYTES = 640;
constexpr size_t QUEUE_RECORDS = 64;
constexpr size_t BATCH_BYTES = 16384;
constexpr uint64_t MAX_QUEUE_AGE_US = 500000;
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
static uint32_t bootId;
static WiFiServer server(SERIAL1_TCP_PORT);
static WiFiClient client;
static char batch[BATCH_BYTES];
static size_t batchLength = 0, sent = 0;
static uint64_t batchStartedUs = 0, nextBatchUs = 0;

static void captureError(hardwareSerial_error_t error) {
    if (error == UART_NO_ERROR) return;
    capturing.length = 0;
    discardToNewline = true;
    // UART errors can lose an unknown number of lines; count the error event.
    dropped.fetch_add(1, std::memory_order_relaxed);
}

static void capture(HardwareSerial& uart) {
    while (uart.available()) {
        const int value = uart.read();
        if (value < 0) break;
        if (value == '\n') {
            if (!discardToNewline && capturing.length >= 3 &&
                memcmp(capturing.text, "T1,", 3) == 0) {
                capturing.capturedUs = static_cast<uint64_t>(esp_timer_get_time());
                if (xQueueSend(records, &capturing, 0) != pdTRUE) {
                    Record oldest;
                    if (xQueueReceive(records, &oldest, 0) == pdTRUE)
                        dropped.fetch_add(1, std::memory_order_relaxed);
                    if (xQueueSend(records, &capturing, 0) != pdTRUE)
                        dropped.fetch_add(1, std::memory_order_relaxed);
                }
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
