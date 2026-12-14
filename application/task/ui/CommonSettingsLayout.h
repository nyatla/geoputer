#pragma once

#include "ScreenPainter.h"
#include "SettingsLayout.h"
#include "SettingsText.h"
#include "LicenseText.h"
#include "GpsHeaderLayout.h"
#include "LivePlaceLayout.h"
#include "../../BuildInfo.h"
#include <cstdio>

namespace geoputer {

inline void drawSettingsAbout(ScreenPainter& painter) {
    char line[64];
    painter.drawText(4,27,ProductName,TextRole::Ascii8x16,TFT_WHITE);
    std::snprintf(line,sizeof(line),"VERSION %s",ApplicationVersion);
    painter.drawText(4,47,line,TextRole::Ascii8x16,TFT_CYAN);
    std::snprintf(line,sizeof(line),"BUILD %s",BuildDate); painter.text(4,69,line);
    std::snprintf(line,sizeof(line),"      %s",BuildTime); painter.text(4,79,line);
    std::snprintf(line,sizeof(line),"GIT %s%s",BuildGitRevision,buildGitSuffix());
    painter.drawText(4,97,line,TextRole::Ascii8x16,TFT_LIGHTGREY);
}

inline void drawSettingsLicenses(ScreenPainter& painter, uint32_t offset) {
    char line[32];
    std::snprintf(line,sizeof(line),"%lu/%lu",static_cast<unsigned long>(offset+1),
                  static_cast<unsigned long>(licenseLineCount()));
    painter.valueText(80,gps_header::TitleRight,SettingsLayout::HeaderTextY,line,TFT_LIGHTGREY);
    for (unsigned row=0; row<SettingsLayout::LicenseRows; ++row)
        painter.text(4,SettingsLayout::FirstRowY+row*SettingsLayout::LicenseRowStep,licenseLine(offset+row));
}

template<class Enabled, class Label>
void drawSettingsRootRows(ScreenPainter& painter, unsigned selection,
                          unsigned count, Enabled enabled, Label label) {
    constexpr auto role = TextRole::Ascii8x16;
    const unsigned first = SettingsLayout::firstVisible(selection,count);
    for (unsigned row=first; row<first+SettingsLayout::VisibleRows && row<count; ++row) {
        const bool selected = row == selection;
        const int y = SettingsLayout::FirstRowY+(row-first)*SettingsLayout::RowStep;
        const auto ink = !enabled(row) ? TFT_DARKGREY : selected ? TFT_CYAN : TFT_WHITE;
        if (selected) painter.drawText(4,y,">",role,ink);
        painter.drawText(SettingsLayout::LabelX,y,label(row),role,ink);
        painter.childMarker(y,ink);
    }
    char text[32];
    std::snprintf(text,sizeof(text),"%u/%u",selection+1,count);
    painter.text(4,LivePlaceLayout::LogY,text,TFT_WHITE);
}

template<class Enabled, class Choice>
void drawCommonSettingsRows(ScreenPainter& painter, SettingsPage page, UiLanguage language,
                            unsigned selection, bool edited, Enabled enabled, Choice choice) {
    constexpr auto role = TextRole::Ascii8x16;
    if (page == SettingsPage::Root) {
        drawSettingsRootRows(painter,selection,SettingsRootCount,enabled,
                             [&](unsigned row){ return settingsRootLabel(language,row); });
        return;
    }
    const bool system = page == SettingsPage::System;
    const unsigned count = system ? static_cast<unsigned>(SettingsSystemCount) : OperationRowCount;
    const unsigned first = SettingsLayout::firstVisible(selection,count);
    char text[32];
    for (unsigned row=first; row<first+SettingsLayout::VisibleRows && row<count; ++row) {
        const bool yes = enabled(row);
        const bool selected = row == selection;
        const int y = SettingsLayout::FirstRowY+(row-first)*SettingsLayout::RowStep;
        const auto ink = !yes ? TFT_DARKGREY : !selected ? TFT_WHITE : edited ? TFT_YELLOW : TFT_CYAN;
        if (selected) painter.drawText(4,y,">",role,yes ? TFT_CYAN : TFT_DARKGREY);
        const char* label = system ? settingsSystemLabel(language,row) : settingsOperationLabel(language,row);
        painter.drawText(SettingsLayout::LabelX,y,label,role,ink);
        if ((system && row==SettingsSystemResetRow) || (!system && row==OperationRowCount-1))
            painter.childMarker(y,ink);
        const char* value = nullptr;
        if (system) {
            if (row == SystemBootModeRow) value = settingsModeValue(language,choice(row));
            else if (row == SystemGpsSourceRow) value = "MESH";
            else if (row == SystemBlePhyRow) value = choice(row) == static_cast<uint8_t>(BlePhy::TwoM) ? "2M" : "1M";
        } else {
            const auto id = operationSettingIndex(row);
            if (id != static_cast<unsigned>(SettingId::Count)) {
                settingsValueText(language,id,choice(row),text,sizeof(text));
                value = text;
            }
        }
        if (value) painter.drawText(SettingsLayout::ValueRight-PixelFont::width(value,role),y,value,role,
                                    !yes ? TFT_DARKGREY : selected && edited ? TFT_YELLOW : TFT_CYAN);
    }
    if (!system) {
        std::snprintf(text,sizeof(text),"%u/%u",selection+1,count);
        painter.text(4,LivePlaceLayout::LogY,text,TFT_WHITE);
    }
}

} // namespace geoputer
