// Execute the real capture, queue, TCP and HTTP state machines with fake I/O.
#include "host/WiFi.h"
#include <stdexcept>
#include <errno.h>
#define SCV2_BATCH_MS 100
#define SCV2_PENDING_MAX_MS 500
#define SCV2_UNIQUE_AP
#define SERIAL1_TCP_PORT 8881
#define UART_BAUD1 921600
#define SSID "legacy"
#define VERSION "host-test"
#define SCV2_SOURCE_ID "0123456789abcdef"
#include "../scv2_wireless.h"

uint64_t hostUs = 1000000;
std::map<int,std::shared_ptr<Peer>> peers;
int nextFd = 1, sendLimit = 1000000;
HostWiFi WiFi;
unsigned hostDelayCalls=0;
int send(int fd,const void *data,size_t size,int) {
    if(!sendLimit){errno=EWOULDBLOCK;return -1;}
    size_t n=std::min(size,static_cast<size_t>(sendLimit));
    peers.at(fd)->output.append(static_cast<const char *>(data),n);return static_cast<int>(n);
}
static void require(bool ok) { if(!ok)throw std::runtime_error("wireless host assertion failed"); }

extern "C" __declspec(dllexport) int RunWirelessHostTests() {
    using namespace Scv2Wireless;
    try {
        HardwareSerial uart;
        beginCapture(uart);prepareIdentity();beginNetwork();beginStatus();
        require(std::string(apName)=="SCV2-Bridge-A1B2C3");
        require(std::string(deviceId)=="021122A1B2C3");
        WiFiClient viewer("learn set 1 0 1 0\n");server.pending.push_back(viewer);poll();
        uart.feed("partial\nT2,one\nD1,two\nCLI debug\n");capture(uart);
        hostUs+=100000;poll();
        require(viewer.output().find(",T2,one\n")!=std::string::npos);
        require(viewer.output().find(",D1,two\n")!=std::string::npos);
        require(viewer.output().find("CLI debug")==std::string::npos);
        require(viewer.available()==0); // network input discarded, no HardwareSerial::write exists
        require(captured.load()==2);

        // Fragmented HTTP headers, including a long browser header, remain bounded.
        WiFiClient http("GET /status HTTP/1.1\r\nHost: board\r\nUser-Agent: ");
        statusServer.pending.push_back(http);pollStatus();
        require(http.output().empty());
        http.feed(std::string(220,'x')+"\r\n\r\n");
        for(int i=0;i<10 && http.connected();++i)pollStatus();
        auto response=http.output();
        require(response.find("HTTP/1.1 200 OK\r\n")==0);
        require(response.find("\"read_only\":true")!=std::string::npos);
        require(response.find("\"records\":2")!=std::string::npos);
        auto split=response.find("\r\n\r\n");
        auto length=response.find("Content-Length: ");
        require(split!=std::string::npos && length!=std::string::npos);
        require(std::stoul(response.substr(length+16))==response.size()-split-4);

        WiFiClient mutation("POST /status HTTP/1.1\r\n\r\n");
        statusServer.pending.push_back(mutation);pollStatus();
        require(!mutation.connected() && mutation.output().empty());
        WiFiClient slow("GET /status");statusServer.pending.push_back(slow);pollStatus();
        hostUs+=250000;pollStatus();require(!slow.connected());

        // UART overflow/error resynchronizes at LF and keeps later valid D1.
        auto before=dropped.load();
        uart.feed(std::string(RECORD_BYTES+10,'x')+"\nD1,recovered\n");capture(uart);
        require(dropped.load()==before+1);
        captureError(UART_FRAME_ERROR);uart.feed("discard\nD1,after-error\n");capture(uart);
        require(dropped.load()==before+2);
        hostUs+=100000;poll();
        require(viewer.output().find("D1,recovered\n")!=std::string::npos);
        require(viewer.output().find("D1,after-error\n")!=std::string::npos);

        // A full capture queue drops oldest records; expired records aren't replayed.
        for(unsigned i=0;i<QUEUE_RECORDS+4;++i){uart.feed("T2,queued\n");capture(uart);}
        require(dropped.load()==before+6);
        auto outputSize=viewer.output().size();
        hostUs+=MAX_QUEUE_AGE_US+1;poll();
        require(viewer.output().size()==outputSize);
        require(dropped.load()==before+6+QUEUE_RECORDS);

        // Partial/non-writable TCP writes cannot stall the state machine indefinitely.
        sendLimit=2;uart.feed("D1,partial\n");capture(uart);hostUs+=100000;poll();
        require(batchLength>sent && sent==2);
        sendLimit=0;hostUs+=SCV2_PENDING_MAX_MS*1000ULL;poll();
        require(!viewer.connected() && !batchLength);
        sendLimit=1000000;

        // A sustained RX burst must return after a fixed budget and yield.
        // HTTP can make progress between callbacks with UART data still queued.
        uart.feed(std::string(4096,'x')+"\nD1,after-burst\n");
        auto bytesBefore=rxBytes.load();auto delaysBefore=hostDelayCalls;
        capture(uart);
        require(rxBytes.load()-bytesBefore==CAPTURE_BUDGET_BYTES);
        require(uart.available()>0 && hostDelayCalls==delaysBefore+1);
        WiFiClient duringBurst("GET /status HTTP/1.1\r\n\r\n");
        statusServer.pending.push_back(duringBurst);pollStatus();
        require(duringBurst.output().find("HTTP/1.1 200 OK")==0);
        while(uart.available())capture(uart);
        require(rxPriority.load()==2 && rxStackBytes.load()==1200);
        return 0;
    } catch (...) { return 1; }
}
