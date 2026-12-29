#include "task/gps/GpsTask.h"
#include "support/ConsoleStub.h"
#include <HardwareSerial.h>
#include <stdexcept>
#include <cstdio>
using namespace geoputer;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){
    Queue<AppNotification,8> notifications;Queue<ReturnMessage,1> results;
    notifications.initialize();results.initialize();
    HardwareSerial uart{1};
    uart.begin(115200,SERIAL_8N1,15,13);
    uart.incoming="bytes buffered before the GPS task started";
    GpsTask gps(uart,notifications,results);
    check(uart.rx_flushes==0 && !uart.incoming.empty(),"constructing the GPS task leaves the UART alone");
    ReturnMessage pending{};
    GpsRequest request{};request.source=TaskId::Application;request.request_id=1;
    request.kind=MessageKind::StartGpsReception;gps.handle(request,pending);gps.sendReturn(pending);
    ReturnMessage reply{};check(results.receive(reply) && reply.payload.result.status==OperationStatus::Ok,"start reply");
    check(uart.begin_calls==1 && uart.rx_flushes==1 && uart.incoming.empty() && !Serial1.opened,
          "first Start discards stale RX on the injected UART without reopening it");
    const auto initial=reply.payload.result.gps;
    const char* sentence="$GNRMC,010001.000,A,3540.98460,N,14001.63164,E,2.0,140.0,251026,,,A*76\r\n";
    // Repeated Start is idempotent: it cannot reset parser state or send standby commands.
    for(const char* p=sentence;*p;++p)gps.receiver_.feed(*p,1000);
    gps.receiver_.poll(1100);
    const auto received=gps.receiver_.snapshot();
    check(received.received && received.fix.valid && received.sample_seq>initial.sample_seq,"valid receiving fixture");
    uart.incoming="fresh bytes already waiting on the active receiver";
    ++request.request_id;gps.handle(request,pending);gps.sendReturn(pending);
    check(results.receive(reply) && reply.payload.result.gps.revision==received.revision && reply.payload.result.gps.fix.valid,"repeated start preserves current fix");
    check(uart.begin_calls==1 && uart.rx_flushes==1 && !uart.incoming.empty() && uart.sent.empty(),
          "repeat Start preserves fresh RX and does not reopen UART or send GNSS commands");
    // A full return queue retains the completed query while reception can continue.
    results.send(reply);request.kind=MessageKind::GetGpsStatus;++request.request_id;gps.handle(request,pending);
    gps.sendReturn(pending);check(pending.request_id,"full return queue retains result");
    gps.receiver_.poll(5000);check(!gps.receiver_.snapshot().fix.valid,"receiver remains serviced while result waits");
    results.receive(reply);gps.sendReturn(pending);check(!pending.request_id && results.receive(reply) && reply.payload.result.gps.fix.valid,"late return is an immutable snapshot consumed once");
    check(uart.sent.empty(),"queries do not transmit GNSS commands");
    HardwareSerial unavailable_uart{1};
    GpsTask unavailable_gps(unavailable_uart,notifications,results);
    request.kind=MessageKind::StartGpsReception;++request.request_id;
    unavailable_gps.handle(request,pending);unavailable_gps.sendReturn(pending);
    check(results.receive(reply) && reply.payload.result.status==OperationStatus::Unavailable &&
          unavailable_uart.begin_calls==0,"an unavailable system UART is not reopened by the GPS task");
    std::puts("PASS: GPS UART handoff, stale RX discard, idempotent start, zero standby TX and late returns");
}
