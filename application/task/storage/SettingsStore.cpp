#include "SettingsStore.h"
#include "../../utils/CivilTime.h"

namespace geoputer {

bool SettingsStore::begin() {
    if (!ready_) ready_ = preferences_.begin("geoputer", false);
    return ready_;
}

SettingsState SettingsStore::load(Settings& value, DatasetId& id) {
    value = defaultSettings();
    id = {};
    if (!ready_) return SettingsState::Unavailable;
    if (!preferences_.isKey("config")) return SettingsState::Defaults;
    uint8_t record[SettingsRecordSize]{};
    const auto size = preferences_.getBytesLength("config");
    if ((size != sizeof(record) && size != PreviousSettingsRecordSize && size != LegacySettingsRecordSize) ||
        preferences_.getBytes("config", record, size) != size ||
        !decodeSettings(record, size, value, id)) return SettingsState::Invalid;
    return SettingsState::Loaded;
}

bool SettingsStore::save(const Settings& value, const DatasetId& id) {
    if (!ready_ || !validSettings(value) || !id.valid(true) || bool(value.dataset)!=bool(id)) return false;
    uint8_t record[SettingsRecordSize]{};
    encodeSettings(value, id, record);
    return preferences_.putBytes("config", record, sizeof(record)) == sizeof(record);
}

bool SettingsStore::loadClockHint(ManualClockInput& value) {
    value = {};
    if (!ready_ || preferences_.getBytesLength("manual_clock") != 8) return false;
    uint8_t record[8]{};
    if (preferences_.getBytes("manual_clock", record, sizeof(record)) != sizeof(record) ||
        record[0] != 'M' || record[1] != 1) return false;
    const ManualClockInput candidate{
        static_cast<uint16_t>(record[2] | (uint16_t(record[3]) << 8)),
        record[4], record[5], record[6], record[7]};
    uint64_t unused = 0;
    if (!localMinuteUtc({candidate.year,candidate.month,candidate.day,candidate.hour,candidate.minute,0},0,unused)) return false;
    value = candidate;
    return true;
}

bool SettingsStore::saveClockHint(const ManualClockInput& value) {
    uint64_t unused = 0;
    if (!ready_ || !localMinuteUtc({value.year,value.month,value.day,value.hour,value.minute,0},0,unused)) return false;
    const uint8_t record[8] = {'M',1,static_cast<uint8_t>(value.year),
        static_cast<uint8_t>(value.year >> 8),value.month,value.day,value.hour,value.minute};
    return preferences_.putBytes("manual_clock",record,sizeof(record)) == sizeof(record);
}

}  // namespace geoputer
