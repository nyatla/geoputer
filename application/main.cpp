#include <Arduino.h>
#include "ApplicationRuntime.h"
#include "BootMode.h"
#include "hardware/LoraSafety.h"
#include "hardware/SystemResources.h"
#include "utils/Console.h"
#include "task/storage/usb/UsbStorage.h"
#include "task/ui/SerialUiTest.h"
#include "task/storage/SettingsStore.h"
#include "utils/SystemClock.h"
#include <USB.h>
#include <esp_mac.h>
#include <esp_bt.h>
#include <esp_heap_caps.h>
#include <tusb.h>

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
    // Reserve the contiguous application block before USB or mode tasks allocate.
    const bool reserved = application.reserve(mode);
    auto& gps_uart = geoputer::openSystemGpsUart();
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
    if (start_usb) {
        geoputer::Console.begin(115200);
        if (!usb_mode) geoputer::SerialUiTest::listen();
        console_started=true;
        USB.productName(usb_mode ? "Geoputer SD" : "Geoputer (USB)");
        // MSC initially reports no medium; Storage publishes it once SD is ready.
        if (usb_mode) {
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
    if (!valid_mode) geoputer::Console.println("[BOOT] invalid mode flag; using GPS logger");
    geoputer::Console.println(ready ? "[APP] selected boot mode started" : "[APP] initialization failed");
}

void loop() {
    // Retry a retained snapshot after CDC attaches; early boot output may be lost.
    // No allocations, buffers or sampling task are needed for this report.
    const auto now = millis();
    if (console_started && (!console_reported || geoputer::config::DetailedDiagnostics) && now-memory_report_at>=10000) {
        memory_report_at=now;
        const auto written=geoputer::Console.printf(
            "[MODE-MEM] mode=%s gps=%u usb=%u wifi=%u ble=%u requested=%u allocated=%u runtime=%u system=%u shared_frame=%u keyboard=%u sd_fil=%u heap=%u min_heap=%u largest=%u internal=%u stack_free=%u"
            " bt_release=%d bt_free_before=%u bt_free_after=%u bt_largest_before=%u bt_largest_after=%u\n",
            ble_boot?"BLE":wifi_boot?"WIFI":usb_boot?"USB":"GPS",
            static_cast<unsigned>(sizeof(geoputer::GpsApplication)),
            static_cast<unsigned>(sizeof(geoputer::UsbApplication)),
            static_cast<unsigned>(sizeof(geoputer::WifiApplication)),
            static_cast<unsigned>(sizeof(geoputer::BleApplication)),
            static_cast<unsigned>(application.requestedBytes()),
            static_cast<unsigned>(application.allocatedBytes()),
            static_cast<unsigned>(sizeof(geoputer::ApplicationRuntime)),
            static_cast<unsigned>(sizeof(geoputer::systemFrameBuffer) + sizeof(geoputer::systemKeyboard)),
            static_cast<unsigned>(sizeof(geoputer::systemFrameBuffer)),
            static_cast<unsigned>(sizeof(geoputer::systemKeyboard)),
            static_cast<unsigned>(sizeof(geoputer::FIL)),ESP.getFreeHeap(),ESP.getMinFreeHeap(),
            heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
            heap_caps_get_free_size(InternalHeap),
            uxTaskGetStackHighWaterMark(nullptr), bluetooth_heap.result,
            static_cast<unsigned>(bluetooth_heap.free_before),
            static_cast<unsigned>(bluetooth_heap.free_after),
            static_cast<unsigned>(bluetooth_heap.largest_before),
            static_cast<unsigned>(bluetooth_heap.largest_after));
        if(written)console_reported=true;
    }
    if (ready) application.runOnce();
    else vTaskDelay(pdMS_TO_TICKS(1000));
}
