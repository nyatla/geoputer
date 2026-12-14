#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include "WordBookWorkspace.h"

namespace geoputer {

struct WordBookCacheStats {
    uint32_t hits = 0, misses = 0;
    uint16_t entries = 0, bytes = 0;
};

// Storage owns the cache for the selected dataset and Wordbook. The headers
// and names stay contiguous. Eviction advances the head without moving data.
template<size_t Bytes>
class WordBookCache {
    struct Header {
        uint32_t code;
        uint16_t bytes;
        uint8_t depth;
        uint8_t reserved = 0;
    };
    static_assert(sizeof(Header)==8,"Wordbook cache record header layout");
    struct State {
        uint32_t hits = 0, misses = 0;
        uint16_t head = 0, tail = 0, entries = 0;
    };

public:
    static_assert(Bytes > sizeof(State)+sizeof(Header) && Bytes <= UINT16_MAX &&
                  Bytes % alignof(State) == 0,"Wordbook cache must fit its fixed byte budget");
    static constexpr size_t DataCapacity = Bytes - sizeof(State);

    // A returned view remains valid until the next insertion or clear.
    WordBookNames find(uint32_t code) {
        if (!code) return {};
        for (size_t offset=state_.head; offset<state_.tail;) {
            const auto header = readHeader(offset);
            offset += sizeof(Header);
            if (header.code == code) {
                ++state_.hits;
                return {{records_.data()+offset,header.bytes},header.depth};
            }
            offset += header.bytes;
        }
        ++state_.misses;
        return {};
    }

    // Insert a successfully decoded name after a cache miss.
    void remember(uint32_t code,WordBookNames names) {
        const auto bytes = names.text.size();
        const auto length = sizeof(Header)+bytes;
        if (!code || !names || names.depth > config::IndexMaxDepth ||
            bytes > config::WordBookHierarchyBytes || length > DataCapacity) return;

        while (length > DataCapacity-used()) {
            const auto oldest = readHeader(state_.head);
            state_.head += sizeof(Header)+oldest.bytes;
            --state_.entries;
        }
        if (length > DataCapacity-state_.tail) {
            const auto remaining = used();
            if (remaining) std::memmove(records_.data(),records_.data()+state_.head,remaining);
            state_.head = 0;
            state_.tail = static_cast<uint16_t>(remaining);
        }

        const Header header{code,static_cast<uint16_t>(bytes),static_cast<uint8_t>(names.depth)};
        std::memcpy(records_.data()+state_.tail,&header,sizeof(header));
        std::memcpy(records_.data()+state_.tail+sizeof(header),names.text.data(),bytes);
        state_.tail += length;
        ++state_.entries;
    }

    void clear() { state_ = {}; }
    WordBookCacheStats stats() const {
        return {state_.hits,state_.misses,state_.entries,static_cast<uint16_t>(used())};
    }

private:
    size_t used() const { return state_.tail-state_.head; }

    Header readHeader(size_t offset) const {
        Header header;
        std::memcpy(&header,records_.data()+offset,sizeof(header));
        return header;
    }

    State state_;
    std::array<char,DataCapacity> records_;
};

static_assert(sizeof(WordBookCache<config::GpsWordBookCacheBytes>)==config::GpsWordBookCacheBytes);
static_assert(sizeof(WordBookCache<config::BleWordBookCacheBytes>)==config::BleWordBookCacheBytes);

}  // namespace geoputer
