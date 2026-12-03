#include "GpsUiScreens.h"
#include "ScreenPainter.h"
#include "MapPaintView.h"
#include "PlacePresentation.h"
#include "SettingsText.h"
#include "../../utils/UiTextClip.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace geoputer {
namespace {

constexpr int MapTop = 18;
constexpr int MapHeight = map::MaxHeight;
constexpr int MapWidth = map::MaxWidth;

const char* mapErrorMessage(map::Error error, bool japanese) {
    if (!japanese) return map::errorText(error);
    switch (error) {
        case map::Error::NoFix: return "GPSの測位を待っています";
        case map::Error::NoDataset: return "データセット未選択";
        case map::Error::NoCard: return "SDカードが利用できません";
        case map::Error::NoMemory: return "地図用のメモリが不足";
        case map::Error::TooLarge: return "地図が大きすぎます";
        case map::Error::ReadError: return "地図を読み込めません";
        case map::Error::Stale: return "地図データが変わりました";
        case map::Error::InvalidInput: return "地図の位置が不正です";
        default: return "";
    }
}

void drawMapMessage(ScreenPainter& painter, const char* first, bool japanese, const char* second = nullptr) {
    constexpr unsigned Columns = 28; // 224 pixels, with room on both sides.
    constexpr int FontHeight = 16, RowStep = 20;
    const unsigned rows = second ? 2 : uiTextLines(first,japanese,0,nullptr,0,Columns);
    const auto role = japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    const int top = MapTop + (MapHeight - FontHeight - RowStep * (static_cast<int>(rows)-1)) / 2;
    char line[Columns * 2 + 1];
    for (unsigned row=0;row<rows;++row) {
        const char* text = first;
        if (second) text = row ? second : first;
        else {
            uiTextLines(first,japanese,row,line,sizeof(line),Columns);
            text = line;
        }
        const int x = (MapWidth - PixelFont::width(text,role)) / 2;
        painter.drawText(x,top+RowStep*row,text,role,TFT_WHITE);
    }
}

} // namespace

void MapScreen::draw(ScreenPainter& painter, const GpsUiModel& model) {
    const auto& data = model.data();
    drawMapFrame(painter, {model.mapFrame(), model.mapCursor(), data.map,
                      {data.place, data.place_state, data.dataset.place_text_mode,
                       data.settings.language == UiLanguage::Japanese},
                      placeIssue(data), data.gps.fix.valid && data.gps.reception == GpsReception::Fix});
}

