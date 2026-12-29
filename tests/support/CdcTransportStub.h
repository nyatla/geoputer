#pragma once

#include "utils/CdcCommandTransport.h"

namespace geoputer {

// Synchronous output is the default; the App test can retain a USB source across disconnect.
inline bool testCdcSourcePending = false;
void CdcCommandTransport::setTxWake(bool) {}
bool CdcCommandTransport::txReady() { return false; }
bool CdcCommandTransport::takeTxReady() { return true; }
uint16_t CdcCommandTransport::pendingTx(Session) { return 0; }
size_t CdcCommandTransport::writeBlock(Session session, const uint8_t* bytes, size_t size) {
    return write(session,bytes,size);
}
bool CdcCommandTransport::txSourcePending() { return testCdcSourcePending; }

} // namespace geoputer
