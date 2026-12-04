#include "wifi/WifiCredentials.h"
#include "wifi/WifiQrCode.h"
#include "wifi/WifiHost.h"
#include "wifi/WifiPortal.h"
#include <Preferences.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
using namespace geoputer;
namespace {
uint32_t sequence=0;
uint32_t randomWord(){return sequence++;}
uint32_t constantWord(){return 0;}
void image(const wifi::QrCode& code,const char* filename) {
    auto* f=std::fopen(filename,"wb");assert(f);std::fprintf(f,"P5\n100 100\n255\n");
    for(unsigned y=0;y<100;++y)for(unsigned x=0;x<100;++x) {
        const unsigned off=code.offset(),cell=code.cell();
        const bool dark=x>=off && y>=off && x<off+code.size()*cell && y<off+code.size()*cell && code.dark((x-off)/cell,(y-off)/cell);
        std::fputc(dark?0:255,f);
    }
    assert(!std::fclose(f));
}

size_t dnsQuery(uint8_t (&packet)[512], std::string_view host, uint8_t type) {
    std::memset(packet,0,sizeof(packet));
    packet[0]=0x12;packet[1]=0x34;packet[2]=1;packet[5]=1;
    size_t pos=12;
    while(!host.empty()){
        const auto end=host.find('.');
        const auto label=host.substr(0,end);
        assert(label.size()<=63);
        packet[pos++]=static_cast<uint8_t>(label.size());
        std::memcpy(packet+pos,label.data(),label.size());
        pos+=label.size();
        if(end==host.npos)break;
        host.remove_prefix(end+1);
    }
    packet[pos+2]=type;
    packet[pos+4]=1;
    return pos+5;
}

void testPortal() {
    uint8_t packet[512];
    for(const auto& probe:wifi::PortalProbes){
        assert(wifi::findPortalProbe(probe.host,probe.path)==&probe);
        assert(!wifi::findPortalProbe(probe.host,"/api/download"));
        const auto query=dnsQuery(packet,probe.host,1);
        for(size_t short_size=0;short_size<query;++short_size)
            assert(wifi::makePortalDnsReply(packet,short_size,sizeof(packet))==0);
        const auto reply=wifi::makePortalDnsReply(packet,query,sizeof(packet));
        assert(reply==query+16);
        assert(packet[0]==0x12 && packet[1]==0x34 && packet[2]==0x85 && packet[7]==1);
        assert(std::memcmp(packet+reply-4,wifi::AccessPointAddress,4)==0);
    }
    const auto query=dnsQuery(packet,"ConnectivityCheck.Gstatic.com",28);
    assert(wifi::makePortalDnsReply(packet,query,sizeof(packet))==query && packet[7]==0);
    const auto edns=dnsQuery(packet,"connectivitycheck.gstatic.com",1);
    packet[11]=1; // Additional OPT with an empty option list.
    packet[edns+2]=41;packet[edns+3]=2;
    assert(wifi::makePortalDnsReply(packet,edns+11,sizeof(packet))==edns+16 && packet[11]==0);
    const auto unknown=dnsQuery(packet,"example.com",1);
    assert(wifi::makePortalDnsReply(packet,unknown,sizeof(packet))==0);
    const auto compressed=dnsQuery(packet,"captive.apple.com",1);
    packet[12]=0xc0;
    assert(wifi::makePortalDnsReply(packet,compressed,sizeof(packet))==0);
    assert(wifi::findPortalProbe("ConnectivityCheck.Gstatic.com:80","/generate_204")->android);
    assert(!wifi::findPortalProbe("connectivitycheck.gstatic.com.example.com","/generate_204"));
}
}
int main(int argc,char** argv) {
    assert(argc==3);Preferences::records.clear();
    char first[17]="unchanged",out[17]{};
    assert(wifi::loadOrCreatePassword(first,randomWord) && std::strlen(first)==16);
    const auto writes=Preferences::write_calls;
    assert(wifi::loadOrCreatePassword(out,nullptr) && !std::strcmp(first,out) && writes==Preferences::write_calls);
    assert(wifi::regeneratePassword(out,randomWord) && std::strcmp(first,out));
    char persisted[17];std::strcpy(persisted,out);
    Preferences::fail_write=true;std::strcpy(out,"preserve");assert(!wifi::regeneratePassword(out,randomWord));
    assert(!std::strcmp(out,"preserve"));Preferences::fail_write=false;
    assert(wifi::loadOrCreatePassword(out,nullptr) && !std::strcmp(out,persisted));
    Preferences::fail_read=true;assert(!wifi::regeneratePassword(out,randomWord));assert(!wifi::loadOrCreatePassword(out,randomWord));Preferences::fail_read=false;
    Preferences::fail_open=true;assert(!wifi::loadOrCreatePassword(out,randomWord));Preferences::fail_open=false;
    Preferences::records.clear();assert(wifi::loadOrCreatePassword(out,constantWord));
    const auto before=Preferences::write_calls;assert(!wifi::regeneratePassword(out,constantWord) && before==Preferences::write_calls);
    WifiView view{};std::strcpy(view.ssid,"Geoputer-ABCD");std::strcpy(view.password,"ABCD2345EFGH6789");std::strcpy(view.url,"http://192.168.4.1/");
    wifi::QrCode qr;assert(qr.update(view,WifiPage::ConnectionQr));
    assert(!std::strcmp(qr.payload(),"WIFI:T:WPA;S:Geoputer-ABCD;P:ABCD2345EFGH6789;;"));
    assert(qr.size()==37 && qr.cell()==2 && qr.offset()>=4*qr.cell());image(qr,argv[1]);
    assert(qr.update(view,WifiPage::ConnectionQr)); // Cached update preserves the matrix.
    assert(qr.update(view,WifiPage::WebQr) && !std::strcmp(qr.payload(),view.url));
    assert(qr.size()==25 && qr.cell()==3 && qr.offset()>=4*qr.cell());image(qr,argv[2]);
    view.url[0]=0;assert(!qr.update(view,WifiPage::WebQr) && !qr.valid());
    std::strcpy(view.ssid,"A;B:C\\D,\"");char text[96];assert(wifi::connectionPayload(view,text,sizeof(text)));
    assert(std::strstr(text,"S:A\\;B\\:C\\\\D\\,\\\";P:"));assert(!wifi::connectionPayload(view,text,5));
    std::memset(view.ssid,'x',sizeof(view.ssid));assert(!wifi::connectionPayload(view,text,sizeof(text)));
    assert(wifi::canonicalHost("192.168.4.1","192.168.4.1"));assert(wifi::canonicalHost("192.168.4.1:80","192.168.4.1"));
    assert(!wifi::canonicalHost("192.168.4.1.evil","192.168.4.1"));assert(!wifi::canonicalHost("evil","192.168.4.1"));
    for (const char* host : {"captive.apple.com", "connectivitycheck.gstatic.com", "www.msftconnecttest.com"})
        assert(!wifi::canonicalHost(host,"192.168.4.1"));
    testPortal();
    std::puts("PASS portal DNS and HTTP probe allowlist: known hosts, EDNS, no AAAA answer, malformed input and unknown hosts");
    std::puts("PASS Wi-Fi setup: persistent random credentials, regeneration, NVS failures, same-password rejection, bounded QR encoding/quiet zones, payload escaping and canonical host validation");
}