void drawMapFrame(ScreenPainter& painter, const MapPaintView& view, LogReadError log_error) {
    auto& canvas = painter.canvas();
    const auto& image = view.frame.image();
    const auto& info = view.frame.info();
    canvas.fillRect(0,MapTop-1,MapWidth,MapHeight+2,TFT_BLACK);
    const bool japanese = view.place.japanese;
    if (log_error!=LogReadError::None) {
        const auto language = japanese ? UiLanguage::Japanese : UiLanguage::English;
        drawMapMessage(painter,settingsMessage(language,logReadErrorName(log_error)),japanese);
        return;
    }
    if (datasetInactive(view.dataset_issue)) {
        const auto issue = datasetIssueText(view.dataset_issue,japanese);
        drawMapMessage(painter,issue.first,japanese,issue.second);
        return;
    }
    if (view.state.error!=map::Error::None) {
        drawMapMessage(painter,mapErrorMessage(view.state.error,japanese),japanese);
        return;
    }
    for(unsigned y=0;y<image.height();++y)for(unsigned x=0;x<image.width();++x) {
        const auto pixel=image.get(x,y);if(pixel)canvas.drawPixel(x,y+18,pixel==2?TFT_WHITE:TFT_DARKGREY);
    }
    // Glyph-only outlines keep the entire map visible behind the labels.
    auto overlay=[&](int x,int y,const char* value,TextRole role,uint16_t color) {
        for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)
            if(dx || dy)painter.drawText(x+dx,y+dy,value,role,TFT_BLACK);
        painter.drawText(x,y,value,role,color);
    };
    const auto shown_scale=image.bytes()?info.request.scale:view.state.scale;
    overlay(4,22,map::scaleText(shown_scale),TextRole::UI,TFT_CYAN);
    overlay(227,22,"N",TextRole::UI,TFT_WHITE);
    if(view.show_point_number) {
        char point[16];std::snprintf(point,sizeof(point),"#%lu",static_cast<unsigned long>(view.point_number));
        overlay(220-static_cast<int>(std::strlen(point))*8,22,point,TextRole::UI,TFT_WHITE);
    }
    canvas.fillRect(229,34,3,13,TFT_BLACK);
    canvas.fillRect(230,35,1,11,TFT_LIGHTGREY);
    for(int i=0;i<4;++i){canvas.drawPixel(230-i,35+i,TFT_LIGHTGREY);canvas.drawPixel(230+i,35+i,TFT_LIGHTGREY);}
    if(image.bytes()) {
        const double desired=50*info.meters_per_pixel,base=std::pow(10.0,std::floor(std::log10(desired)));
        double distance=base;
        for(double factor:{1.,2.,5.,10.})if(std::abs(base*factor-desired)<std::abs(distance-desired) && std::lround(base*factor/info.meters_per_pixel)<=70)distance=base*factor;
        const int length=std::max(1,int(std::lround(distance/info.meters_per_pixel))),left=44,right=left+length;
        char scale[24];if(distance>=1000)std::snprintf(scale,sizeof(scale),"%.1fkm",distance/1000);
        else if(distance>=1)std::snprintf(scale,sizeof(scale),"%.0fm",distance);
        else std::snprintf(scale,sizeof(scale),"%.3fm",distance);
        overlay(left,22,scale,TextRole::UI,TFT_WHITE);
        canvas.fillRect(left-1,33,length+3,3,TFT_BLACK);
        canvas.fillRect(left-1,30,3,9,TFT_BLACK);canvas.fillRect(right-1,30,3,9,TFT_BLACK);
        canvas.drawFastHLine(left,34,length+1,TFT_LIGHTGREY);
        canvas.fillRect(left,31,1,7,TFT_LIGHTGREY);canvas.fillRect(right,31,1,7,TFT_LIGHTGREY);
    }
    // Current-position names arrive through the same point/code/name caches as
    // Live Place. Neither an old frame nor an in-flight frame owns these rows.
    if(view.place.lines[0][0] || view.place.lines[1][0] || view.place.state==PlaceState::Ready) {
        char first[config::PlaceCachedLineBytes],second[config::PlaceCachedLineBytes];
        fitPlaceDisplayLine(view.place.lines[0],first,view.place.mode,true);
        fitPlaceDisplayLine(view.place.lines[1],second,view.place.mode);
        overlay(4,88,first,TextRole::UI,TFT_WHITE);
        overlay(4,100,second,placeRole(view.place.mode),TFT_WHITE);
    } else if(view.place.state==PlaceState::NotFound) {
        overlay(4,88,"NO REGION",TextRole::UI,TFT_WHITE);
    }
    // Draw last so the moving marker remains visible over the two place rows.
    const auto& cursor=view.cursor;
    const double px=info.width/2+cursor.x,py=info.height/2+cursor.y;
    if(image.bytes() && cursor.valid && px>=0 && px<image.width() && py>=0 && py<image.height()) {
        const int cx=std::lround(px),cy=18+std::lround(py);
        auto pixel=[&](int x,int y,uint16_t color) {
            if(x>=0 && x<240 && y>=18 && y<119)canvas.drawPixel(x,y,color);
        };
        const auto color=view.active_cursor?TFT_CYAN:TFT_DARKGREY;
        for(int y=-8;y<=8;++y)for(int x=-8;x<=8;++x)pixel(cx+x,cy+y,TFT_BLACK);
        for(int y=-5;y<=5;++y)for(int x=-5;x<=5;++x)if(std::abs(x)+std::abs(y)==5)pixel(cx+x,cy+y,color);
        for(int i=8;i<=10;++i) {pixel(cx-i,cy,color);pixel(cx+i,cy,color);pixel(cx,cy-i,color);pixel(cx,cy+i,color);}
        pixel(cx,cy,TFT_WHITE);
    }
}

}  // namespace geoputer
