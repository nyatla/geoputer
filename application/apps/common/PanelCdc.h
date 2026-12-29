#pragma once

#include "../../task/ui/AppUiCdc.h"
#include "../../utils/CdcCommandTransport.h"
#include "../../utils/Queue.h"
#include "../../utils/SyncClientBase.h"
#include <algorithm>
#include <atomic>

namespace geoputer {

// The App owns the command stream. Its event queue also wakes it for USB I/O.
template<class Event>
class PanelCdc {
public:
    PanelCdc(BootMode mode, Queue<Event, 8>& events) : commands_(mode), events_(events) {}

    void listen() { CdcCommandTransport::setActivityHandler(wake, this); }

    bool handleEvent(const Event& event) {
        if (event.source != TaskId::Application || event.kind != MessageKind::CdcActivity) return false;
        wake_pending_.store(false);
        return true;
    }

    TickType_t service(UiCdcExchange& ui, const UiFrameBuffer& frame, bool key_enabled) {
        const TickType_t idle = pdMS_TO_TICKS(50);
        if (!ui.ready()) return idle;
        auto& cdc = CdcCommandTransport::system();
        cdc.startCommands();
        commands_.poll(cdc,ui,taskTimeMs(),key_enabled);
        CdcCommandTransport::setTxWake(commands_.sending() || ui.frame() == UiCdcExchange::Frame::Borrowed);
        commands_.finish(cdc,ui,frame,taskTimeMs());
        if (!commands_.sending()) {
            CdcCommandTransport::setTxWake(ui.frame() == UiCdcExchange::Frame::Borrowed);
            return cdc.inputPending() ? 1 : idle;
        }
        const auto delay_ms = commands_.txWait(taskTimeMs(),CdcCommandTransport::txReady());
        if (!delay_ms) return 0;
        // The UI can grant the frame or acknowledge a key on its own tick.
        return std::min(idle,std::max<TickType_t>(1,pdMS_TO_TICKS(delay_ms)));
    }

private:
    static void wake(void* context) {
        auto& self = *static_cast<PanelCdc*>(context);
        if (self.wake_pending_.exchange(true)) return;
        Event event{};
        event.source = TaskId::Application;
        event.kind = MessageKind::CdcActivity;
        if (sendSpeculative(self.events_,event) != SpeculativeResult::Queued)
            self.wake_pending_.store(false);
    }

    AppUiCdc commands_;
    Queue<Event, 8>& events_;
    std::atomic<bool> wake_pending_{false};
};

} // namespace geoputer
