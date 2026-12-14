#pragma once
#include "../../../Config.h"
#include <array>
#include <cstdint>
#include <string_view>

namespace geoputer {
// Expanded, parent-first UTF-8 names, including one NUL per component.
struct WordBookNames {
    std::string_view text;
    unsigned depth = 0;
    explicit operator bool() const { return depth && !text.empty(); }
};

// One query owns this typed UI loan. Reuse token arrays for each component.
// Small path and per-component position arrays are operation-local stack data.
struct WordBookWorkspace {
    std::array<uint16_t,config::WordBookLookupTokens> tokens,order;
};
struct GpsWordBookWorkspace {
    WordBookWorkspace tokens;
    std::array<char,config::GpsWordBookScratchBytes> names;
};
static_assert(sizeof(WordBookWorkspace)==config::WordBookLookupTokens*2*sizeof(uint16_t),"Only two token arrays occupy the UI loan");
static_assert(config::PlaceResultLineBytes<UINT16_MAX,"Output positions reserve UINT16_MAX as absent");
static_assert(config::WordBookLookupTokens<=UINT16_MAX,"Token permutations must fit uint16");
} // namespace geoputer
