#pragma once

#include "ScreenNavigation.h"
#include "UiShortcutGuide.h"
#include <array>
#include <optional>

namespace geoputer {

struct ScreenKey {
    uint32_t argument = 0;
    UiKey key = UiKey::Other;
    ActionKind action = ActionKind::None;
    BrowseAction browse = BrowseAction::Point;
    ShortcutTone tone = ShortcutTone::Disabled;

    bool executable() const { return action != ActionKind::None && tone == ShortcutTone::Normal; }
};

// Numeric destinations precede the local operations; the host owns global keys.
class ScreenKeys {
public:
    void add(ScreenKey key) {
        assert(size_ < entries_.size());
        entries_[size_++] = key;
    }
    void endNumbers() { numbers_ = size_; }
    ScreenKey find(UiKey key) const {
        for (unsigned i = 0; i < size_; ++i) if (entries_[i].key == key) return entries_[i];
        return {};
    }
    ScreenKey nextNumber() const {
        unsigned start = 0;
        for (unsigned i = 0; i < numbers_; ++i) {
            if (entries_[i].action == ActionKind::None) { start = (i + 1) % numbers_; break; }
        }
        for (unsigned i = 0; i < numbers_; ++i) {
            const auto& key = entries_[(start + i) % numbers_];
            if (key.executable()) return key;
        }
        return {};
    }
    void appendTo(UiShortcutGuide& row, bool accepting) const {
        row.group();
        for (unsigned i = 0; i < size_; ++i) {
            if (i == numbers_) row.group();
            const auto& key = entries_[i];
            if (key.key == UiKey::Escape) continue; // The host draws the global ESC hint.
            row.key(key.key, accepting && key.tone != ShortcutTone::Disabled, key.tone == ShortcutTone::Accent);
        }
    }
private:
    std::array<ScreenKey, 13> entries_{};
    uint8_t size_ = 0;
    uint8_t numbers_ = 0;
};
static_assert(sizeof(ScreenKeys) <= 112, "Screen key definitions must remain a small stack value");

inline ScreenKey logScreenKey(const ScreenKeys& commands, UiKey key) {
    const auto match = key == UiKey::Tab ? commands.nextNumber() : commands.find(key);
    return match.executable() ? match : ScreenKey{};
}

inline ScreenKeys logScreenKeys(const LogBrowserView& log, bool map_available,
                                std::optional<BrowseAction> current = std::nullopt) {
    ScreenKeys keys;
    for (const auto& item : LogViewShortcuts) {
        const bool selected = item.action == current;
        const auto tone = !logViewAvailable(log, map_available, item.action) ? ShortcutTone::Disabled :
                          selected ? ShortcutTone::Accent : ShortcutTone::Normal;
        keys.add({0, item.key, selected ? ActionKind::None : ActionKind::Browse, item.action, tone});
    }
    keys.endNumbers();
    return keys;
}

} // namespace geoputer
