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

template<class Enabled, class Choice>
void drawCommonSettingsRows(ScreenPainter& painter, SettingsPage page, UiLanguage language,
                            unsigned selection, uint8_t mode, bool edited, Enabled enabled, Choice choice) {
    const auto role = language == UiLanguage::Japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    const bool root = page == SettingsPage::Root;
    const bool system = page == SettingsPage::System;
    const unsigned count = root ? SettingsRootCount : system ? SettingsSystemCount : OperationRowCount;
    const unsigned first = SettingsLayout::firstVisible(selection,count);
    char text[32];
    for (unsigned row=first; row<first+SettingsLayout::VisibleRows && row<count; ++row) {
        const bool yes = enabled(row);
        const bool selected = row == selection;
        const int y = SettingsLayout::FirstRowY+(row-first)*SettingsLayout::RowStep;
        const auto ink = !yes ? TFT_DARKGREY : !selected ? TFT_WHITE : edited ? TFT_YELLOW : TFT_CYAN;
        if (selected) painter.drawText(4,y,">",role,yes ? TFT_CYAN : TFT_DARKGREY);
        const char* label = root ? settingsRootLabel(language,row) :
            system ? settingsSystemLabel(language,row) : settingsOperationLabel(language,row);
        painter.drawText(SettingsLayout::LabelX,y,label,role,ink);
        if (root || (system && row==SettingsSystemResetRow) || (!system && row==OperationRowCount-1))
            painter.childMarker(y,ink);
        if (root) continue;
        const char* value = nullptr;
        auto value_role = role;
        if (system) {
            if (row < 2) value = row == 0 ? settingsModeValue(language,mode) : "MESH";
        } else {
            const auto id = operationSettingIndex(row);
            if (id != static_cast<unsigned>(SettingId::Count)) {
                settingsValueText(language,id,choice(row),text,sizeof(text));
                value = text;
                if (id == static_cast<unsigned>(SettingId::Language) || id == static_cast<unsigned>(SettingId::UtcOffset) ||
                    id == static_cast<unsigned>(SettingId::ClockMode)) value_role = TextRole::Ascii8x16;
            }
        }
        if (value) painter.drawText(SettingsLayout::ValueRight-PixelFont::width(value,value_role),y,value,value_role,
                                    !yes ? TFT_DARKGREY : selected && edited ? TFT_YELLOW : TFT_CYAN);
    }
    if (!system) {
        std::snprintf(text,sizeof(text),"%u/%u",selection+1,count);
        painter.text(4,LivePlaceLayout::LogY,text,TFT_WHITE);
    }
}

} // namespace geoputer
