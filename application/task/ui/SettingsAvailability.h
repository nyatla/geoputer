#pragma once

#include "AlarmText.h"

namespace geoputer {

inline bool settingsSavePending(const UiData& data) {
    return data.storage.busy && data.storage.operation==StorageOperation::SaveSettings;
}

inline bool operationSettingEnabled(const UiData& data, unsigned row) {
    if (row == OperationRowCount-1)
        return data.settings.clock_mode == SystemClockMode::Manual &&
               loggerStopped(data.recording, data.storage.log) && !settingsSavePending(data);
    return row < OperationRowCount && !data.storage.busy;
}

inline bool alarmSettingEnabled(const UiData& data, unsigned row) {
    return row < AlarmRows && !data.storage.busy && !data.storage.nvs_error;
}

inline bool systemSettingEnabled(const UiData& data, unsigned row) {
    switch (row) {
        case SystemBootModeRow: case SystemBlePhyRow: return !data.restarting && !data.storage.busy;
        case SystemGpsSourceRow: return false; // External GPS is not implemented.
        case SystemRestartRow: return systemRestartAllowed(data);
        case SettingsSystemResetRow: return !data.storage.busy;
        default: return false;
    }
}

} // namespace geoputer
