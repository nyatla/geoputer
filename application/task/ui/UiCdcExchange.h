#pragma once

#include "UiCommands.h"
#include "../../utils/ShortLock.h"
#include <atomic>

namespace geoputer {

// App owns the CDC stream. UI grants access to the existing frame between draws.
class UiCdcExchange {
public:
    enum class Frame : uint8_t { Idle, Requested, Borrowed, Unavailable };
    struct Key {
        uint32_t id = 0;
        SerialUiInput::Kind kind = SerialUiInput::Kind::None;
        UiKey key = UiKey::Other;
    };

    bool ready() const { return ready_.load(); }
    void markReady() { ready_.store(true); }

    void requestFrame() {
        auto state = Frame::Idle;
        frame_.compare_exchange_strong(state, Frame::Requested);
    }
    Frame frame() const { return frame_.load(); }
    bool grantFrame(bool available) {
        auto state = Frame::Requested;
        const auto next = available ? Frame::Borrowed : Frame::Unavailable;
        if (frame_.compare_exchange_strong(state, next)) return available;
        return state == Frame::Borrowed;
    }
    void returnFrame() { frame_.store(Frame::Idle); }

    void postKey(const SerialUiInput& input) {
        ShortLock::Guard guard(key_lock_);
        if (++next_key_ == 0) ++next_key_;
        key_ = {next_key_, input.kind, input.key};
        key_state_ = KeyState::Waiting;
    }
    Key takeKey() {
        ShortLock::Guard guard(key_lock_);
        if (key_state_ != KeyState::Waiting) return {};
        key_state_ = KeyState::Handling;
        return key_;
    }
    void completeKey(uint32_t id) {
        ShortLock::Guard guard(key_lock_);
        if (key_state_ == KeyState::Handling && key_.id == id) key_state_ = KeyState::Done;
    }
    bool keyReady() {
        ShortLock::Guard guard(key_lock_);
        return key_state_ == KeyState::Done;
    }
    void cancelKey() {
        ShortLock::Guard guard(key_lock_);
        key_state_ = KeyState::Idle;
    }

private:
    enum class KeyState : uint8_t { Idle, Waiting, Handling, Done };
    std::atomic<Frame> frame_{Frame::Idle};
    std::atomic<bool> ready_{false};
    ShortLock key_lock_;
    Key key_{};
    uint32_t next_key_ = 0;
    KeyState key_state_ = KeyState::Idle;
};

} // namespace geoputer
