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
    painter.drawText(110,40,network?(ja?"QRで接続":"Scan to join"):(ja?"管理画面":"Open browser"),
        ja?TextRole::UiLarge:TextRole::Ascii8x16,TFT_WHITE);
    if(network) {
        painter.text(110,64,"SSID",TFT_LIGHTGREY);
        char prefix[16]{};std::strncpy(prefix,wifi.ssid,15);painter.drawText(110,74,prefix,TextRole::Ascii8x16,TFT_WHITE);
        if(std::strlen(wifi.ssid)>15)painter.drawText(110,90,wifi.ssid+15,TextRole::Ascii8x16,TFT_WHITE);
    } else {
        painter.text(110,65,"HTTP",TFT_LIGHTGREY);
        const auto* host=std::strstr(wifi.url,"://");painter.drawText(110,77,host?host+3:wifi.url,TextRole::Ascii8x16,TFT_WHITE);
        painter.text(110,95,"SCAN TO OPEN",TFT_LIGHTGREY);
    }
    const auto* state=wifi.phase==WifiPhase::Stopping?"RESTARTING...":wifi.phase==WifiPhase::Failed?"ERROR / TEXT >":wifi.clients?"CONNECTED":"NOT CONNECTED";
    painter.text(110,109,state,wifi.phase==WifiPhase::Failed?TFT_RED:wifi.clients?TFT_GREEN:TFT_LIGHTGREY);
}

} // namespace geoputer
