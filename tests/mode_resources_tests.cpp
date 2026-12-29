#include <HardwareSerial.h>
#include "ApplicationRuntime.h"
#include "utils/CdcBuffers.h"
#include "task/storage/usb/tinyusb/MscBuffer.h"
#include "support/ConsoleStub.h"
#include "support/CdcTransportStub.h"
#include <cstdio>
#include <stdexcept>
using namespace geoputer;
namespace {
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
unsigned gps_built=0,gps_destroyed=0,usb_built=0,usb_destroyed=0;
struct GpsProbe {explicit GpsProbe(int n):value(n){++gps_built;}~GpsProbe(){++gps_destroyed;}int value;char bytes[256]{};};
struct UsbProbe {explicit UsbProbe(int n):value(n){++usb_built;}~UsbProbe(){++usb_destroyed;}int value;char bytes[128]{};};
}
namespace geoputer {
void GpsUiTask::run(){}void GpsTask::run(){}void GpsStorageTask::run(){}
void UsbUiTask::run(){}void UsbStorageTask::run(){}
void UsbStorageTask::sdBegin(){}void UsbStorageTask::sdEnd(){}
void WifiUiTask::run(){}void WifiStorageTask::run(){}
void WifiStorageTask::sdBegin(){}void WifiStorageTask::sdEnd(){}
void BleUiTask::run(){}
void BleLogStorage::run(){}
void BleLogStorage::sdBegin(){}void BleLogStorage::sdEnd(){}
CommandTransport::Session CdcCommandTransport::session() { return 0; }
CommandTransport::Session CdcCommandTransport::currentSession() const { return 0; }
size_t CdcCommandTransport::read(Session, uint8_t*, size_t) { return 0; }
uint16_t CdcCommandTransport::maxWriteSize(Session) { return 0; }
size_t CdcCommandTransport::write(Session, const uint8_t*, size_t) { return 0; }
size_t CdcCommandTransport::writeBuffered(Session id, const uint8_t* bytes, size_t size) { return write(id, bytes, size); }
void CdcCommandTransport::flush(Session) {}
void CdcCommandTransport::close(Session) {}
namespace ble {
void BleStack::onConnect(NimBLEServer*,NimBLEConnInfo&) {}
void BleStack::onDisconnect(NimBLEServer*,NimBLEConnInfo&,int) {}
uint32_t BleStack::onPassKeyDisplay() { return NoPasskey; }
void BleStack::onAuthenticationComplete(NimBLEConnInfo&) {}
void BleStack::onPhyUpdate(NimBLEConnInfo&,uint8_t,uint8_t) {}
void BleStack::onConnParamsUpdate(NimBLEConnInfo&) {}
bool BatteryService::install(NimBLEServer&) { return false; }
bool LocationService::install(NimBLEServer&) { return false; }
void LocationService::disconnected(uint16_t) {}
void LocationService::onRead(NimBLECharacteristic*,NimBLEConnInfo&) {}
void LocationService::onSubscribe(NimBLECharacteristic*,NimBLEConnInfo&,uint16_t) {}
bool NusService::install(NimBLEServer&) { return false; }
void NusService::disconnected(uint16_t) {}
NusService::Session NusService::session() { return 0; }
uint16_t NusService::maxWriteSize(Session) { return 0; }
size_t NusService::read(Session,uint8_t*,size_t) { return 0; }
size_t NusService::write(Session,const uint8_t*,size_t) { return 0; }
void NusService::close(Session) {}
void NusService::onWrite(NimBLECharacteristic*,NimBLEConnInfo&) {}
void NusService::onSubscribe(NimBLECharacteristic*,NimBLEConnInfo&,uint16_t) {}
bool FileTransferService::install(NimBLEServer&) { return false; }
void FileTransferService::disconnected(uint16_t) {}
void FileTransferService::onWrite(NimBLECharacteristic*,NimBLEConnInfo&) {}
void FileTransferService::onSubscribe(NimBLECharacteristic*,NimBLEConnInfo&,uint16_t) {}
}
void GpsStorageTask::sdBegin(){}void GpsStorageTask::sdEnd(){}void GpsStorageTask::cacheState(RgCacheState,bool){}
}
namespace {
template<class Expected, class F>
void checkMode(BootMode mode, F&& check_app) {
    UiFrameBuffer frame;
    ApplicationRuntime runtime;
    auto& memory = runtime.memory_;
    check(!runtime.requestedBytes() && !runtime.allocatedBytes() && !memory.constructed(),
          "static initialization does not allocate or construct an app");
    check(runtime.reserve(mode) && runtime.requestedBytes() == sizeof(Expected) &&
          runtime.allocatedBytes() == sizeof(Expected), "allocate only the selected app");
    check(!runtime.reserve(mode) && !memory.constructed(), "reservation precedes one-time construction");
    check(memory.construct(frame, Serial1) && !memory.construct(frame, Serial1),
          "the selected app is constructed exactly once");
    check(!runtime.reserve(mode == BootMode::GpsLogger ? BootMode::UsbStorage : BootMode::GpsLogger),
          "a running app cannot be replaced by another mode");
    memory.visit([&](auto& app) {
        using App = std::decay_t<decltype(app)>;
        check((std::is_same_v<App, Expected>), "dispatch visits the selected app");
        if constexpr (std::is_same_v<App, Expected>) {
            check(&app.ui_.frame_buffer_ == &frame, "UI borrows the system framebuffer");
            check_app(app);
        }
    });
}
}

