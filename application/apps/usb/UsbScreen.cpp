#include "UsbScreen.h"
#include "../../task/ui/SdCardIcon.h"
#include "../../task/ui/SettingsLayout.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace geoputer {

void UsbScreen::draw(ScreenPainter& painter, const UsbUiModel& model) {
    const auto page=model.usbPage();
    const auto& data=model.data();const auto& usb=data.storage.usb;
    const auto& job=data.storage.export_job;const auto& files=data.browse();
    const bool ja=data.settings.language==UiLanguage::Japanese;
    const auto selected=model.snapshot().selected_setting;
    auto large=[&](int x,int y,const char* value,uint16_t color=TFT_WHITE) {
        painter.drawText(x,y,value,TextRole::Ascii8x16,color);
    };
    constexpr int header_y=SettingsLayout::HeaderTextY;
    painter.text(4,header_y,page==UsbPage::Menu?"USB":"EXPORT");
    painter.canvas().drawFastHLine(0,118,240,TFT_DARKGREY);
    char line[80];
    if(page==UsbPage::Menu) {
        const char* state=!usb.ready?"NO SD":usb.io_error?"SD ERROR":"SD READY";
        painter.text(sd_icon::HeaderRight-8*std::strlen(state),header_y,state,!usb.ready||usb.io_error?TFT_RED:TFT_GREEN);
        large(12,31,ja?(usb.ejected?"取り外し済み":usb.connected?"接続中":"未接続"):
                       (usb.ejected?"Safely ejected":usb.connected?"PC connected":"Not connected"),
              usb.connected&&!usb.ejected?TFT_GREEN:TFT_YELLOW);
        if(data.message[0]){std::snprintf(line,sizeof(line),"%.28s",data.message);painter.text(12,53,line,TFT_RED);}
        else painter.text(12,53,"GPX / KML / CSV",TFT_LIGHTGREY);
        painter.text(4,selected?100:76,">",TFT_CYAN);
        large(20,72,ja?"ログを書き出す":"Export logs",!usb.ready?TFT_DARKGREY:!selected?TFT_CYAN:TFT_WHITE);
        painter.childMarker(72,!usb.ready?TFT_DARKGREY:!selected?TFT_CYAN:TFT_WHITE);
        large(20,96,ja?"ロガーへ戻る":"Return to logger",selected?TFT_CYAN:TFT_WHITE);
        return;
    }
    if(page==UsbPage::Files) {
        std::snprintf(line,sizeof(line),"%u/%u",files.count?selected+1:0,files.count);painter.text(sd_icon::HeaderRight-8*std::strlen(line),header_y,line,TFT_LIGHTGREY);
        large(12,28,ja?"ログを選択":"Select a log");
        if(files.loading || files.error!=LogReadError::None)return;
        if(!files.count)large(12,56,ja?"ログがありません":"No logs found",TFT_LIGHTGREY);
        for(unsigned n=0;n<files.count && n<4;++n) {
            if(n==selected)painter.text(4,52+n*18,">",TFT_CYAN);
            char name[28];std::snprintf(name,sizeof(name),"%.27s",files.names[n]);
            painter.text(20,52+n*18,name,n==selected?TFT_CYAN:TFT_WHITE);
        }
    } else if(page==UsbPage::Format) {
        std::snprintf(line,sizeof(line),"%u/3",selected+1);painter.text(sd_icon::HeaderRight-24,header_y,line,TFT_LIGHTGREY);
        large(12,28,ja?"形式を選択":"Select a format");
        const char* name=model.usbFile()<files.count?files.names[model.usbFile()]:"";
        std::snprintf(line,sizeof(line),"%.29s",name);painter.text(4,49,line,TFT_LIGHTGREY);
        if(std::strlen(name)>29)painter.text(4,59,name+29,TFT_LIGHTGREY);
        for(unsigned n=0;n<3;++n) {
            if(n==selected)painter.text(4,74+n*16,">",TFT_CYAN);
            large(20,70+n*16,exportFormatName(static_cast<ExportFormat>(n)),n==selected?TFT_CYAN:TFT_WHITE);
        }
    } else if(page==UsbPage::Progress || page==UsbPage::Busy) {
        painter.text(sd_icon::HeaderRight-24,header_y,exportFormatName(job.format),TFT_CYAN);
        large(12,31,ja?(page==UsbPage::Progress?"書き出し中":"準備中"):
                             (page==UsbPage::Progress?"Exporting":"Preparing"),TFT_YELLOW);
        std::snprintf(line,sizeof(line),"%.29s",job.name);painter.text(4,53,line);
        if(std::strlen(job.name)>29)painter.text(4,63,job.name+29);
        if(page==UsbPage::Progress) {
            const unsigned percent=job.total?static_cast<uint64_t>(job.processed)*100/job.total:0;
            std::snprintf(line,sizeof(line),"%lu / %lu",static_cast<unsigned long>(job.processed),static_cast<unsigned long>(job.total));
            painter.text(12,78,line);
            std::snprintf(line,sizeof(line),"%u%%",percent);large(236-PixelFont::width(line,TextRole::Ascii8x16),74,line,TFT_GREEN);
            painter.canvas().drawRect(12,98,216,8,TFT_DARKGREY);painter.canvas().fillRect(13,99,214*std::min(percent,100u)/100,6,TFT_GREEN);
        }
    } else {
        painter.text(sd_icon::HeaderRight-24,header_y,exportFormatName(job.format),TFT_CYAN);
        std::snprintf(line,sizeof(line),"%.29s",job.name);painter.text(4,75,line,TFT_LIGHTGREY);
        if(std::strlen(job.name)>29)painter.text(4,85,job.name+29,TFT_LIGHTGREY);
        if(job.error==ExportError::Corrupt) {
            std::snprintf(line,sizeof(line),"RECORD: %lu",static_cast<unsigned long>(job.failed_record));painter.text(12,96,line);
        }
    }
}

} // namespace geoputer
