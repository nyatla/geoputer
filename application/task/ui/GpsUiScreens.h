#pragma once

#include "GpsUiModel.h"
#include "LogPointScreen.h"
#include "LogStatisticsScreen.h"

namespace geoputer {

struct StartupDisplay;

class BootScreen {
public:
    static void draw(ScreenPainter&, const GpsUiModel&, const Settings&, const StartupDisplay&);
    static void keyPressed(GpsUiModel&, UiKey key, bool physical_escape);
    static void appendShortcuts(const GpsUiModel&, UiShortcutGuide&, bool accepting);
};

class LivePlaceScreen {
public:
    static void draw(ScreenPainter&, const GpsUiModel&, const Settings&);
};

class GpsLoggerScreen {
public:
    static void draw(ScreenPainter&, const GpsUiModel&);
    static void keyPressed(GpsUiModel&, UiKey);
};

class MapScreen {
public:
    static void draw(ScreenPainter&, const GpsUiModel&);
    static void keyPressed(GpsUiModel&, UiKey);
    static void guide(const GpsUiModel&, UiKeyGuide&);
};

class MenuScreen {
public:
    static void draw(ScreenPainter&, uint8_t selected, UiLanguage language);
    static bool keyPressed(GpsUiModel&, UiKey);
    static void guide(const GpsUiModel&, UiKeyGuide&);
};

class LogListScreen {
public:
    static void draw(ScreenPainter&, const GpsUiModel&, uint8_t selected);
    static void keyPressed(GpsUiModel&, UiKey);
    static void guide(const GpsUiModel&, UiKeyGuide&);
    static void appendShortcuts(const GpsUiModel&, UiShortcutGuide&, const UiKeyGuide&);
};

class LogPropertiesScreen {
public:
    static void draw(ScreenPainter&, const LogBrowserView&, const Settings&);
    static ScreenKeys keys(const GpsUiModel&);
};

class LogExportScreen {
public:
    static void draw(ScreenPainter&, const LogBrowserView&, uint8_t selected, UiLanguage);
    static void keyPressed(GpsUiModel&, UiKey);
    static void guide(const GpsUiModel&, UiKeyGuide&);
    static void appendShortcuts(const GpsUiModel&, UiShortcutGuide&, bool accepting);
};

class SettingsScreen {
public:
    static void draw(ScreenPainter&, const GpsUiModel&, const UiSnapshot&, const Settings&);
    static void keyPressed(GpsUiModel&, UiKey);
    static void guide(const GpsUiModel&, UiKeyGuide&);
    static void appendEnter(const GpsUiModel&, UiShortcutGuide&, bool accepting);

private:
    static void alarmKeyPressed(GpsUiModel&, UiKey);
    static unsigned selectionCount(const GpsUiModel&);
    static uint32_t licenseTarget(const GpsUiModel&, UiKey);
    static unsigned editableSettingChoices(const GpsUiModel&);
    static bool commitSettingEdit(GpsUiModel&);
};

class DatasetSettingsScreen {
public:
    static void draw(ScreenPainter&, const GpsUiModel&, const UiSnapshot&, const Settings&);
    static void keyPressed(GpsUiModel&, UiKey);
};

class GpsClockScreen {
public:
    static void draw(ScreenPainter&, const GpsUiModel&, const UiSnapshot&, const Settings&);
    static void keyPressed(GpsUiModel&, UiKey);
};

} // namespace geoputer
