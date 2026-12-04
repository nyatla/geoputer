#include "WifiScreen.h"
#include "../../task/ui/SettingsLayout.h"
#include <cstdio>
#include <cstring>

namespace geoputer {

void WifiScreen::draw(ScreenPainter& painter, const WifiUiModel& model, const wifi::QrCode& qr) {
    const auto& data=model.data();const auto& wifi=data.storage.wifi;const auto page=model.wifiPage();
    const bool ja=data.settings.language==UiLanguage::Japanese;
    painter.text(4,SettingsLayout::HeaderTextY,"WI-FI FILES");
    char number[8];std::snprintf(number,sizeof(number),"%u/3",static_cast<unsigned>(page)+1);painter.text(128,SettingsLayout::HeaderTextY,number,TFT_LIGHTGREY);
    if(page==WifiPage::Text) {
        painter.text(4,25,"SSID",TFT_LIGHTGREY);painter.drawText(4,36,wifi.ssid,TextRole::Ascii8x16,TFT_CYAN);
        painter.text(4,56,"PASSWORD",TFT_LIGHTGREY);painter.drawText(4,67,wifi.password,TextRole::Ascii8x16,TFT_WHITE);
        painter.text(4,88,wifi.url,TFT_CYAN);
        char state[40];std::snprintf(state,sizeof(state),"%s / %u CLIENT / %s",wifiPhaseName(wifi.phase),wifi.clients,
            data.storage.card_state==CardState::Mounted?"SD OK":"NO SD");
        painter.text(4,103,wifi.error!=WifiError::None?wifiErrorName(wifi.error):data.message[0] && wifi.phase!=WifiPhase::Failed?data.message:state,wifi.phase==WifiPhase::Failed?TFT_RED:TFT_LIGHTGREY);
        return;
    }
    if(qr.valid()) {
        constexpr int left=4,top=18;
        painter.canvas().fillRect(left,top,wifi::QrCode::Area,wifi::QrCode::Area,TFT_WHITE);
        const auto cell=qr.cell(),offset=qr.offset();
        for(unsigned y=0;y<qr.size();++y)for(unsigned x=0;x<qr.size();++x)
            if(qr.dark(x,y))painter.canvas().fillRect(left+offset+x*cell,top+offset+y*cell,cell,cell,TFT_BLACK);
    } else {painter.text(12,55,wifi.phase==WifiPhase::Starting?"WAITING":"NO QR",TFT_LIGHTGREY);}
    const bool network=page==WifiPage::ConnectionQr;
    painter.text(110,25,network?"CONNECT QR":"WEB QR",TFT_CYAN);
    const auto label_role=ja?TextRole::UiLarge:TextRole::Ascii8x16;
    if(network) {
        painter.drawText(110,40,ja?"QRで接続":"Scan to join",label_role);
        painter.text(110,64,"SSID",TFT_LIGHTGREY);
        char prefix[16]{};std::strncpy(prefix,wifi.ssid,15);painter.drawText(110,74,prefix,TextRole::Ascii8x16,TFT_WHITE);
        if(std::strlen(wifi.ssid)>15)painter.drawText(110,90,wifi.ssid+15,TextRole::Ascii8x16,TFT_WHITE);
    } else if(wifi.url[0]) {
        painter.drawText(110,39,ja?"QRで開く":"Scan to open",label_role);
        painter.drawText(110,57,ja?"またはURL入力":"Or enter URL",label_role);
        const auto* scheme=std::strstr(wifi.url,"://");
        const auto* host=scheme?scheme+3:wifi.url;
        char address[16]{};
        std::strncpy(address,host,sizeof(address)-1);
        if(auto* slash=std::strchr(address,'/'))*slash='\0';
        painter.text(110,75,"http://",TFT_LIGHTGREY);
        painter.drawText(110,84,address,TextRole::Ascii8x16);
    }
    if(!network && ja && wifi.phase!=WifiPhase::Stopping && wifi.phase!=WifiPhase::Failed) {
        painter.largeText(110,102,wifi.clients?"接続済み":"未接続",wifi.clients?TFT_GREEN:TFT_LIGHTGREY);
    } else {
        const auto* state=wifi.phase==WifiPhase::Stopping?"RESTARTING...":wifi.phase==WifiPhase::Failed?"ERROR / TEXT >":wifi.clients?"CONNECTED":"NOT CONNECTED";
        painter.text(110,109,state,wifi.phase==WifiPhase::Failed?TFT_RED:wifi.clients?TFT_GREEN:TFT_LIGHTGREY);
    }
}

} // namespace geoputer
