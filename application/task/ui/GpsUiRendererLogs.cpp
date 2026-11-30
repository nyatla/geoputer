#include "GpsUiScreens.h"
#include "ScreenPainter.h"
#include "LogPresentation.h"
#include "PlacePresentation.h"
#include "SettingsLayout.h"
#include "GpsHeaderLayout.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace geoputer {

void LogExportScreen::draw(ScreenPainter& painter, const LogBrowserView& view, uint8_t selected, UiLanguage language) {
    const bool japanese = language == UiLanguage::Japanese;
    char line[64];
    const auto& job=view.export_job;
    const auto role=japanese?TextRole::UiLarge:TextRole::Ascii8x16;
    painter.text(4,SettingsLayout::HeaderTextY,"EXPORT",TFT_LIGHTGREY);
    if(job.phase==ExportPhase::Selecting) {
        painter.drawText(12,28,japanese?"形式を選択":"Select a format",role,TFT_WHITE);
        std::snprintf(line,sizeof(line),"%.29s",job.name);painter.text(4,49,line,TFT_LIGHTGREY);
        if(std::strlen(job.name)>29)painter.text(4,59,job.name+29,TFT_LIGHTGREY);
        for(unsigned n=0;n<3;++n) {
            const auto color=n==selected?TFT_CYAN:TFT_WHITE;
            if(n==selected)painter.text(4,74+n*16,">",TFT_CYAN);
            painter.drawText(20,70+n*16,exportFormatName(static_cast<ExportFormat>(n)),TextRole::Ascii8x16,color);
        }
    } else if(job.phase==ExportPhase::Running) {
        painter.text(116,SettingsLayout::HeaderTextY,exportFormatName(job.format),TFT_CYAN);
        painter.drawText(12,31,japanese?"書き出し中":"Exporting",role,TFT_YELLOW);
        std::snprintf(line,sizeof(line),"%.29s",job.name);painter.text(4,53,line);
        if(std::strlen(job.name)>29)painter.text(4,63,job.name+29);
        const unsigned percent=job.total?static_cast<uint64_t>(job.processed)*100/job.total:0;
        std::snprintf(line,sizeof(line),"%lu / %lu",static_cast<unsigned long>(job.processed),static_cast<unsigned long>(job.total));painter.text(12,78,line);
        std::snprintf(line,sizeof(line),"%u%%",percent);painter.valueText(184,236,78,line,TFT_GREEN);
        painter.canvas().drawRect(12,98,216,8,TFT_DARKGREY);
        painter.canvas().fillRect(13,99,214*std::min(percent,100u)/100,6,TFT_GREEN);
    } else if(job.phase==ExportPhase::Complete) {
        painter.text(116,SettingsLayout::HeaderTextY,exportFormatName(job.format),TFT_CYAN);
        painter.drawText(12,31,japanese?"書き出し完了":"Export complete",role,TFT_GREEN);
        painter.text(12,55,"/geoputer/export/",TFT_LIGHTGREY);
        char name[ExportNameBytes];std::snprintf(name,sizeof(name),"%s%s",job.name,exportExtension(job.format));
        std::snprintf(line,sizeof(line),"%.29s",name);painter.text(4,69,line);
        if(std::strlen(name)>29)painter.text(4,79,name+29);
    } else {
        painter.drawText(12,31,japanese?"書き出し失敗":"Export failed",role,TFT_RED);
        painter.text(4,57,exportErrorName(job.error),TFT_RED);
        std::snprintf(line,sizeof(line),"%.29s",job.name);painter.text(4,75,line,TFT_LIGHTGREY);
        if(std::strlen(job.name)>29)painter.text(4,85,job.name+29,TFT_LIGHTGREY);
        if(job.error==ExportError::Corrupt) {
            std::snprintf(line,sizeof(line),"RECORD: %lu",static_cast<unsigned long>(job.failed_record));painter.text(12,96,line);
        }
    }
}

