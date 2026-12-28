#include "BleApplication.h"

#include <Arduino.h>
#include "../../utils/CdcDiagnostic.h"
#include "../../utils/SystemClock.h"
#include "../../BootStatus.h"

namespace geoputer {
namespace {
constexpr uint32_t CdcDiagnosticsPeriodMs = 5000;
}

bool BleApplication::beginClock() {
    if (!clock_.begin()) return false;
    data_.phy = data_.active_phy = loadBlePhy();
    updateSettingsView();
    if (!events_.initialize() || !results_.initialize() || !ui_.initialize() || !ui_.start("BleUI",8192,1)) return false;
    gps_started_ = clock_.startLiveReception(gps_);
    if (!gps_started_) data_.ble.gps = GpsReception::Unavailable;
    updateClockView(StartupPhase::Hardware);
    BleChannels::UiRequest request{};
    request.kind = MessageKind::SetUiScreen;
    request.data = data_;
    BleChannels::Result reply{};
    return call(request, reply);
}

void BleApplication::updateSettingsView() {
    const auto& settings = clock_.settings();
    data_.settings = panelSettings(settings);
    for (unsigned row = 0; row < BleClockRow; ++row)
        data_.choices[row] = settingValue(settings, static_cast<unsigned>(bleSetting(row)));
}

void BleApplication::updateClockView(StartupPhase phase) {
    data_.clock = clock_.view();
    data_.clock.phase = phase;
    data_.clock.tasks_ready = true;
    if (phase == StartupPhase::Running) data_.clock.required = false;
}

void BleApplication::updateRecordingView() {
    const auto& log = recorder_.view();
    auto& current = data_.recording;
    uint8_t actions = 0;
    for (const auto action : {LogAction::Start,LogAction::Pause,LogAction::Resume,LogAction::Stop})
        if (log.allowed(action)) actions |= 1u << unsigned(action);
    const auto error = log.error != LogError::None ? log.error : log.log.error;
    const auto can_restart = log.stopped();
    if (!can_restart && clock_.cancelAcquisition()) {
        updateClockView(StartupPhase::Running);
        dirty_ = true;
    }
    if (log.session_id != current.session || log.recording.state != current.state || actions != current.actions ||
        error != current.error || can_restart != current.can_restart || log.stopping != current.stopping ||
        data_.storage.card != log.card || data_.storage.sd.revision != log.sd.revision) {
        current = {log.session_id,log.recording.state,actions,error,can_restart,log.stopping};
        data_.storage.card = log.card;
        data_.storage.sd = log.sd;
        dirty_ = true;
    }
}

bool BleApplication::beginMode() {
    data_.clock.required = false;
    data_.clock.phase = StartupPhase::Complete;
    if (!publish()) return false;
    vTaskDelay(pdMS_TO_TICKS(BootStatus::NormalHoldMs));
    data_.clock.phase = StartupPhase::Running;
    clock_only_ = false;
    recorder_.begin(FlushIntervals[clock_.settings().flush_interval],gps_started_,clock_.dataset(),clock_.settings().wordbook_language,stack_,nus_);
    battery_.publish(ui_.batterySample().percent);
    const auto before = config::DetailedDiagnostics ? ESP.getFreeHeap() : 0;
    const bool started = stack_.begin({&location_, &nus_, &file_service_, &battery_},data_.active_phy);
    data_.ble.phase = stack_.phase();
    data_.bonds = stack_.bonds();
    dirty_ = true;
    if constexpr (config::DetailedDiagnostics) {
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[BLE] init=");
            text.append(started ? "OK" : "ERROR");
            text.append(" heap_before=");
            text.append(before);
            text.append(" heap=");
            text.append(ESP.getFreeHeap());
            text.append(" min=");
            text.append(ESP.getMinFreeHeap());
            text.append(" largest=");
            text.append(ESP.getMaxAllocHeap());
        });
    } else if (!started) {
        writeCdcDiagnostic([&](ConsoleText& text) { text.append("[BLE] init=ERROR"); });
    }
    // Keep the local UI usable if BLE fails, including the operation to exit the mode.
    return true;
}

bool BleApplication::call(BleChannels::UiRequest& request, BleChannels::Result& result) {
    if (sync_.sendSync(TaskId::UI,ui_.inbox(),request,pdMS_TO_TICKS(50)) != SyncSendResult::AwaitingResult) return false;
    while (sync_.receiveSyncResult(result,pdMS_TO_TICKS(50)) != SyncReceiveResult::Returned) {
        drainEvents();
        vTaskDelay(1);
    }
    return result.status == OperationStatus::Ok;
}

