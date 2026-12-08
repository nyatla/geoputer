#pragma once

#include "UiPrimitives.h"

namespace geoputer {

struct SerialUiInput {
    enum class Kind : uint8_t { None, Key, Screenshot };
    Kind kind = Kind::None;
    UiKey key = UiKey::Other;
};

// The USB event task signals input only. The active UI task owns the parser and
// sends the existing display frame while rendering is suspended.
class SerialUiTest {
public:
    static void listen();
    SerialUiInput poll(uint32_t now, bool key_enabled);
    void finish(uint32_t now, const uint8_t* frame, bool key_ready = true);

    bool waitingForKey() const { return reply_ == Reply::KeyOk; }
    bool holdingFrame() const { return reply_ >= Reply::FrameHeader; }

private:
    enum class Reply : uint8_t { None, KeyOk, KeyUnavailable, InvalidCommand, NoFrame,
                                FrameHeader, FramePalette, FrameData, FrameEnd };
    using Kind = SerialUiInput::Kind;
    SerialUiInput parse() const;

    uint32_t started_ = 0;
    uint32_t progress_ = 0;
    uint16_t offset_ = 0;
    char input_[24]{};
    uint8_t length_ = 0;
    Reply reply_ = Reply::None;
    bool more_input_ = false;
    bool bad_line_ = false;
    bool discard_ = false;
};

}  // namespace geoputer