void LogPropertiesScreen::draw(ScreenPainter& painter, const LogBrowserView& view, const Settings& settings) {
    char line[64];
    painter.text(4,SettingsLayout::HeaderTextY,"PROPERTIES",TFT_LIGHTGREY);
    char name[29];logListDisplayName(view.name,name);painter.text(4,25,name,TFT_WHITE);
    if(!view.loading) {
        painter.text(4,43,"POINTS");std::snprintf(line,sizeof(line),"%lu",static_cast<unsigned long>(view.summary.records));painter.valueText(68,236,43,line);
        painter.text(4,55,"SIZE");std::snprintf(line,sizeof(line),"%llu B",static_cast<unsigned long long>(view.summary.bytes));painter.valueText(68,236,55,line);
        char date[24];formatLogDateTime(view.summary.first_utc,date,sizeof(date),settings.utc_offset_hours);painter.text(4,67,"FROM");painter.valueText(44,236,67,date);
        formatLogDateTime(view.summary.last_utc,date,sizeof(date),settings.utc_offset_hours);painter.text(4,79,"TO");painter.valueText(44,236,79,date);
        painter.text(4,91,"SPAN");
        if(view.summary.first_utc!=UINT64_MAX && view.summary.last_utc!=UINT64_MAX && view.summary.last_utc>=view.summary.first_utc) {
            const auto seconds=(view.summary.last_utc-view.summary.first_utc)/1000;
            std::snprintf(line,sizeof(line),"%llu:%02u:%02u",static_cast<unsigned long long>(seconds/3600),unsigned(seconds/60%60),unsigned(seconds%60));
        } else std::strcpy(line,"--");
        painter.valueText(44,236,91,line);
        std::snprintf(line,sizeof(line),"UTC%c%02d / %s",settings.utc_offset_hours<0?'-':'+',
                      settings.utc_offset_hours<0?-settings.utc_offset_hours:settings.utc_offset_hours,
                      view.summary.tail?"INCOMPLETE TAIL":"SAVED POINTS");
        painter.text(4,103,line,view.summary.tail?TFT_YELLOW:TFT_LIGHTGREY);
    }
    if(!view.loading && view.error!=LogReadError::None) {
        painter.text(4,110,logReadErrorName(view.error),TFT_RED);
    }
}

void LogListScreen::draw(ScreenPainter& painter, const GpsUiModel& model, uint8_t selected) {
    const auto& view = model.data().browse();
    char line[64];
    for(unsigned n=0;n<view.count && n<LogListRows;++n) {
        const int y=27+n*12;
        const auto color=view.loading?TFT_DARKGREY:n==selected?TFT_CYAN:TFT_WHITE;
        painter.text(4,y,n==selected?">":" ",color);
        char name[29];logListDisplayName(view.names[n],name);
        painter.text(20,y,name,color);
        if(view.active_mask&(1u<<n)) painter.text(228,y,"R",TFT_GREEN);
    }
    if(!view.count && !view.loading && view.error==LogReadError::None) painter.text(4,47,"NO LOG FILES",TFT_LIGHTGREY);
    const auto pages=(uint64_t(view.total_files)+LogListRows-1)/LogListRows;
    std::snprintf(line,sizeof(line),"%lu/%lu",static_cast<unsigned long>(view.count?view.page+1:0),static_cast<unsigned long>(pages));
    if(!view.loading && view.error==LogReadError::None) {
        painter.text(4,106,line,TFT_LIGHTGREY);
        if(view.count && selected<view.count) {
            std::snprintf(line,sizeof(line),"%lu PTS",static_cast<unsigned long>(view.list_records[selected]));
            painter.valueText(124,236,106,line,TFT_LIGHTGREY);
        }
    }
    if(view.loading && view.deleting)painter.text(4,106,"DELETING...",TFT_YELLOW);
    if(!view.loading && view.error!=LogReadError::None && !model.confirming()) {
        painter.text(4,106,logReadErrorName(view.error),TFT_RED);
    }
}

void LogPointScreen::draw(ScreenPainter& painter) const {
    if (!log_.map_mode) {
        drawText(painter);
        return;
    }
    drawMapFrame(painter, map_);
    if (!log_.loading && log_.error != LogReadError::None)
        painter.paintText(4, 48, logReadErrorName(log_.error), TextRole::UI, ScreenInk::Error);
}

