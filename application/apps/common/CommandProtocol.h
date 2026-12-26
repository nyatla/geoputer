#pragma once

#include "CommandJsonWriter.h"
#include "../../Version.h"

namespace geoputer {

inline void writeCommandInfo(CommandJsonWriter& json, const char* mode) {
    json.field("major",4);
    json.field("minor",3);
    json.field("firmware",ApplicationVersion);
    json.field("mode",mode);
}

} // namespace geoputer
