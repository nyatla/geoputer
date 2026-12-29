#include <Arduino.h>
#include "ApplicationRuntime.h"
#include "BootMode.h"
#include "hardware/LoraSafety.h"
#include "hardware/SystemResources.h"
#include "utils/Console.h"
#include "utils/CdcBuffers.h"
#include "utils/CdcDiagnostic.h"
#include "task/storage/usb/UsbStorage.h"
#include "task/storage/usb/tinyusb/MscBuffer.h"
#include "utils/CdcCommandTransport.h"
#include "task/storage/SettingsStore.h"
#include "utils/SystemClock.h"
#include <USB.h>
#include <esp_mac.h>
#include <esp_bt.h>
#include <esp_heap_caps.h>
#include <tusb.h>
#include <cstring>

namespace {
geoputer::ApplicationRuntime application;
bool ready = false;
bool usb_boot = false, wifi_boot = false, ble_boot = false, console_started = false, console_reported = false;
uint32_t memory_report_at = 0;

constexpr uint32_t InternalHeap = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
struct BluetoothHeapReport {
    size_t free_before = 0, free_after = 0;
    size_t largest_before = 0, largest_after = 0;
    esp_err_t result = ESP_ERR_NOT_SUPPORTED;
};
BluetoothHeapReport bluetooth_heap;

void releaseGpsBluetoothMemory() {
    bluetooth_heap.free_before = heap_caps_get_free_size(InternalHeap);
    bluetooth_heap.largest_before = heap_caps_get_largest_free_block(InternalHeap);
    // GPS logger can enter BLE mode only by rebooting.
    bluetooth_heap.result = esp_bt_mem_release(ESP_BT_MODE_BTDM);
    bluetooth_heap.largest_after = heap_caps_get_largest_free_block(InternalHeap);
    bluetooth_heap.free_after = heap_caps_get_free_size(InternalHeap);
}
}

