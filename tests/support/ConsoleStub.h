#pragma once

#include "utils/Console.h"
#include "utils/CdcDiagnostic.h"
#include "utils/CdcCommandTransport.h"
#include <cstdio>

namespace geoputer {
ConsolePort Console;

// These tests model synchronous output with no USB endpoint in flight.
void CdcCommandTransport::setTxWake(bool) {}
bool CdcCommandTransport::txReady() { return false; }
bool CdcCommandTransport::takeTxReady() { return true; }
uint16_t CdcCommandTransport::pendingTx(Session) { return 0; }
size_t CdcCommandTransport::writeBlock(Session session, const uint8_t* bytes, size_t size) {
    return write(session,bytes,size);
}
bool CdcCommandTransport::txSourcePending() { return false; }

bool writeCdcDiagnostic(const void* context, void (*emit)(const void*, ConsoleText&)) {
    ConsoleText text([](void*, std::string_view part) {
        return std::fwrite(part.data(), 1, part.size(), stdout) == part.size();
    }, nullptr);
    emit(context, text);
    return text.append("\n");
}

size_t ConsolePort::write(uint8_t byte) { return std::fputc(byte, stdout) == EOF ? 0 : 1; }
size_t ConsolePort::write(const uint8_t* bytes, size_t size) {
    return std::fwrite(bytes, 1, size, stdout);
}

}
