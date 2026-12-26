#pragma once

#include "../apps/common/CommandTransport.h"
#include "../apps/common/CommandJsonWriter.h"
#include <atomic>

namespace geoputer {

// Belongs to the active App. A sender holds this lease across packets, while
// the USB driver takes its own mutex only for individual FIFO operations.
class CdcOutput {
public:
    using Session = CommandTransport::Session;
    static constexpr uint32_t StallMs = 2000;

    bool tryAcquire() {
        bool idle = false;
        return busy_.compare_exchange_strong(idle, true);
    }
    void release() { busy_.store(false); }

    void start(uint32_t now) {
        progress_ = now;
        written_ = false;
    }

    bool available(CommandTransport& transport, Session session, uint32_t now) const {
        return transport.session() == session && inTime(now);
    }

    size_t write(CommandTransport& transport, Session session, const uint8_t* bytes,
                 size_t size, uint32_t now) {
        const auto count = transport.write(session, bytes, size);
        if (count) recordWrite(now);
        return count;
    }

    uint32_t stallRemaining(uint32_t now, uint32_t limit) const {
        const auto elapsed = now - progress_;
        return elapsed < limit ? limit - elapsed : 0;
    }
    bool inTime(uint32_t now) const { return stallRemaining(now, StallMs) != 0; }
    bool startedWriting() const { return written_; }

    void recordWrite(uint32_t now) {
        written_ = true;
        progress_ = now;
    }

    void abort(CommandTransport& transport, Session session) const {
        if (startedWriting()) transport.close(session);
    }

    template<class Emit>
    bool writeJson(CommandTransport& transport, Session session, uint32_t now,
                   CommandJsonWriter::Cursor& position, Emit emit) {
        const auto limit = transport.maxWriteSize(session);
        if (!limit) return false;
        struct Sink {
            CdcOutput& output;
            CommandTransport& transport;
            Session session;
            uint32_t now;
        } sink{*this, transport, session, now};
        CommandJsonWriter json([](void* context, std::string_view bytes) {
            auto& tx = *static_cast<Sink*>(context);
            const auto sent = tx.transport.writeBuffered(tx.session,
                reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
            if (sent) tx.output.recordWrite(tx.now);
            return sent;
        }, &sink, limit, position);
        emit(json);
        transport.flush(session);
        return json.complete();
    }

private:
    std::atomic<bool> busy_{false};
    uint32_t progress_ = 0;
    bool written_ = false;
};

} // namespace geoputer
