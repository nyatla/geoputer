#pragma once

#include "utils/Console.h"
#include "utils/CdcDiagnostic.h"
#include <cstdio>

namespace geoputer {
ConsolePort Console;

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