void setup() {
    geoputer::holdUnusedLoraInReset(); // Before NVS, USB, UI, GPS or SD initialization.
    geoputer::initializeSystemClock();
    geoputer::BootMode mode;
    const bool valid_mode = geoputer::loadBootMode(mode);
    if (mode == geoputer::BootMode::GpsLogger) releaseGpsBluetoothMemory();
    const bool usb_mode = mode == geoputer::BootMode::UsbStorage;
    usb_boot = usb_mode;wifi_boot=mode==geoputer::BootMode::WifiManagement;
    ble_boot=mode==geoputer::BootMode::BleRemote;
    bool start_usb=true;
    if (mode==geoputer::BootMode::GpsLogger && valid_mode) {
        geoputer::Settings boot_settings=geoputer::defaultSettings();
        geoputer::SettingsStore store;
        const auto state=store.begin()?store.load(boot_settings):geoputer::SettingsState::Unavailable;
        // Keep a diagnostics path when NVS cannot provide a trustworthy policy.
        if (state==geoputer::SettingsState::Loaded || state==geoputer::SettingsState::Defaults)
            start_usb=geoputer::power::policy(boot_settings.power_level,mode).usb_enabled;
    }
    static_assert(alignof(GeoputerCdcBuffers) <= alignof(std::max_align_t));
    static_assert(sizeof(GeoputerCdcBuffers) % 4 == 0, "Keep the MSC buffer word-aligned after CDC");
    const auto cdc_bytes = start_usb ? geoputer_cdc_buffer_bytes() : 0;
    const auto usb_bytes = start_usb ? cdc_bytes + (usb_mode ? GEOPUTER_MSC_BUFFER_BYTES : 0) : 0;
    // Reserve the application and USB buffers before peripherals or mode tasks allocate.
    const bool reserved = application.reserve(mode, usb_bytes);
    auto& gps_uart = geoputer::openSystemGpsUart();
    if (reserved && start_usb) {
        auto* usb_memory = application.peripheralStorage();
        geoputer_cdc_bind_buffers(usb_memory);
        geoputer::CdcCommandTransport::useDirectRx();
        geoputer::Console.begin(115200);
        geoputer::Console.setRxBufferSize(0);
        geoputer::CdcCommandTransport::system().enableDiagnostics();
        geoputer::CdcCommandTransport::listen();
        console_started=true;
        USB.productName(usb_mode ? "Geoputer SD" : "Geoputer (USB)");
        // MSC initially reports no medium; Storage publishes it once SD is ready.
        if (usb_mode) {
            auto* msc_buffer = reinterpret_cast<uint8_t*>(usb_memory + cdc_bytes);
            std::memset(msc_buffer, 0, GEOPUTER_MSC_BUFFER_BYTES);
            geoputer_msc_bind_buffer(msc_buffer);
            geoputer::UsbStorage::registerInterface();
            uint8_t mac[6];
            esp_efuse_mac_get_default(mac);
            char serial[20];
            snprintf(serial, sizeof(serial), "%02X%02X%02X%02X%02X%02X-SD",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            USB.serialNumber(serial);
        }
        USB.begin();
        if (usb_mode) tud_disconnect();
    }
    ready = reserved && application.begin(gps_uart, start_usb);
    // USB mode enumerates from UsbApplication after the clock gate and SD setup.
    if (!valid_mode) geoputer::writeCdcDiagnostic([&](geoputer::ConsoleText& text) { text.append("[BOOT] invalid mode flag; using GPS logger"); });
    geoputer::writeCdcDiagnostic([&](geoputer::ConsoleText& text) { text.append(ready ? "[APP] selected boot mode started" : "[APP] initialization failed"); });
}

void loop() {
    // Retry the boot report if CDC was unavailable at the last attempt.
    const auto now = millis();
    if (console_started &&
        (!console_reported || geoputer::config::DetailedDiagnostics) && now-memory_report_at>=10000) {
        memory_report_at=now;
        const bool written = geoputer::writeCdcDiagnostic([&](geoputer::ConsoleText& text) {
            text.append("[MODE-MEM] mode=");
            text.append(ble_boot ? "BLE" : wifi_boot ? "WIFI" : usb_boot ? "USB" : "GPS");
            text.append(" gps=");
            text.append(sizeof(geoputer::GpsApplication));
            text.append(" usb=");
            text.append(sizeof(geoputer::UsbApplication));
            text.append(" wifi=");
            text.append(sizeof(geoputer::WifiApplication));
            text.append(" ble=");
            text.append(sizeof(geoputer::BleApplication));
            text.append(" requested=");
            text.append(application.requestedBytes());
            text.append(" allocated=");
            text.append(application.allocatedBytes());
            text.append(" runtime=");
            text.append(sizeof(geoputer::ApplicationRuntime));
            text.append(" system=");
            text.append(sizeof(geoputer::systemFrameBuffer) + sizeof(geoputer::systemKeyboard));
            text.append(" shared_frame=");
            text.append(sizeof(geoputer::systemFrameBuffer));
            text.append(" keyboard=");
            text.append(sizeof(geoputer::systemKeyboard));
            text.append(" sd_fil=");
            text.append(sizeof(geoputer::FIL));
            text.append(" heap=");
            text.append(ESP.getFreeHeap());
            text.append(" min_heap=");
            text.append(ESP.getMinFreeHeap());
            text.append(" largest=");
            text.append(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            text.append(" internal=");
            text.append(heap_caps_get_free_size(InternalHeap));
            text.append(" stack_free=");
            text.append(uxTaskGetStackHighWaterMark(nullptr));
            text.append(" bt_release=");
            text.append(bluetooth_heap.result);
            text.append(" bt_free_before=");
            text.append(bluetooth_heap.free_before);
            text.append(" bt_free_after=");
            text.append(bluetooth_heap.free_after);
            text.append(" bt_largest_before=");
            text.append(bluetooth_heap.largest_before);
            text.append(" bt_largest_after=");
            text.append(bluetooth_heap.largest_after);
        });
        if (written) console_reported = true;
    }
    if (ready) application.runOnce();
    else vTaskDelay(pdMS_TO_TICKS(1000));
}