void LogPointScreen::drawText(ScreenPainter& painter) const {
    const auto& view = log_;
    const auto& place = map_.place;
    const Settings fallback = defaultSettings();
    const auto& settings = validSettings(settings_) ? settings_ : fallback;
    const bool japanese = settings.language == UiLanguage::Japanese;
    const auto text = [&](int x, int y, const char* value, ScreenInk ink = ScreenInk::White) {
        painter.paintText(x, y, value, TextRole::UI, ink);
    };
    const auto valueText = [&](int left, int right, int y, const char* value) {
        painter.valueText(left, right, y, value);
    };
    char line[64];
    text(4, SettingsLayout::HeaderTextY, "POINT", ScreenInk::Muted);
    std::snprintf(line,sizeof(line),"%lu/%lu",static_cast<unsigned long>(view.summary.records?view.index+1:0),static_cast<unsigned long>(view.summary.records));
    valueText(52,gps_header::TitleRight,SettingsLayout::HeaderTextY,line);
    if(view.point.valid) {
        char date[24]; formatLogDateTime(view.point.fields&GpsTime?view.point.utc_epoch_ms:UINT64_MAX,date,sizeof(date),settings.utc_offset_hours);
        std::snprintf(line,sizeof(line),"%s UTC%c%02d",date,settings.utc_offset_hours<0?'-':'+',
                      settings.utc_offset_hours<0?-settings.utc_offset_hours:settings.utc_offset_hours);
        text(4,27,line);
        text(4,43,"LAT");std::snprintf(line,sizeof(line),"%+.6f",view.point.latitude);valueText(28,116,43,line);
        text(124,43,"LON");std::snprintf(line,sizeof(line),"%+.6f",view.point.longitude);valueText(148,236,43,line);
        if(view.point.fields&GpsSpeed) std::snprintf(line,sizeof(line),"%.1f",view.point.speed_kmh); else std::snprintf(line,sizeof(line),"--");
        text(4,55,"SPD");valueText(28,84,55,line);text(84,55,"km/h");
        if(view.point.fields&GpsCourse) std::snprintf(line,sizeof(line),"%.1f",view.point.course_deg); else std::snprintf(line,sizeof(line),"--");
        text(124,55,"HDG");valueText(148,212,55,line);text(212,55,"deg");
        if(view.point.fields&GpsAltitude) std::snprintf(line,sizeof(line),"%.1f",view.point.altitude_m); else std::snprintf(line,sizeof(line),"--");
        text(4,65,"ALT");valueText(28,108,65,line);text(108,65,"m");
        if(view.point.fields&GpsSatellites) std::snprintf(line,sizeof(line),"%u",view.point.satellites); else std::snprintf(line,sizeof(line),"--");
        text(124,65,"SAT");valueText(148,236,65,line);
        if(view.point.fields&GpsHdop) std::snprintf(line,sizeof(line),"%.2f",view.point.hdop); else std::snprintf(line,sizeof(line),"--");
        text(4,75,"HDOP");valueText(36,116,75,line);
        if(datasetInactive(place.state)) {
            const auto issue=datasetIssueText(place.state,japanese);
            const auto role=japanese?TextRole::Place:TextRole::Ascii8x16;
            painter.paintText(4,84,issue.first,role,ScreenInk::Muted);
            painter.paintText(4,100,issue.second,role,ScreenInk::Muted);
        } else {
            const auto role=place.mode == PlaceTextMode::Japanese16 ? TextRole::Place : TextRole::Ascii8x16;
            for (unsigned row=0;row<2;++row) {
                char visible[config::PlaceCachedLineBytes];
                fitPlaceDisplayLine(place.lines[row],visible,place.mode);
                painter.paintText(4,row?100:84,visible,role);
            }
            if(place.state==PlaceState::NotFound)painter.paintText(4,84,"NO REGION",role,ScreenInk::Muted);
        }
    }
    if (!view.loading && view.error == LogReadError::None && !view.summary.records)
        text(4, 47, "NO POINTS", ScreenInk::Muted);
    if (view.loading && view.deleting) text(4, 106, "DELETING...", ScreenInk::Warning);
    if (!view.loading && view.error != LogReadError::None && !confirming_)
        text(4, 109, logReadErrorName(view.error), ScreenInk::Error);
}

void LogStatisticsScreen::draw(ScreenPainter& painter) const {
    painter.paintText(4, SettingsLayout::HeaderTextY, "STATISTICS", TextRole::UI, ScreenInk::Muted);
    char name[29];
    logListDisplayName(log_.name, name);
    painter.paintText(4, 25, name);

    char line[64];
    const auto& value = log_.statistics;
    if (log_.loading) {
        painter.paintText(4, 45, "CALCULATING...", TextRole::UI, ScreenInk::Muted);
        const auto total = log_.statistics_total;
        painter.paintProgress(4, 63, 232, 10, value.processed, total);
        std::snprintf(line, sizeof(line), "%lu / %lu", static_cast<unsigned long>(value.processed),
                      static_cast<unsigned long>(total));
        painter.paintText(4, 84, line);
        std::snprintf(line, sizeof(line), "%.2fs", value.elapsed_ms / 1000.0);
        painter.valueText(140, 236, 84, line);
        return;
    }

    if (log_.statistics_ready) {
        const auto measure = [&](int y, const char* label, const char* format, double v, bool available = true) {
            painter.paintText(4, y, label);
            if (available) std::snprintf(line, sizeof(line), format, v);
            painter.valueText(68, 236, y, available ? line : "--");
        };
        measure(43, "DIST ~", "%.3f km", value.distance_m / 1000);
        measure(55, "MAX SPD", "%.2f km/h", value.max_speed_kmh, value.has_speed);
        measure(67, "MIN ALT", "%.2f m", value.min_altitude_m, value.has_altitude);
        measure(79, "MAX ALT", "%.2f m", value.max_altitude_m, value.has_altitude);
        painter.paintText(4, 91, "POINTS");
        std::snprintf(line, sizeof(line), "%lu", static_cast<unsigned long>(value.processed));
        painter.valueText(68, 236, 91, line);
        measure(103, "SCAN", "%.3f s", value.elapsed_ms / 1000.0);
    }
    if (log_.error == LogReadError::None) return;
    if (log_.error == LogReadError::Corrupt) {
        std::snprintf(line, sizeof(line), "POINT %lu", static_cast<unsigned long>(log_.failed_record + 1));
        painter.paintText(4, 84, line, TextRole::UI, ScreenInk::Error);
    }
    painter.paintText(4, 110, logReadErrorName(log_.error), TextRole::UI, ScreenInk::Error);
}

} // namespace geoputer
