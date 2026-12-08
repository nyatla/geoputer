#pragma once
#include "../../ScreenGroup.h"
#include "../../map/MapFrameReceiver.h"
#include "../../map/MapTracking.h"
#include "ClockEditor.h"

namespace geoputer {
struct UiMapResources {
    map::MapFrameReceiver frame;
    map::CursorOffset cursor{};
    void clear() {frame.clear();cursor={};}
};
struct UiDatasetResources {
    DatasetId dialog_id{},list_start{};
    uint16_t page=0;
    uint8_t wordbook_index=0;
    uint8_t detail_first_row=0;
    bool list_loaded=false;
};
struct UiSettingsResources {
    SettingsPage page=SettingsPage::Root;
    UiDatasetResources dataset;
    uint32_t license_offset=0;
    bool editing=false,card_info=false;
    uint8_t usb_mode=0; // BootMode candidate: 0 GPS, 1 USB, 2 Wi-Fi, 3 BLE.
    uint8_t edit_value=0,edit_original=0;
    bool leave_after_save=false;
    ClockEditor clock_editor;
    ManualClockInput clock_initial_time{};
    int8_t clock_initial_offset=9;
    bool clock_prompt=false;
    bool clock_gate=false;
    bool clock_gps_fallback=false;
};
// UI alone owns these resources. Two image arrays remain at fixed addresses.
// Screen entry hides old images and resets local state; pending loans survive.
struct UiScreenResources {
    UiMapResources map;
    UiSettingsResources settings;
    void enter(ScreenGroup group) {
        map.clear();settings={};group_=group;
    }
    ScreenGroup group() const {return group_;}
private:
    ScreenGroup group_=ScreenGroup::Common;
};
} // namespace geoputer