int main() {
    {
        BootModeResources<GpsProbe, UsbProbe, UsbProbe, UsbProbe> memory;
        check(!memory.construct(42), "construction requires a reservation");
        check(!memory.reserve(static_cast<BootMode>(255)) && !memory.allocatedBytes(),
              "invalid mode cannot allocate an app");
        check(memory.reserve(BootMode::GpsLogger) && !gps_built && !usb_built,
              "reservation does not construct any app");
        check(memory.construct(42) && !memory.construct(99), "construct only once");
        check(memory.visit([](auto& app) { return app.value; }) == 42 && gps_built == 1 && !usb_built,
              "constructing GPS leaves USB unconstructed");
    }
    check(gps_destroyed == 1 && !usb_destroyed, "destroy only the constructed app");
    {
        BootModeResources<GpsProbe, UsbProbe, UsbProbe, UsbProbe> memory;
        check(memory.reserve(BootMode::UsbStorage), "reserve USB without constructing it");
        check(!memory.peripheralStorage(), "no extra region for a reservation without USB buffers");
    }
    check(!usb_built && !usb_destroyed, "release an unconstructed reservation");
    {
        BootModeResources<GpsProbe, UsbProbe, UsbProbe, UsbProbe> memory;
        constexpr auto cdc_bytes = sizeof(GeoputerCdcBuffers);
        constexpr auto usb_bytes = cdc_bytes + GEOPUTER_MSC_BUFFER_BYTES;
        check(memory.reserve(BootMode::UsbStorage, usb_bytes), "app and USB memory reserve together");
        auto* buffers = memory.peripheralStorage();
        check(buffers && reinterpret_cast<uintptr_t>(buffers) % alignof(std::max_align_t) == 0,
              "USB buffers are aligned and available before construction");
        buffers[0] = std::byte{1};
        buffers[cdc_bytes] = std::byte{2};
        buffers[usb_bytes - 1] = std::byte{3};
        check(memory.construct(42), "app construction follows buffer setup");
        memory.visit([&](auto& app) {
            const auto begin = reinterpret_cast<uintptr_t>(&app);
            const auto tail = reinterpret_cast<uintptr_t>(buffers);
            check(tail >= begin + sizeof(app) &&
                  tail + usb_bytes == begin + memory.allocatedBytes(),
                  "USB buffers occupy the tail of the same app allocation");
        });
        check(buffers[0] == std::byte{1} && buffers[cdc_bytes] == std::byte{2} &&
              buffers[usb_bytes - 1] == std::byte{3},
              "app construction preserves the bound CDC and MSC regions");
    }
    checkMode<GpsApplication>(BootMode::GpsLogger, [](GpsApplication& app) {
        auto& gps = app.storage_.gpsState();
        check(reinterpret_cast<uintptr_t>(&gps) > reinterpret_cast<uintptr_t>(&app.storage_.state_),
              "Storage observer state outlives reader/writer resources during destruction");
        check(&gps.selected_dataset_ == &gps.place_lookup_.selected_, "lookup borrows Storage's selected dataset");
        check(gps.screen_resources_.map_session.pixels == gps.code_images_.map.image().data(),
              "map sessions use a stable GPS raster");
        check(&app.storage_.work() == &gps.screen_resources_.work, "Reader workspace remains Storage-owned");
        check(&app.ui_.notifications_ == &app.notifications_ && app.gps_.notifications_ == &app.notifications_,
              "all GPS tasks belong to the GPS app");
    });
    checkMode<UsbApplication>(BootMode::UsbStorage, [](UsbApplication& app) {
        check(&app.ui_.events_ == &app.events_ && &app.storage_.events_ == &app.events_, "USB peers use only USB queues");
        check(std::holds_alternative<LogReader>(app.storage_.work_), "USB never constructs a GPS map job");
        check(std::is_same_v<decltype(UsbChannels::UiRequest::data), UsbUiData>, "USB has no GPS images or GPS payload");
    });
    checkMode<WifiApplication>(BootMode::WifiManagement, [](WifiApplication& app) {
        check(&app.ui_.events_ == &app.events_ && &app.storage_.events_ == &app.events_, "Wi-Fi peers use only Wi-Fi queues");
        check(std::is_same_v<decltype(WifiChannels::UiRequest::data), WifiUiData>, "Wi-Fi has no GPS image or payload");
    });
    checkMode<BleApplication>(BootMode::BleRemote, [](BleApplication& app) {
        check(&app.ui_.events_ == &app.events_, "BLE UI uses the BLE app queue");
    });
    static_assert(sizeof(ApplicationRuntime) < sizeof(BleApplication),
                  "the fixed runtime must not embed a mode application");
    std::printf("MODE SIZES host: gps=%zu usb=%zu wifi=%zu ble=%zu frame=%zu runtime=%zu\n",
                sizeof(GpsApplication), sizeof(UsbApplication), sizeof(WifiApplication),
                sizeof(BleApplication), sizeof(UiFrameBuffer), sizeof(ApplicationRuntime));
    std::puts("PASS: one-time per-mode allocation, shared framebuffer, active-only destruction and stable GPS loans");
}