void BleApplication::drainEvents() {
    BleChannels::Event event{};
    while (events_.receive(event)) ui_changed_ = true;
}

bool BleApplication::publish(uint32_t processed, ActionResult result) {
    BleChannels::UiRequest request{};
    request.kind = MessageKind::UpdateUiContent;
    request.data = data_;
    request.processed = processed;
    request.result = result;
    BleChannels::Result reply{};
    if (!call(request, reply)) return false;
    dirty_ = false;
    return true;
}

ActionResult BleApplication::execute(const BleAction& action) {
    const auto completeClock = [this](bool applied, StartupPhase phase) {
        updateClockView(phase);
        updateSettingsView();
        return applied ? ActionResult::Applied : ActionResult::Rejected;
    };
    if (clock_only_) {
        if (action.kind != BleActionKind::Clock) return ActionResult::Rejected;
        return completeClock(clock_.execute(action.clock), StartupPhase::Clock);
    }
    switch (action.kind) {
        case BleActionKind::Clock: {
            if (!recorder_.view().stopped()) return ActionResult::Rejected;
            const bool applied = clock_.executeRuntime(action.clock);
            if (applied && action.clock.command == ModeClockCommand::SetLocal) ++clock_revision_;
            return completeClock(applied, StartupPhase::Running);
        }
        case BleActionKind::SaveSetting:
            if (!bleSettingSupported(action.setting_row) ||
                !clock_.saveSetting(bleSetting(action.setting_row), action.choice)) return ActionResult::Rejected;
            updateClockView(StartupPhase::Running);
            updateSettingsView();
            return ActionResult::Applied;
        case BleActionKind::Exit:
            if (restart_ || !recorder_.view().stopped() || action.mode >= BootMode::BleRemote || !saveBootMode(action.mode))
                return ActionResult::Rejected;
            restart_ = true;
            return ActionResult::Applied;
        case BleActionKind::Restart:
            if (restart_ || !recorder_.view().stopped()) return ActionResult::Rejected;
            restart_ = true;
            return ActionResult::Applied;
        case BleActionKind::SaveBootMode:
            if (action.mode == data_.boot_mode) return ActionResult::Applied;
            if (!saveBootMode(action.mode)) return ActionResult::Rejected;
            data_.boot_mode = action.mode;
            return ActionResult::Applied;
        case BleActionKind::SavePhy:
            if (action.phy == data_.phy) return ActionResult::Applied;
            if (!saveBlePhy(action.phy)) return ActionResult::Rejected;
            data_.phy = action.phy;
            return ActionResult::Applied;
        case BleActionKind::Logging: {
            if (restart_ || !recorder_.local(action.log_action,action.log_session,clock_.ready()))
                return ActionResult::Rejected;
            updateRecordingView();
            return ActionResult::Applied;
        }
        case BleActionKind::StartPairing:
        case BleActionKind::CancelPairing:
        case BleActionKind::Disconnect: {
            const bool applied = action.kind == BleActionKind::StartPairing ? stack_.startPairing(taskTimeMs()) :
                                 action.kind == BleActionKind::CancelPairing ? stack_.cancelPairing() :
                                 stack_.disconnect(action.connection);
            const auto connection = stack_.state();
            updateConnectionView(connection, data_.ble.gps, connection.authenticated && location_.subscribed());
            return applied ? ActionResult::Applied : ActionResult::Rejected;
        }
        case BleActionKind::ForgetPeer: {
            const bool removed = stack_.forget(action.peer);
            data_.bonds = stack_.bonds();
            return removed ? ActionResult::Applied : ActionResult::Rejected;
        }
        case BleActionKind::None:
            return ActionResult::Rejected;
    }
    return ActionResult::Rejected;
}

void BleApplication::serviceUi(TickType_t idle_wait) {
    drainEvents();
    if (receipt_.process<BleChannels::Result>(ui_changed_,
            [this](BleChannels::Result& reply) {
                BleChannels::UiRequest request{};
                request.kind = MessageKind::GetUiContent;
                return call(request, reply);
            },
            [this](BleChannels::Result& reply) { return execute(reply.action); },
            [this](uint32_t id, ActionResult result) { return publish(id, result); })) return;
    if (dirty_) publish();
    else {
        BleChannels::Event event{};
        if (events_.receive(event,idle_wait)) ui_changed_ = true;
    }
}

