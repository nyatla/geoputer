#pragma once

#include "UiCommands.h"
#include "../../BootMode.h"

namespace geoputer {

// The USB event task signals input only. The active UI task owns the parser and
// sends the existing display frame while rendering is suspended.
class SerialUiTest {
public:
    static constexpr bool supports(BootMode mode) {
        return mode == BootMode::WifiManagement;
    }
    static void listen();
    SerialUiInput poll(bool key_enabled);
    void finish(uint32_t now, const uint8_t* frame, bool key_ready = true);

    bool waitingForKey() const { return reply_ == Reply::KeyOk; }
    bool holdingFrame() const { return reply_ >= Reply::FrameHeader; }

private:
    enum class Reply : uint8_t { None, KeyOk, KeyUnavailable, InvalidCommand, NoFrame,
                                FrameHeader, FramePalette, FrameData, FrameEnd };
    using Kind = SerialUiInput::Kind;
    SerialUiInput parse() const;
    void finishReply(bool abort);

    uint32_t started_ = 0;
    CommandTransport::Session session_ = 0;
    uint16_t offset_ = 0;
    char input_[24]{};
    uint8_t length_ = 0;
    Reply reply_ = Reply::None;
    bool more_input_ = false;
    bool bad_line_ = false;
    bool discard_ = false;
};

}  // namespace geoputer
