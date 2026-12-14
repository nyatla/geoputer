#include "GpsApplication.h"

namespace geoputer {

bool GpsApplication::saveStartupSetting(const UiAction& action) {
    if (restart_pending_ || storage_operation_id_ || data_.storage.busy) {
        notifyError("STORAGE BUSY");
        return false;
    }
    if (action.kind == ActionKind::SaveBootMode) {
        const auto mode = static_cast<BootMode>(action.system_value);
        if (mode == data_.boot_mode) return true;
        if (!saveBootMode(mode)) {
            notifyError("SETTINGS SAVE REJECTED");
            return false;
        }
        data_.boot_mode = mode;
        if (mode != BootMode::GpsLogger) notifyResult("Takes effect after restart",ResultTone::Information);
    } else {
        const auto phy = static_cast<BlePhy>(action.system_value);
        if (phy == data_.ble_phy) return true;
        if (!saveBlePhy(phy)) {
            notifyError("SETTINGS SAVE REJECTED");
            return false;
        }
        data_.ble_phy = phy;
        notifyResult("Takes effect after restart",ResultTone::Information);
    }
    ++data_.revision;
    ui_data_dirty_ = true;
    return true;
}

} // namespace geoputer
