#pragma once

#include <cstddef>
#include <cstdint>

namespace geoputer {

class CommandTransport {
public:
    using Session = uint32_t;
    virtual ~CommandTransport() = default;

    // Zero means the stream is unavailable. A new stream has a new session ID.
    virtual Session session() = 0;
    virtual bool isSessionCurrent(Session id) { return session() == id; }
    virtual size_t read(Session session, uint8_t* bytes, size_t capacity) = 0;
    // Nonblocking. The caller retains unsent bytes after a partial write.
    virtual uint16_t maxWriteSize(Session session) = 0;
    virtual size_t write(Session session, const uint8_t* bytes, size_t size) = 0;
    virtual size_t writeBuffered(Session session, const uint8_t* bytes, size_t size) {
        return write(session, bytes, size);
    }
    // Accepted source bytes may remain borrowed by the driver after the session closes.
    virtual size_t writeBlock(Session session, const uint8_t* bytes, size_t size) {
        return write(session, bytes, size);
    }
    virtual bool txSourcePending() { return false; }
    virtual void flush(Session) {}
    virtual bool takeTxReady() { return true; }
    // Includes data in flight. UINT16_MAX means the driver could not be inspected.
    virtual uint16_t pendingTx(Session) { return 0; }
    virtual void close(Session session) = 0;
};

} // namespace geoputer
