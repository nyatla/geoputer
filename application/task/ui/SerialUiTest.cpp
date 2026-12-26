#include "SerialUiTest.h"
#include "UiFrameBuffer.h"
#include "../../utils/Console.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace geoputer {
namespace {
constexpr unsigned Rx = 1;
constexpr unsigned Reset = 2;
std::atomic<unsigned> events{0};

static_assert(sizeof(UiPaletteRgb565) / sizeof(UiPaletteRgb565[0]) <= 10);
constexpr unsigned FrameBytes = 240 * 135 * config::UiColorDepth / 8;
constexpr unsigned ChunkBytes = 36;
static_assert(FrameBytes <= UINT16_MAX && FrameBytes % 3 == 0);
constexpr char Base64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void onConsoleEvent(void*, esp_event_base_t, int32_t id, void*) {
    events.fetch_or(id == ARDUINO_USB_CDC_RX_EVENT ? Rx : Reset, std::memory_order_relaxed);
}

void encode(const uint8_t* source, unsigned count, char* out) {
    for (unsigned i = 0; i < count; i += 3) {
        const unsigned a = source[i], b = source[i + 1], c = source[i + 2];
        *out++ = Base64[a >> 2];
        *out++ = Base64[((a & 3) << 4) | (b >> 4)];
        *out++ = Base64[((b & 15) << 2) | (c >> 6)];
        *out++ = Base64[c & 63];
    }
    *out++ = '\n';
    *out = '\0';
}
}

void SerialUiTest::listen() {
    Console.onEvent(ARDUINO_USB_CDC_RX_EVENT, onConsoleEvent);
    Console.onEvent(ARDUINO_USB_CDC_RX_OVERFLOW_EVENT, onConsoleEvent);
    Console.onEvent(ARDUINO_USB_CDC_DISCONNECTED_EVENT, onConsoleEvent);
}

SerialUiInput SerialUiTest::parse() const {
    std::string_view line(input_, length_);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.compare(0, 5, "/key ") != 0) return {};
    return decodeUiCommandKey(line.substr(5));
}

SerialUiInput SerialUiTest::poll(bool key_enabled) {
    const auto pending = events.load(std::memory_order_relaxed)
        ? events.exchange(0, std::memory_order_relaxed) : 0;
    if (pending & Reset) {
        finishReply(true);
        length_ = 0;
        bad_line_ = false;
        discard_ = true;
    }
    more_input_ |= pending != 0;
    if (reply_ != Reply::None || !more_input_) return {};

    for (unsigned read = 0; read < 64; ++read) {
        const int byte = Console.read();
        if (byte < 0) {
            more_input_ = false;
            discard_ = false;
            break;
        }
        if (discard_) continue;
        if (byte != '\n') {
            if (length_ < sizeof(input_)) input_[length_++] = static_cast<char>(byte);
            else bad_line_ = true;
            continue;
        }

        std::string_view line(input_, length_);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto input = bad_line_ ? SerialUiInput{} : parse();
        if (line == "/ss" && !bad_line_) {
            offset_ = 0;
            reply_ = Reply::FrameHeader;
        } else if (input.kind != Kind::None) {
            reply_ = key_enabled ? Reply::KeyOk : Reply::KeyUnavailable;
        } else if (!line.empty() && line.front() == '/') {
            reply_ = Reply::InvalidCommand;
        }
        length_ = 0;
        bad_line_ = false;
        if (reply_ != Reply::None) {
            return key_enabled ? input : SerialUiInput{};
        }
    }
    return {};
}

void SerialUiTest::finishReply(bool abort) {
    if (session_) {
        auto& output = Console.output();
        if (abort && output.startedWriting()) Console.closeText(session_);
        output.release();
        session_ = 0;
    }
    reply_ = Reply::None;
}

void SerialUiTest::finish(uint32_t now, const uint8_t* frame, bool key_ready) {
    if (reply_ == Reply::None) return;
    auto& output = Console.output();
    if (!session_) {
        if (!output.tryAcquire()) return;
        session_ = Console.legacySession();
        if (!session_) {
            output.release();
            finishReply(false);
            return;
        }
        started_ = now;
        output.start(now);
    }
    // A stalled reader must relinquish the frame even if it cannot receive an error.
    if (Console.legacySession() != session_ || !output.inTime(now) || now - started_ >= 30000) {
        finishReply(true);
        return;
    }
    if (waitingForKey() && !key_ready) return;
    if (holdingFrame() && !frame) reply_ = Reply::NoFrame;

    const char* line = nullptr;
    char buffer[64];
    for (unsigned i = 0; i < 16 && reply_ != Reply::None; ++i) {
        Reply next = Reply::None;
        unsigned count = 0;
        switch (reply_) {
            case Reply::KeyOk: line = "\n@KEY OK\n"; break;
            case Reply::KeyUnavailable: line = "\n@KEY ERR NOT_READY\n"; break;
            case Reply::InvalidCommand: line = "\n@KEY ERR COMMAND\n"; break;
            case Reply::NoFrame: line = "\n@SS ERR NO_FRAME\n"; break;
            case Reply::FrameHeader:
                std::snprintf(buffer, sizeof(buffer), "\n@SS BEGIN 240 135 %s %u\n",
                              config::UiColorDepth == 4 ? "INDEX4" : "RGB565BE", FrameBytes);
                line = buffer;
                next = config::UiColorDepth == 4 ? Reply::FramePalette : Reply::FrameData;
                break;
            case Reply::FramePalette: {
                unsigned pos = std::snprintf(buffer, sizeof(buffer), "\n@SS PAL");
                for (const auto color : UiPaletteRgb565) {
                    pos += std::snprintf(buffer + pos, sizeof(buffer) - pos, " %04X", unsigned(color));
                }
                buffer[pos++] = '\n';
                buffer[pos] = '\0';
                line = buffer;
                next = Reply::FrameData;
                break;
            }
            case Reply::FrameData: {
                count = std::min(ChunkBytes, FrameBytes - offset_);
                const int pos = std::snprintf(buffer, sizeof(buffer), "\n@SS+ %05u ", unsigned(offset_));
                encode(frame + offset_, count, buffer + pos);
                line = buffer;
                next = offset_ + count == FrameBytes ? Reply::FrameEnd : Reply::FrameData;
                break;
            }
            case Reply::FrameEnd: line = "\n@SS END\n"; break;
            case Reply::None: return;
        }
        const auto size = std::strlen(line);
        const auto sent = Console.tryWriteLine(session_, line, size);
        if (!sent) return;
        output.recordWrite(now);
        if (sent != size) {
            finishReply(true);
            return;
        }
        offset_ += count;
        reply_ = next;
    }
    if (reply_ == Reply::None) finishReply(false);
}

}  // namespace geoputer
