#pragma once
#include <array>
#include <cassert>
#include <cstdint>
#include <string_view>

using esp_event_base_t = const char*;
using esp_event_handler_t = void (*)(void*, esp_event_base_t, int32_t, void*);
enum { ARDUINO_USB_CDC_CONNECTED_EVENT, ARDUINO_USB_CDC_DISCONNECTED_EVENT,
       ARDUINO_USB_CDC_RX_OVERFLOW_EVENT, ARDUINO_USB_CDC_RX_EVENT, ARDUINO_USB_CDC_TX_EVENT };
constexpr int pdTRUE = 1;
inline int xSemaphoreTake(int* lock, int) {
    if (*lock) return 0;
    *lock = 1;
    return pdTRUE;
}
inline void xSemaphoreGive(int* lock) {
    assert(*lock == 1);
    *lock = 0;
}

namespace HostCdc {
inline bool connected = false;
inline std::string_view input;
inline std::array<char, 40960> output{};
inline size_t size = 0;
inline size_t budget = output.size();
}

class USBCDC {
public:
    virtual size_t write(uint8_t) { return 0; }
    virtual size_t write(const uint8_t*, size_t) { return 0; }
    explicit operator bool() const { return HostCdc::connected; }
    int available() const { return int(HostCdc::input.size()); }

    size_t read(uint8_t* bytes, size_t count) {
        size_t i = 0;
        while (i < count && available()) bytes[i++] = static_cast<uint8_t>(read());
        return i;
    }

    int read() {
        if (HostCdc::input.empty()) return -1;
        const auto byte = static_cast<uint8_t>(HostCdc::input.front());
        HostCdc::input.remove_prefix(1);
        return byte;
    }

    void onEvent(esp_event_handler_t handler) { any_ = handler; }
    void onEvent(int event, esp_event_handler_t handler) { events_[event] = handler; }
    void emit(int event) {
        if (event == ARDUINO_USB_CDC_CONNECTED_EVENT) HostCdc::connected = true;
        else if (event == ARDUINO_USB_CDC_DISCONNECTED_EVENT) HostCdc::connected = false;
        if (any_) any_(nullptr, nullptr, event, nullptr);
        if (events_[event]) events_[event](nullptr, nullptr, event, nullptr);
    }

protected:
    int itf = 0;
    int mutex_ = 0;
    int* tx_lock = &mutex_;

private:
    esp_event_handler_t any_ = nullptr;
    std::array<esp_event_handler_t, ARDUINO_USB_CDC_TX_EVENT + 1> events_{};
};
