#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace geoputer::ble {

// Writes one TX packet. Revisit the same JSON fields to resume at the saved
// token and byte. Completed tokens are skipped before formatting or escaping.
class NusJsonWriter {
public:
    struct Cursor {
        size_t token = 0;
        size_t byte = 0;
        size_t escape = 0;
    };

    NusJsonWriter(uint8_t* output, size_t capacity, Cursor& cursor)
        : output_(output), capacity_(capacity), cursor_(cursor) {}

    size_t size() const { return size_; }
    bool complete() const { return complete_; }
    bool full() const { return size_ == capacity_; }

    void object() { open('{'); }
    void array() { open('['); }
    void end() {
        assert(depth_);
        assert(frames_[depth_-1].expects_key);
        raw(frames_[--depth_].type == '{' ? "}" : "]");
    }

    void key(std::string_view name) {
        assert(depth_ && frames_[depth_-1].type == '{' && frames_[depth_-1].expects_key);
        frames_[depth_-1].expects_key = false;
        nextElement();
        quoted(name);
        raw(":");
    }

    void value(std::string_view text) { beforeValue(); quoted(text); }
    void value(const char* text) { value(std::string_view(text)); }
    void value(bool flag) { encoded(flag ? "true" : "false"); }
    void null() { encoded("null"); }
    void encoded(std::string_view token) { beforeValue(); raw(token); }
    void newline() {
        assert(!depth_);
        raw("\n");
        complete_ = cursor_.token == token_;
    }

    template<class Integer, std::enable_if_t<std::is_integral_v<Integer>, int> = 0>
    void value(Integer number) {
        beforeValue();
        if (!wantToken()) return;
        char digits[24];
        const auto result = std::to_chars(digits, digits + sizeof(digits), number);
        putRaw({digits, size_t(result.ptr - digits)});
    }

    template<class Value>
    void field(std::string_view name, Value data) { key(name); value(data); }

    template<class Integer>
    void numberOrNull(std::string_view name, Integer number, bool known) {
        key(name);
        if (known) value(number);
        else null();
    }

private:
    struct Frame { char type; bool first; bool expects_key; };

    void open(char type) {
        assert(depth_ < frames_.size());
        beforeValue();
        raw(type == '{' ? "{" : "[");
        frames_[depth_++] = {type, true, true};
    }

    void nextElement() {
        auto& frame = frames_[depth_-1];
        if (!frame.first) raw(",");
        frame.first = false;
    }

    void beforeValue() {
        if (!depth_) return;
        auto& frame = frames_[depth_-1];
        if (frame.type == '[') nextElement();
        else {
            assert(!frame.expects_key);
            frame.expects_key = true;
        }
    }

    bool wantToken() {
        return token_++ == cursor_.token && size_ < capacity_;
    }

    void advanceToken() {
        ++cursor_.token;
        cursor_.byte = cursor_.escape = 0;
    }

    size_t put(std::string_view text) {
        const auto count = std::min(text.size(), capacity_ - size_);
        if (count) std::memcpy(output_ + size_, text.data(), count);
        size_ += count;
        return count;
    }

    void putRaw(std::string_view text) {
        cursor_.byte += put(text.substr(cursor_.byte));
        if (cursor_.byte == text.size()) advanceToken();
    }

    void raw(std::string_view text) {
        if (wantToken()) putRaw(text);
    }

    void quoted(std::string_view text) {
        raw("\"");
        if (wantToken()) {
            while (cursor_.byte < text.size() && size_ < capacity_) {
                const unsigned char ch = text[cursor_.byte];
                if (ch >= 0x20 && ch != '"' && ch != '\\') {
                    output_[size_++] = ch;
                    ++cursor_.byte;
                    continue;
                }
                constexpr char hex[] = "0123456789abcdef";
                char escape[]{'\\', 'u', '0', '0', hex[ch >> 4], hex[ch & 15]};
                size_t length = sizeof(escape);
                if (ch == '"' || ch == '\\') {
                    escape[1] = ch;
                    length = 2;
                }
                cursor_.escape += put(std::string_view(escape,length).substr(cursor_.escape));
                if (cursor_.escape == length) {
                    cursor_.escape = 0;
                    ++cursor_.byte;
                }
            }
            if (cursor_.byte == text.size()) advanceToken();
        }
        raw("\"");
    }

    uint8_t* output_;
    size_t capacity_;
    Cursor& cursor_;
    size_t size_ = 0;
    size_t token_ = 0;
    size_t depth_ = 0;
    std::array<Frame, 8> frames_{};
    bool complete_ = false;
};

} // namespace geoputer::ble
