#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <functional>
#include <memory>
#include <deque>
#include <map>
#include <string>
#include <vector>
#include <algorithm>

extern uint64_t hostUs;
inline uint32_t millis() { return static_cast<uint32_t>(hostUs / 1000); }
struct Peer { bool connected = true; std::string input, output; size_t offset = 0; };
extern std::map<int, std::shared_ptr<Peer>> peers;
extern int nextFd, sendLimit;
class WiFiClient {
    std::shared_ptr<Peer> peer;
    int socket = -1;
public:
    WiFiClient() = default;
    explicit WiFiClient(std::string input) : peer(std::make_shared<Peer>()), socket(nextFd++) {
        peer->input = input; peers[socket] = peer;
    }
    bool connected() const { return peer && peer->connected; }
    void stop() { if (peer) peer->connected = false; }
    void setNoDelay(bool) {}
    int fd() const { return socket; }
    int available() const { return connected() ? static_cast<int>(peer->input.size()-peer->offset) : 0; }
    int read() { return available() ? static_cast<unsigned char>(peer->input[peer->offset++]) : -1; }
    int read(uint8_t *out, size_t size) {
        size_t n = std::min(size, static_cast<size_t>(available()));
        for (size_t i=0;i<n;++i) out[i]=static_cast<uint8_t>(read());
        return static_cast<int>(n);
    }
    void feed(const std::string &text) { peer->input += text; }
    std::string output() const { return peer->output; }
};
class WiFiServer {
public:
    std::deque<WiFiClient> pending;
    explicit WiFiServer(int) {}
    void begin() {}
    void setNoDelay(bool) {}
    bool hasClient() const { return !pending.empty(); }
    WiFiClient available() { auto p=pending.front();pending.pop_front();return p; }
};
struct HostWiFi {
    void softAPmacAddress(uint8_t mac[6]) {
        const uint8_t value[6]={0x02,0x11,0x22,0xA1,0xB2,0xC3};
        std::copy(value,value+6,mac);
    }
};
extern HostWiFi WiFi;
enum hardwareSerial_error_t { UART_NO_ERROR, UART_FRAME_ERROR };
class HardwareSerial {
public:
    std::deque<uint8_t> input;
    int available() const { return static_cast<int>(input.size()); }
    int read() { if(input.empty())return -1;auto c=input.front();input.pop_front();return c; }
    size_t read(uint8_t *out, size_t size) {
        const size_t n=std::min(size,input.size());
        for(size_t i=0;i<n;++i)out[i]=static_cast<uint8_t>(read());
        return n;
    }
    void setRxTimeout(int) {}
    void setRxFIFOFull(int) {}
    template<class F> void onReceive(F) {}
    template<class F> void onReceiveError(F) {}
    void feed(const std::string &text) { for(auto c:text)input.push_back(static_cast<uint8_t>(c)); }
    // Deliberately no write(): the production bridge must not transmit to this UART.
};
