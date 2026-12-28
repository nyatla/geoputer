#pragma once

#include "../apps/common/CommandTransport.h"
#include "../apps/common/CommandJsonWriter.h"
#include <atomic>

namespace geoputer {

class CdcCommandTransport final : public CommandTransport {
public:
    static void listen();
    static void useDirectRx(); // Select once, before USB is started.
    static CdcCommandTransport& system() {
        static CdcCommandTransport transport;
        return transport;
    }
    void enableDiagnostics(bool legacy_ui) {
        diagnostics_ = true;
        legacy_ui_ = legacy_ui;
        enable();
    }
    bool diagnosticsEnabled() const { return diagnostics_; }
    bool legacyUi() const { return legacy_ui_; }
    static Session connection();
    static void setActivityHandler(void (*handler)(void*), void* context);
    static void setTxWake(bool enabled);
    static bool txReady();
    static bool activityLit();
    bool takeTxReady() override;
    uint16_t pendingTx(Session session) override;
    bool inputPending() const;
    void enable();
    void startCommands();
    Session currentSession() const;
    Session session() override;
    bool isSessionCurrent(Session id) override { return currentSession() == id; }
    size_t read(Session session, uint8_t* bytes, size_t capacity) override;
    uint16_t maxWriteSize(Session session) override;
    size_t write(Session session, const uint8_t* bytes, size_t size) override;
    size_t writeBuffered(Session session, const uint8_t* bytes, size_t size) override;
    size_t writeBlock(Session session, const uint8_t* bytes, size_t size) override;
    bool txSourcePending() override;
    void flush(Session session) override;
    void close(Session session) override;

    template<class Emit>
    bool sendDebug(const Emit& emit) {
        return sendDebug(&emit, [](const void* context, CommandJsonWriter& json) {
            (*static_cast<const Emit*>(context))(json);
        });
    }

    // Each emitter runs synchronously under one lease. The App uses the
    // non-waiting form so it can still finish an in-flight command response.
    template<class Emit>
    bool sendJson(const Emit& emit, bool wait = false) {
        return sendJson(&emit, [](const void* context, CommandJsonWriter& json) {
            (*static_cast<const Emit*>(context))(json);
        }, wait);
    }


private:
    bool sendDebug(const void* context, void (*emit)(const void*, CommandJsonWriter&));
    bool sendJson(const void* context, void (*emit)(const void*, CommandJsonWriter&), bool wait);
    bool diagnostics_ = false;
    bool legacy_ui_ = false;
    bool commands_started_ = false;
    std::atomic<Session> closed_{0};
    std::atomic<bool> enabled_{false};
    Session opened_ = 0; // Accessed by the owner of the output lease.
};

} // namespace geoputer
