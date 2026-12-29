#pragma once

#include "../BootMode.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <type_traits>
#include <utility>
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif

namespace geoputer {

// Reserve before initializing peripherals and construct before starting tasks.
// The active application's storage stays at the same address until reboot.
template<class Gps, class Usb, class Wifi, class Ble>
class BootModeResources {
public:
    BootModeResources() = default;
    BootModeResources(const BootModeResources&) = delete;
    BootModeResources& operator=(const BootModeResources&) = delete;

    // Destruction requires all tasks, callbacks and borrowers to have stopped.
    ~BootModeResources() {
        if (constructed_) {
            visit([](auto& app) {
                using App = std::decay_t<decltype(app)>;
                app.~App();
            });
        }
#if defined(ARDUINO_ARCH_ESP32)
        heap_caps_free(storage_);
#else
        std::free(storage_);
#endif
    }

    bool reserve(BootMode mode, std::size_t peripheral_bytes = 0) {
        if (storage_) return false;
        switch (mode) {
            case BootMode::GpsLogger:
            case BootMode::UsbStorage:
            case BootMode::WifiManagement:
            case BootMode::BleRemote:
                break;
            default:
                return false;
        }
        mode_ = mode;
        dispatch(mode_, [this, peripheral_bytes](auto type) {
            using App = typename decltype(type)::Application;
            constexpr auto peripheral_alignment = alignof(std::max_align_t);
            constexpr auto peripheral_offset =
                (sizeof(App) + peripheral_alignment - 1) & ~(peripheral_alignment - 1);
            bytes_ = peripheral_bytes ? peripheral_offset + peripheral_bytes : sizeof(App);
#if defined(ARDUINO_ARCH_ESP32)
            const auto alignment = peripheral_bytes ? std::max(alignof(App), peripheral_alignment)
                                                    : alignof(App);
            storage_ = heap_caps_aligned_alloc(alignment, bytes_, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#else
            static_assert(alignof(App) <= alignof(std::max_align_t));
            storage_ = std::malloc(bytes_);
#endif
            if (storage_ && peripheral_bytes)
                peripheral_storage_ = static_cast<std::byte*>(storage_) + peripheral_offset;
        });
        return storage_ != nullptr;
    }

    template<class... Args>
    bool construct(Args&&... args) {
        if (!storage_ || constructed_) return false;
        dispatch(mode_, [&](auto type) {
            using App = typename decltype(type)::Application;
            ::new (storage_) App(std::forward<Args>(args)...);
        });
        constructed_ = true;
        return true;
    }

    template<class F>
    decltype(auto) visit(F&& operation) {
        assert(constructed_);
        return dispatch(mode_, [&](auto type) -> decltype(auto) {
            using App = typename decltype(type)::Application;
            return std::forward<F>(operation)(*static_cast<App*>(storage_));
        });
    }

    std::size_t requestedBytes() const { return bytes_; }
    std::size_t allocatedBytes() const { return storage_ ? bytes_ : 0; }
    std::byte* peripheralStorage() const { return peripheral_storage_; }
    bool constructed() const { return constructed_; }

private:
    template<class T>
    struct ApplicationType { using Application = T; };

    template<class F>
    static decltype(auto) dispatch(BootMode mode, F&& operation) {
        switch (mode) {
            case BootMode::GpsLogger: return operation(ApplicationType<Gps>{});
            case BootMode::UsbStorage: return operation(ApplicationType<Usb>{});
            case BootMode::WifiManagement: return operation(ApplicationType<Wifi>{});
            case BootMode::BleRemote: return operation(ApplicationType<Ble>{});
        }
        std::abort();
    }

    void* storage_ = nullptr;
    std::byte* peripheral_storage_ = nullptr;
    std::size_t bytes_ = 0;
    BootMode mode_ = BootMode::GpsLogger;
    bool constructed_ = false;
};

} // namespace geoputer
