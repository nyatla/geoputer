#include <algorithm>
#include <deque>
#include <stdexcept>
#include <string>
#include "task/storage/galuchat/WordBookCache.h"

using namespace geoputer;
namespace {
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

std::string text(size_t bytes,char letter) {
    std::string value(bytes,letter);
    value.back() = '\0';
    return value;
}
}  // namespace

void testWordBookCache() {
    WordBookCache<config::GpsWordBookCacheBytes> cache;
    char input[] = "県\0市";
    const WordBookNames hierarchy{{input,sizeof(input)},2};
    check(!cache.find(1) && cache.stats().entries == 0, "empty name cache misses");
    cache.remember(0,hierarchy);
    check(!cache.find(0) && !cache.stats().entries, "region zero never enters the name cache");
    cache.remember(UINT32_MAX,hierarchy);
    input[0] = 'X';
    const auto stored = cache.find(UINT32_MAX);
    check(stored && stored.depth == 2 && stored.text == std::string_view("県\0市",sizeof(input)),
          "cache owns both levels and preserves an unsigned 32-bit code");
    cache.clear();
    check(!cache.stats().entries && !cache.stats().hits && !cache.stats().misses && !cache.stats().bytes &&
          !cache.find(UINT32_MAX),"dataset reset drops cached names and statistics");

    WordBookCache<64> small;
    const auto old = text(12,'A'), second = text(9,'B'), third = text(5,'C');
    small.remember(1,{old,1});
    small.remember(2,{second,1});
    check(bool(small.find(1)),"an old entry is accessible before eviction");
    small.remember(3,{third,1});
    check(!small.find(1) && small.find(2).text == second && small.find(3).text == third &&
          small.stats().entries == 2,"evict the first record and compact without losing the second");

    const auto longest = text(config::WordBookHierarchyBytes,'L');
    const auto oversize = text(config::WordBookHierarchyBytes+1,'X');
    cache.remember(1,{longest,1});
    cache.remember(2,{oversize,1});
    check(cache.find(1).text == longest && !cache.find(2),
          "the full-length hierarchy fits and oversize insertions preserve existing data");
    cache.clear();

    // Compare mixed variable-length accesses with an independent FIFO model.
    std::deque<std::pair<uint32_t,std::string>> recent;
    size_t occupied = 0;
    uint32_t random = 0x93a7812u;
    for (unsigned iteration=0; iteration<10000; ++iteration) {
        random = random * 1664525u + 1013904223u;
        const uint32_t code = random % 71u + 1;
        const auto expected = std::find_if(recent.begin(),recent.end(),[=](const auto& item) { return item.first==code; });
        const auto found = cache.find(code);
        check(bool(found) == (expected!=recent.end()),"name-cache eviction agrees with reference FIFO");
        if (found) {
            check(found.depth == 1 && found.text == expected->second,"cached payload survives compaction byte-for-byte");
        } else {
            const auto value = text((random >> 16)%174+1,'A'+code%26);
            const auto length = value.size()+8;
            while (occupied + length > cache.DataCapacity) {
                occupied -= recent.front().second.size()+8;
                recent.pop_front();
            }
            cache.remember(code,{value,1});
            recent.emplace_back(code,value);
            occupied += length;
        }
        check(cache.stats().entries == recent.size() && cache.stats().bytes == occupied,
              "cache stays within its byte budget");
    }
}
