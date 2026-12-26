#pragma once

#include "BleUi.h"
#include "BatteryService.h"
#include "LocationService.h"
#include "NusRequests.h"
#include "NusService.h"
#include "BleRecorder.h"
#include "FileTransfer.h"
#include "../common/ModeClockGate.h"
#include "../common/PanelActionReceipt.h"
#include "../../utils/CdcCommandTransport.h"
#include "../../task/ui/AppUiCdc.h"

namespace geoputer {

class BleApplication {
public:
    BleApplication(UiFrameBuffer& frame, HardwareSerial& gps_uart) : ui_(events_,results_,frame), clock_(gps_uart) {}
    bool beginClock();
    bool clockReady() const { return clock_.ready(); }
    bool beginMode();
    void runClockOnce();
    void runOnce();
private:
    bool call(BleChannels::UiRequest& request, BleChannels::Result& result);
    void drainEvents();
    bool publish(uint32_t processed = 0, ActionResult result = ActionResult::None);
    void serviceUi(TickType_t idle_wait=pdMS_TO_TICKS(25));
    void serviceCdc(uint32_t now);
    void sendDiagnostics();
    void updateSettingsView();
    void updateClockView(StartupPhase phase);
    void updateRecordingView();
    void updateConnectionView(const ble::BleStack::State& connection, GpsReception reception, bool subscribed);
    ActionResult execute(const BleAction& action);

    BleChannels::Events events_;
    BleChannels::Results results_;
    BleChannels::Sync sync_{results_};
    BleUiTask ui_;
    PanelActionReceipt receipt_{};
    AppUiCdc cdc_commands_{BootMode::BleRemote};
    uint32_t diagnostics_at_ = 0;
    CommandTransport::Session diagnostics_session_ = 0;
    GpsSnapshotSlot gps_{};
    ModeClockGate clock_;
    ble::BleStack stack_{};
    ble::BatteryService battery_;
    ble::LocationService location_{stack_};
    ble::NusService nus_{stack_};
    ble::NusRequests requests_;
    ble::FileTransferService file_service_{stack_};
    ble::FileTransfer file_transfer_;
    BleRecorder recorder_;
    BleUiData data_{};
    uint32_t clock_revision_ = 0;
    bool clock_only_ = true, gps_started_ = false, dirty_ = false, ui_changed_ = false;
    bool restart_ = false;
};

} // namespace geoputer