void BleApplication::runClockOnce() {
    if (data_.clock.phase == StartupPhase::Hardware) {
        data_.clock.phase = StartupPhase::Clock;
        dirty_ = true;
    }
    if (clock_.poll()) {
        updateClockView(StartupPhase::Clock);
        updateSettingsView();
        dirty_ = true;
    }
    serviceUi();
}

void BleApplication::updateConnectionView(const ble::BleStack::State& connection, GpsReception reception, bool subscribed) {
    auto& state = data_.ble;
    const bool connected = connection.handle != ble::NoConnection && !connection.disconnecting;
    const bool peer_changed = state.peer != connection.peer || state.generation != connection.generation ||
                              state.phase != stack_.phase() || state.connected != connected;
    if (peer_changed || state.gps != reception || state.passkey != connection.passkey ||
        state.subscribed != subscribed || state.pairing_seconds != connection.pairing_seconds ||
        state.disconnecting != connection.disconnecting || state.pairing_timed_out != connection.pairing_timed_out) {
        state = {stack_.phase(), reception, connection.passkey, subscribed, connected, connection.peer,
                 connection.generation, connection.pairing_seconds, connection.disconnecting, connection.pairing_timed_out};
        if (peer_changed) data_.bonds = stack_.bonds();
        dirty_ = true;
    }
}

void BleApplication::sendDiagnostics() {
    using Flags = ble::BleStack::Diagnostics;
    const auto values = stack_.diagnostics();
    const auto send = [](const auto& text) {
        return CdcCommandTransport::system().sendDebug(text);
    };
    if (values.valid & Flags::Security) {
        if (!send([&](auto& json) {
            json.textField("[BLE] security request failed: ", values.security_error);
        })) return;
    }
    if (values.valid & Flags::PhyRequest) {
        if (!send([&](auto& json) {
            json.textField("[BLE] PHY request tx=2 rx=2 accepted=", unsigned(values.phy_accepted));
        })) return;
    }
#if GEOPUTER_DIAGNOSTICS
    const auto& state = data_.ble;
    const auto heap = ESP.getFreeHeap();
    const auto minimum = ESP.getMinFreeHeap();
    const auto largest = ESP.getMaxAllocHeap();
    if (!send([&](auto& json) {
        json.textField("[BLE] phase=", unsigned(state.phase));
        json.textField(" subscribed=", unsigned(state.subscribed));
        json.textPart(" gps=");
        json.textPart(gpsReceptionName(state.gps));
        json.textField(" heap=", heap);
        json.textField(" min=", minimum);
        json.textField(" largest=", largest);
    })) return;
    if (values.valid & Flags::Disconnect) {
        if (!send([&](auto& json) {
            json.textField("[BLE] disconnect reason=0x", values.disconnect_reason, 16);
            json.textField(" phy_requested=", unsigned(values.phy_requested));
        })) return;
    }
    if (values.valid & Flags::Phy) {
        if (!send([&](auto& json) {
            json.textField("[BLE] PHY tx=", values.tx_phy);
            json.textField(" rx=", values.rx_phy);
        })) return;
    }
#endif
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    if (values.valid & Flags::IntervalRequest) {
        if (!send([&](auto& json) {
            json.textField("[BLE INTERVAL] requested_us=", unsigned(values.interval_min) * 1250);
            json.textField(" max_us=", unsigned(values.interval_max) * 1250);
            json.textField(" rc=", values.interval_result);
        })) return;
    }
    if (values.valid & Flags::Interval) {
        if (!send([&](auto& json) {
            json.textField("[BLE INTERVAL] actual_us=", unsigned(values.interval) * 1250);
            json.textField(" latency=", values.latency);
            json.textField(" timeout_ms=", unsigned(values.timeout) * 10);
        })) return;
    }
    if (file_transfer_.hasDiagnostics()) {
        send([&](auto& json) { file_transfer_.writeDiagnostics(json); });
    }
#endif
}

