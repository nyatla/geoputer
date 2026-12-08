#pragma once

#include "UiPrimitives.h"
#include "SettingsLayout.h"
#include "LicenseText.h"

namespace geoputer {

inline uint8_t nextSettingChoice(uint8_t choice, unsigned count, UiKey key) {
    return (choice + (key == UiKey::Right ? 1 : count - 1)) % count;
}

inline uint32_t settingsLicenseTarget(uint32_t offset, UiKey key) {
    if (key == UiKey::Up && offset) return offset - 1;
    if (key == UiKey::Down && offset + SettingsLayout::LicenseRows < licenseLineCount()) return offset + 1;
    if (key == UiKey::Right) {
        for (size_t i = 0; i < licenseSectionCount(); ++i)
            if (licenseSectionStart(i) > offset) return licenseSectionStart(i);
    } else if (key == UiKey::Left && licenseSectionCount()) {
        size_t current = 0;
        while (current + 1 < licenseSectionCount() && licenseSectionStart(current+1) <= offset) ++current;
        return offset < licenseSectionStart(0) ? 0 : licenseSectionStart(current ? current-1 : 0);
    }
    return offset;
}

} // namespace geoputer
