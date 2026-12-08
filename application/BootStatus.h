#pragma once

#include <cstdint>
#include <cstdio>
#include "task/storage/StorageTypes.h"

namespace geoputer {

enum class BootItem : uint8_t { Display, Tasks, Settings, SD, GPS, Dataset, Count };
enum class BootCheckState : uint8_t { Pending, Checking, Passed, Warning, Failed };
enum class BootSetupPrompt : uint8_t { None, Format, Directories };

struct StartupFile {
    char map[config::DatasetFilenameBytes]{};
    char language[config::DatasetLanguageBytes]{};
};

struct BootCheck {
    BootCheckState state;
    const char* detail;
};

// App owns this progress; UI receives a fixed-size value copy.
struct BootStatus {
    static constexpr unsigned Count = static_cast<unsigned>(BootItem::Count);
    static constexpr uint32_t NormalHoldMs = 2000;
    static constexpr uint32_t IssueHoldMs = 5000;
    BootCheck checks[Count]{};
    bool complete = false;
    bool maintenance = false; // Selected before GIS startup, or from a stopped error screen.
    BootSetupPrompt setup_prompt = BootSetupPrompt::None;
    bool clock_waiting = false;
    bool file_ready = false;

    void set(BootItem item, BootCheckState state, const char* detail) {
        checks[static_cast<unsigned>(item)] = {state, detail};
    }
    bool hasIssues() const {
        for (const auto& check : checks)
            if (check.state == BootCheckState::Warning || check.state == BootCheckState::Failed) return true;
        return false;
    }
    bool finish() {
        for (const auto& check : checks)
            if (check.state == BootCheckState::Pending || check.state == BootCheckState::Checking) return false;
        complete = true;
        return true;
    }
    uint32_t holdMs() const { return hasIssues() ? IssueHoldMs : NormalHoldMs; }

    static BootCheck settingsCheck(SettingsState state) {
        if (state == SettingsState::Loaded || state == SettingsState::Saved)
            return {BootCheckState::Passed, "LOADED"};
        if (state == SettingsState::Defaults) return {BootCheckState::Passed, "DEFAULT"};
        return {BootCheckState::Failed, state == SettingsState::Invalid ? "INVALID" : "NVS ERROR"};
    }
    void settings(SettingsState state) { checks[static_cast<unsigned>(BootItem::Settings)] = settingsCheck(state); }
    static BootCheck cardCheck(CardState state) {
        switch (state) {
            case CardState::Mounted: return {BootCheckState::Passed, "FAT32"};
            case CardState::NoCard: return {BootCheckState::Warning, "NO CARD"};
            case CardState::Unsupported: return {BootCheckState::Warning, "NOT FAT32"};
            case CardState::NeedsSetup: return {BootCheckState::Warning, "NO SETUP"};
            default: return {BootCheckState::Failed, "SD ERROR"};
        }
    }
    void card(CardState state) { checks[static_cast<unsigned>(BootItem::SD)] = cardCheck(state); }
    void dataset(PlaceState state) {
        switch (state) {
            case PlaceState::Unselected: set(BootItem::Dataset, BootCheckState::Passed, "NONE"); break;
            case PlaceState::Ready: set(BootItem::Dataset, BootCheckState::Passed, "OPEN OK"); break;
            case PlaceState::NoCard: set(BootItem::Dataset, BootCheckState::Warning, "NO SD"); break;
            case PlaceState::DatasetMissing: set(BootItem::Dataset, BootCheckState::Warning, "MISSING"); break;
            case PlaceState::MetadataError: set(BootItem::Dataset, BootCheckState::Failed, "CONFIG"); break;
            case PlaceState::VersionError: set(BootItem::Dataset, BootCheckState::Failed, "VERSION"); break;
            case PlaceState::EncodingError: set(BootItem::Dataset, BootCheckState::Failed, "ENCODING"); break;
            case PlaceState::TooManyChunks: set(BootItem::Dataset, BootCheckState::Warning, "TOO LARGE"); break;
            case PlaceState::OutOfMemory: set(BootItem::Dataset, BootCheckState::Warning, "NO MEMORY"); break;
            default: set(BootItem::Dataset, BootCheckState::Failed, "DATA ERR"); break;
        }
    }
};

inline const char* bootItemName(unsigned item) {
    static const char* const names[] = {"DISPLAY", "TASKS/QUEUES", "NVS SETTINGS", "SD CARD", "GPS UART", "GALUCHAT DATA"};
    return item < BootStatus::Count ? names[item] : "";
}

}  // namespace geoputer
