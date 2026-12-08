#include "StartupScreen.h"
#include "GpsUiScreens.h"
#include "ScreenPainter.h"
#include "LivePlaceLayout.h"
#include "GpsPresentation.h"
#include "PlacePresentation.h"
#include "SettingsLayout.h"
#include <cstdio>
#include <cstring>

namespace geoputer {

void BootScreen::draw(ScreenPainter& painter, const GpsUiModel& model, const Settings& settings, const StartupDisplay& startup) {
    const auto& data = model.data();
    const auto& checks = data.boot.checks;
    const auto& uart = checks[static_cast<unsigned>(BootItem::GPS)];
    const auto& dataset = checks[static_cast<unsigned>(BootItem::Dataset)];
    const auto* file = data.startupFile();
    const std::string_view glc = file ? file->map : "";
    const auto id = data.storage.selected_dataset.view();
    const std::string_view language = file ? file->language : settings.wordbook_language;
    const bool clock_checking = uart.state == BootCheckState::Pending || uart.state == BootCheckState::Checking;
    const bool clock_known = !clock_checking && !data.boot.clock_waiting && startup.source != ClockSource::Unknown;
    const unsigned rows = 8 + clock_known + (!id.empty() ? 1u : 0u) +
                          (!language.empty() ? 1u : 0u) + StartupScreen::fileRows(glc);
    StartupScreen screen(painter, "GPS LOGGER", startup, rows);
    screen.check("DISPLAY", checks[static_cast<unsigned>(BootItem::Display)]);
    screen.check("KEYBOARD", startup.keyboard_ready ? BootCheck{BootCheckState::Passed, "READY"} :
                                                       BootCheck{BootCheckState::Failed, "ERROR"});
    screen.check("NVS", checks[static_cast<unsigned>(BootItem::Settings)]);
    screen.check("TASKS/Q", checks[static_cast<unsigned>(BootItem::Tasks)]);
    StartupGps gps = StartupGps::Starting;
    if (uart.state == BootCheckState::Failed) gps = StartupGps::Error;
    else if (uart.state == BootCheckState::Passed) {
        switch (data.gps.reception) {
            case GpsReception::Waiting: gps = StartupGps::UartReady; break;
            case GpsReception::NoData: gps = StartupGps::NoData; break;
            case GpsReception::NoFix:
            case GpsReception::Fix: gps = StartupGps::Receiving; break;
            case GpsReception::Unavailable: gps = StartupGps::Error; break;
        }
    }
    screen.check("GPS", startupGpsCheck(gps));
    if (clock_checking) screen.check("CLOCK", {BootCheckState::Pending, "WAIT"});
    else screen.clock(startup, data.boot.clock_waiting);
    screen.check("SD", checks[static_cast<unsigned>(BootItem::SD)]);
    screen.check("DATASET", dataset);
    if (!id.empty()) screen.value("MAPSET", id);
    if (!language.empty()) screen.value("WORDBOOK", language);
    screen.file(glc);
}

void LivePlaceScreen::draw(ScreenPainter& painter, const GpsUiModel& model, const Settings& settings) {
    const auto& data = model.data();
    const auto language = settings.language;
    const bool japanese = language == UiLanguage::Japanese;
    char line[64];
    const auto& gps = data.gps;
    const char* error = mainError(data);
    char dataset_notice[40]{};
    if(model.datasetFailureVisible() && !data.storage.dataset_failure.save_failed) {
        formatDatasetRelease(data.storage.dataset_failure,dataset_notice,sizeof(dataset_notice));error=dataset_notice;
    }
    const auto issue = placeIssue(data);
    if (datasetInactive(issue)) {
        const auto message = datasetIssueText(issue, japanese);
        for (unsigned i = 0; i < 2; ++i)
            painter.drawText(LivePlaceLayout::AddressX, LivePlaceLayout::AddressY + i * LivePlaceLayout::AddressStep,
                       i ? message.second : message.first,
                       japanese ? TextRole::Place : TextRole::Ascii8x16, TFT_WHITE);
    } else if (hasPlace(data) || data.place_state == PlaceState::Ready) {
        const auto mode = data.dataset.place_text_mode;
        if (liveAsciiWrapNeeded(data.place, mode)) {
            for (unsigned i = 0; i < 2; ++i) {
                char rows[2][config::PlaceLinePixels / 8 + EllipsisBytes];
                wrapAsciiPlaceLine(data.place[i], rows);
                for (unsigned visual = 0; visual < 2; ++visual)
                    painter.drawText(LivePlaceLayout::AddressX,
                               LivePlaceLayout::AddressY + i * LivePlaceLayout::AddressStep + visual * 10,
                               rows[visual], TextRole::UI, TFT_WHITE);
            }
        } else {
            for (unsigned i = 0; i < 2; ++i) {
                char visible[config::PlaceCachedLineBytes];
                fitPlaceDisplayLine(data.place[i], visible, mode);
                painter.drawText(LivePlaceLayout::AddressX, LivePlaceLayout::AddressY + i * LivePlaceLayout::AddressStep,
                           visible, placeRole(mode), TFT_WHITE);
            }
        }
    } else if (data.place_state == PlaceState::NoFix) painter.largeText(4, 30, "WAIT GPS FIX", TFT_WHITE);
    else painter.text(4, 30, placeStateName(data.place_state), TFT_LIGHTGREY);
    painter.canvas().drawFastHLine(0, LivePlaceLayout::AddressBottom, 240, TFT_WHITE);
    painter.canvas().fillRect(LivePlaceLayout::DividerX, LivePlaceLayout::AddressBottom, 1,
                    LivePlaceLayout::InfoBottom - LivePlaceLayout::AddressBottom + 1, TFT_WHITE);
    painter.canvas().drawFastHLine(0, LivePlaceLayout::SpeedBottom, LivePlaceLayout::DividerX, TFT_WHITE);
    painter.canvas().drawFastHLine(0, LivePlaceLayout::InfoBottom, 240, TFT_WHITE);
    const auto detail = formatGpsText(gps, datasetInactive(issue) ? GpsFix{} : data.place_fix);
    painter.text(4, 62, "SPD");
    int x = LivePlaceLayout::SpeedRight - speedTextWidth(detail.speed);
    for (const char* digit = detail.speed; *digit; ++digit) {
        const char glyph[] = {*digit, '\0'};
        // The period keeps its native glyph in an eight-dot advance.
        painter.largeText(*digit == '.' ? x + 2 : x, LivePlaceLayout::SpeedY, glyph);
        x += *digit == '.' ? 8 : 16;
    }
    painter.text(LivePlaceLayout::SpeedUnitX, LivePlaceLayout::SpeedUnitY, "km/h");
    painter.text(4, 85, "HDG");
    painter.largeText(84-static_cast<int>(std::strlen(detail.heading))*16,89,detail.heading);
    painter.largeText(84,89,"°");
    char altitude[16];
    static const char* const labels[] = {"LAT", "LON", "ALT", "SAT"};
    const char* const values[] = {detail.latitude, detail.longitude, liveAltitude(detail,altitude), detail.satellites};
    for (unsigned row = 0; row < 4; ++row) {
        const int y = LivePlaceLayout::DetailY + row * LivePlaceLayout::DetailStep;
        painter.text(LivePlaceLayout::DetailLabelX, y, labels[row]);
        painter.valueText(LivePlaceLayout::DetailValueX,236,y,values[row]);
    }
    if (error) {
        painter.canvas().fillRect(0, LivePlaceLayout::ErrorY, 240, LivePlaceLayout::ErrorHeight, TFT_RED);
        if (data.storage.log.error != LogError::None) {
            std::snprintf(line, sizeof(line), "%s PTS%lu", error, static_cast<unsigned long>(data.storage.log.accepted));
            painter.text(4, LivePlaceLayout::LogY, std::strlen(line) <= 29 ? line : error);
        } else painter.text(4, LivePlaceLayout::LogY, error);
    } else {
        const auto seconds = data.recording.elapsed_ms / 1000;
        std::snprintf(line, sizeof(line), "%02lu:%02lu:%02lu", static_cast<unsigned long>(seconds / 3600),
                      static_cast<unsigned long>(seconds / 60 % 60), static_cast<unsigned long>(seconds % 60));
        painter.text(4,LivePlaceLayout::LogY,"LOG");painter.valueText(28,116,LivePlaceLayout::LogY,line);
        painter.text(124,LivePlaceLayout::LogY,"PTS");
        std::snprintf(line,sizeof(line),"%lu",static_cast<unsigned long>(data.storage.log.accepted));
        painter.valueText(156,236,LivePlaceLayout::LogY,line);
    }
}

void GpsLoggerScreen::draw(ScreenPainter& painter, const GpsUiModel& model) {
    const auto& data = model.data();
    const auto& gps = data.gps;
    const auto& log = data.storage.log;
    char line[80];
    const auto detail = formatGpsText(gps, {}, true);
    // Two 116-pixel columns. Coordinates share a row; labels never depend on values.
    painter.text(4,23,"LAT"); painter.valueText(28,116,23,detail.latitude);
    painter.text(124,23,"LON"); painter.valueText(148,236,23,detail.longitude);
    painter.text(4,33,"GPS"); painter.text(36,33,gpsReceptionName(gps.reception));
    painter.text(124,33,"RX");
    if (gps.received) std::snprintf(line,sizeof(line),"%lu",static_cast<unsigned long>((data.recording.now_ms-gps.received_at_ms)/1000));
    else std::snprintf(line,sizeof(line),"--");
    painter.valueText(148,228,33,line);painter.text(228,33,"s");
    painter.text(4,43,"ALT");painter.valueText(28,108,43,detail.altitude);painter.text(108,43,"m");
    painter.text(124,43,"HDOP");painter.valueText(156,236,43,detail.hdop);
    painter.text(4,53,"SPD");painter.valueText(28,84,53,detail.speed);painter.text(84,53,"km/h");
    painter.text(124,53,"HDG");painter.valueText(148,212,53,detail.heading);painter.text(212,53,"deg");
    painter.text(4,63,"SAT");painter.valueText(28,116,63,detail.satellites);
    painter.text(124,63,gps.reception==GpsReception::Unavailable?"GPS ERROR":"GPS ACTIVE",TFT_LIGHTGREY);
    const auto seconds = data.recording.elapsed_ms/1000;
    std::snprintf(line,sizeof(line),"%02lu:%02lu:%02lu",static_cast<unsigned long>(seconds/3600),
        static_cast<unsigned long>(seconds/60%60),static_cast<unsigned long>(seconds%60));
    painter.text(4,73,"LOG");painter.valueText(28,108,73,line);
    painter.text(124,73,"BUF");std::snprintf(line,sizeof(line),"%u",log.buffered);painter.valueText(148,212,73,line);painter.text(212,73,"/64");
    painter.text(4,83,"SAVED");std::snprintf(line,sizeof(line),"%lu",static_cast<unsigned long>(log.saved));painter.valueText(44,116,83,line);
    painter.text(124,83,"LOST");std::snprintf(line,sizeof(line),"%lu",static_cast<unsigned long>(data.recording.dropped));painter.valueText(156,236,83,line);
    if(log.error != LogError::None) painter.text(4,93,logErrorName(log.error),TFT_RED);
    else if(data.message[0]) painter.text(4,93,data.message,TFT_YELLOW);
    else {
        std::snprintf(line,sizeof(line),"%.29s",log.name[0]?log.name:"FILE --");painter.text(4,93,line,TFT_LIGHTGREY);
        if(std::strlen(log.name)>29)painter.text(4,103,log.name+29,TFT_LIGHTGREY);
    }
}

void MenuScreen::draw(ScreenPainter& painter, uint8_t selected, UiLanguage language) {
    painter.text(4, SettingsLayout::HeaderTextY, "MENU", TFT_LIGHTGREY);
    const bool japanese = language == UiLanguage::Japanese;
    const auto role = japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    for (unsigned row = 0; row < MenuCount; ++row) {
        const auto color = selected == row ? TFT_CYAN : TFT_WHITE;
        painter.drawText(4, 25 + row * 18, selected == row ? ">" : " ", role, color);
        painter.drawText(20, 25 + row * 18, menuLabel(row, japanese), role, color);
        painter.childMarker(25+row*18,color);
    }
}

}  // namespace geoputer
