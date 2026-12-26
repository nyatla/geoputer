#pragma once

#include "ConsoleText.h"

namespace geoputer {

bool writeCdcDiagnostic(const void* context, void (*emit)(const void*, ConsoleText&));

template<class Emit>
bool writeCdcDiagnostic(const Emit& emit) {
    return writeCdcDiagnostic(&emit, [](const void* context, ConsoleText& text) {
        (*static_cast<const Emit*>(context))(text);
    });
}

} // namespace geoputer
