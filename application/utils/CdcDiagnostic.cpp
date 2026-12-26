#include "CdcDiagnostic.h"
#include "CdcCommandTransport.h"
#include "Console.h"

namespace geoputer {

bool writeCdcDiagnostic(const void* context, void (*emit)(const void*, ConsoleText&)) {
    auto& cdc = CdcCommandTransport::system();
    if (!cdc.diagnosticsEnabled()) return Console.writeText(context, emit);

    return cdc.sendDebug([&](CommandJsonWriter& json) {
        ConsoleText text([](void* writer, std::string_view part) {
            static_cast<CommandJsonWriter*>(writer)->textPart(part);
            return true;
        }, &json);
        emit(context, text);
    });
}

} // namespace geoputer