void BleApplication::serviceCdc(uint32_t now) {
    auto& ui = ui_.cdcExchange();
    if (!ui.ready()) return;
    auto& cdc = CdcCommandTransport::system();
    cdc.startCommands();
    cdc_commands_.poll(cdc, ui, now, !ui.transferActive());
    cdc_commands_.finish(cdc, ui, ui_.frameBuffer(), now);
    const auto session = cdc.currentSession();
    if (session && !cdc_commands_.sending() &&
        (session != diagnostics_session_ || now - diagnostics_at_ >= CdcDiagnosticsPeriodMs)) {
        diagnostics_session_ = session;
        diagnostics_at_ = now;
        sendDiagnostics();
    }
}

void BleApplication::runOnce() {
    auto& capture = ui_.frameBuffer().screenshot;
    if (capture.pending()) capture.complete(ScreenshotResult::Unsupported);
    const auto now = taskTimeMs();
    if (data_.clock.acquisition == ClockAcquireState::Waiting && clock_.poll()) {
        updateClockView(StartupPhase::Running);
        if (data_.clock.acquisition == ClockAcquireState::Applied) ++clock_revision_;
        updateSettingsView();
        dirty_ = true;
    }
    stack_.poll(now);
    const auto connection = stack_.state();
    auto gps = gps_.read();
    if (!gps_started_) gps.reception = GpsReception::Unavailable;
    recorder_.tick(gps,clock_.settings(),taskTimeMs());
    updateRecordingView();
    const bool subscribed = connection.authenticated && location_.subscribed();
    updateConnectionView(connection, gps.reception, subscribed);
    if (subscribed) location_.publish(gps, connection, now);
    uint64_t utc = UINT64_MAX;
    if (connection.authenticated) systemClockUtcNow(utc);
    file_transfer_.poll(file_service_,recorder_,requests_.transferBytes(),requests_.storageBusy(),
                        clock_.settings().utc_offset_hours,now);
    const auto battery = ui_.batterySample();
    battery_.publish(battery.percent);
    requests_.poll(nus_, {clock_.settings(),gps,battery,utc,taskTimeMs(),clock_revision_,&recorder_.view(),this,
        [](void* owner, LogTarget target, uint32_t id, bool supplied, bool clock_valid) {
            auto& self = *static_cast<BleApplication*>(owner);
            if (self.restart_) return LogControlResult{LogControlError::Busy,0};
            const auto result = self.recorder_.setTarget(target,id,supplied,clock_valid);
            self.updateRecordingView();
            return result;
        },
        [](void* owner, const BleLogBrowseRequest& request) {
            auto& self = *static_cast<BleApplication*>(owner);
            const auto connection = self.stack_.state();
            if (self.file_transfer_.storageBusy() || !connection.authenticated ||
                self.nus_.session() != request.session) return false;
            auto work = request;
            work.connection = connection.generation;
            return self.recorder_.browse(work);
        },
        [](void* owner, LogReadError& error) {
            return static_cast<BleApplication*>(owner)->recorder_.browseResult(error);
        },
        [](void* owner) { static_cast<BleApplication*>(owner)->recorder_.cancelBrowse(); },
        recorder_.available(),
        [](void* owner) {
            auto& self = *static_cast<BleApplication*>(owner);
            if (self.recorder_.view().stopped()) {
                self.restart_ = true;
                // Allow the queued final notification to leave before stopping BLE.
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }, recorder_.available(), file_transfer_.storageBusy(), recorder_.available(),
        [](void* owner, CommandTransport::Session session) {
            return static_cast<BleApplication*>(owner)->nus_.linkInfo(session);
        }});
    stack_.serviceFileInterval(file_transfer_.readingFile() || requests_.readingFile(),taskTimeMs());
    const bool transferring = requests_.transferring() || requests_.readingFile() || file_transfer_.storageBusy() || file_transfer_.sending();
    auto& ui = ui_.cdcExchange();
    const bool binary_transfer = requests_.binaryTransferActive() || file_transfer_.binaryTransferActive() ||
                                 (ui.transferActive() && (requests_.storageBusy() || file_transfer_.storageBusy()));
    ui.setTransferActive(binary_transfer);
    serviceCdc(taskTimeMs());
    // Leave dirty_ and queued UI actions for the next regular UI update.
    if (binary_transfer) vTaskDelay(1);
    else serviceUi(transferring || cdc_commands_.sending() ? 1 : pdMS_TO_TICKS(25));
    if (restart_) {
        stack_.stop();
        vTaskDelay(pdMS_TO_TICKS(100));
        ESP.restart();
    }
}

} // namespace geoputer
