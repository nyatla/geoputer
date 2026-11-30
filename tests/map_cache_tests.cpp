#include <array>
#include <cmath>
#include <iostream>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <vector>
#include <galuchat/std_file_reader.hpp>
#include "support/MapIndexFixture.h"
#include "task/storage/galuchat/CachedMapReader.h"

using namespace geoputer;
namespace {
using Bytes = std::vector<uint8_t>;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

// Tiny valid WGSMapSet fixtures cover overlaps, zeros and values near uint32's
// limit independently of the geographic fixtures used by the file tests.
void mbUInt(Bytes& out, uint64_t value) {
    if (value < 252) { out.push_back(static_cast<uint8_t>(value)); return; }
    unsigned count; uint64_t base;
    if (value < 508) { out.push_back(255); count = 1; base = 252; }
    else if (value < 66044) { out.push_back(254); count = 2; base = 508; }
    else if (value < 16843260) { out.push_back(253); count = 3; base = 66044; }
    else { out.push_back(252); count = 4; base = 16843260; }
    value -= base;
    while (count--) out.push_back(static_cast<uint8_t>(value >> (count * 8)));
}
Bytes chunk(const char* tag, const Bytes& payload) {
    Bytes result(tag, tag + 4);
    mbUInt(result, payload.size());
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}
void mbPositiveInt(Bytes& out, uint64_t value) {
    if (value < 124) { out.push_back(static_cast<uint8_t>(value)); return; }
    unsigned count; uint64_t base;
    if (value < 380) { out.push_back(127); count = 1; base = 124; }
    else if (value < 65916) { out.push_back(126); count = 2; base = 380; }
    else { out.push_back(125); count = 3; base = 65916; }
    value -= base;
    while (count--) out.push_back(static_cast<uint8_t>(value >> (count * 8)));
}
Bytes mapset(const std::vector<std::array<uint64_t, 4>>& layers, bool separated = false,
             const std::vector<int>& west = {}, unsigned visible_width=2) {
    const std::string version("WGSMapSet/3");
    Bytes header(version.begin(), version.end());
    header.resize(16);
    header.insert(header.end(), {10, 20, 0});  // X/Y unitInv and empty metadata.
    mbUInt(header, layers.size());
    for (size_t i = 0; i < layers.size(); ++i) {
        const int x=west.empty()?100+(separated?static_cast<int>(i)*1000:0):west.at(i);
        const auto start=header.size();
        mbPositiveInt(header,std::abs(x));
        if(x<0)header[start]|=0x80;
        mbPositiveInt(header, 100);
    }
    Bytes result = chunk("GLCH", header);
    for (const auto& values : layers) {
        Bytes payload{static_cast<uint8_t>(visible_width), 2, 1, 0, 0x70};  // 2x2 GI01, raw 2x2 block, direct values.
        for (const auto value : values) mbUInt(payload, value);
        const auto image = chunk("GI01", payload);
        result.insert(result.end(), image.begin(), image.end());
    }
    return result;
}

using CountingFile=test_storage::File;

template<class Function>
void throws(Function operation, const char* message) {
    bool rejected = false;
    try { operation(); } catch (const std::exception&) { rejected = true; }
    check(rejected, message);
}
}

std::vector<uint8_t> oversizedMapFixture(unsigned count) {
    return mapset(std::vector<std::array<uint64_t, 4>>(count, {1, 2, 3, 4}));
}

void testMapCache() {
    {
        test_storage::File file(mapset({{0,77,9,77},{9,77,UINT32_MAX,77}},false,{},1));
        test_storage::Resources resources;
        IndexProgress progress{};
        DatasetIndex index(0,nullptr,[](void* context,const IndexProgress& update){
            *static_cast<IndexProgress*>(context)=update;
        },&progress,&resources.files,&resources.work);
        check(index.measureRegions(file.nativePath())==2 &&
              progress.phase==IndexPhase::Measure && progress.chunks_read==2 &&
              progress.chunks_total==2 && progress.pass==2,
              "region measurement ignores zero and edge padding and deduplicates across chunks and uint32 ranges");
        check(!resources.work.inUse() && !resources.files.inUse(),"measurement returns borrowed buffers and FIL");
    }
    const auto at_limit = mapset(std::vector<std::array<uint64_t, 4>>(config::MaxDatasetChunks, {1, 2, 3, 4}), true);
    auto indexed_source = std::make_shared<CountingFile>(at_limit);
    geoputer::CodeCacheBuffer indexed_pixels{};auto indexed=test_index::cache(indexed_pixels,indexed_source,at_limit);
    check(indexed.chunkCount() == config::MaxDatasetChunks && indexed.stats().bytes == 0,
          "exactly the configured maximum chunks are accepted without allocating the image");
    const auto indexed_before = indexed_source->creates;
    check(indexed.readWgsPoint(10, 5) == 1 && indexed_source->creates == indexed_before + 1,
          "indexed rectangle opens only its intersecting chunk among all indexed chunks");
    const auto indexed_hit = indexed_source->creates;
    check(indexed.readWgsPoint(-30, 5) == 0 && indexed_source->creates == indexed_hit,
          "a rectangle outside all indexed chunks performs no map I/O");

    const auto over_limit = mapset(std::vector<std::array<uint64_t, 4>>(config::MaxDatasetChunks + 1, {1, 2, 3, 4}));
    auto rejected_source = std::make_shared<CountingFile>(over_limit);
    bool rejected_limit = false;
    try { geoputer::CodeCacheBuffer rejected_pixels{};auto rejected=test_index::cache(rejected_pixels,rejected_source,over_limit); }
    catch (const MapChunkLimitExceeded& error) {
        rejected_limit = error.count == config::MaxDatasetChunks + 1 && error.limit == config::MaxDatasetChunks;
    }
    check(rejected_limit && rejected_source->creates == 0,
          "max + 1 chunks are rejected before reading origins or any GI01 header/body");
    const auto bytes = mapset({{1, 2, 3, 4}});
    auto factory = std::make_shared<CountingFile>(bytes);
    geoputer::CodeCacheBuffer cache_pixels{};auto cache=test_index::cache(cache_pixels,factory,bytes);
    check(cache.stats().bytes == 0 && !cache.stats().valid, "header preparation leaves the fixed image invalid");
    const auto before = factory->creates;
    check(!cache.isCached(10, 5) && factory->creates == before && cache.stats().bytes == 0,
          "access-mode prediction on a cold cache does not read or allocate");
    check(cache.readWgsPoint(10, 5) == 1, "first point loads its centered rectangle");
    check(factory->creates == before + 1 && cache.stats().fills == 1 && cache.stats().bytes == 65536,
          "one miss reads one image into a 64 KiB buffer");
    check(cache.stats().bounds.x == 36 && cache.stats().bounds.y == 36, "center is local cell 64,64");
    const auto filled = factory->creates;
    check(cache.isCached(10, 5) && cache.isCached(3.6, 1.8) && cache.isCached(16.3, 8.15) &&
          !cache.isCached(16.4, 5) && !cache.isCached(10, 8.2) &&
          factory->creates == filled && cache.stats().hits == 0,
          "access-mode prediction uses exact cache bounds without reading or changing statistics");
    check(cache.readWgsPoint(10.1, 5) == 2 && cache.readWgsPoint(10, 5.05) == 3 && cache.readWgsPoint(10.1, 5.05) == 4,
          "grid orientation and x/y resolution match the point reader");
    check(cache.readWgsPoint(3.6, 1.8) == 0 && cache.readWgsPoint(16.3, 8.15) == 0,
          "inclusive lower bounds and last upper cells are cache hits, including zero");
    check(factory->creates == filled, "in-range map lookups create no file/read sessions");
    check(cache.observeGridRegion(163,100).center==0 && cache.stats().fills==1 &&
          cache.stats().bounds.x==36 && factory->creates==filled,
          "a cached zero at the edge needs no neighborhood refill");
    check(cache.readWgsPoint(16.4, 5) == 0 && factory->creates == filled + 1,
          "exclusive east boundary triggers a centered refill");
    const auto xfill = factory->creates;
    check(cache.readWgsPoint(16.4, 8.2) == 0 && factory->creates == xfill + 1,
          "exclusive north boundary triggers a centered refill");
    cache.invalidate();
    check(!cache.isCached(10, 5), "invalidated cache predicts a reload");
    check(!cache.stats().valid && cache.stats().bytes == 65536, "invalidation retains the single allocation");
    const auto invalidated = factory->creates;
    cache.readWgsPoint(10, 5);
    check(factory->creates == invalidated + 1, "explicit invalidation forces a new image");

    factory->fail_reads = true;
    check(cache.readWgsPoint(10, 5) == 1, "a hit remains usable without access to the map source");
    // This east-edge refill includes the fixture at its west edge: the 12-byte
    // budget fails after two nonzero cells have actually been written.
    throws([&] { cache.readWgsPoint(16.4, 5); }, "refill propagates read failure");
    check(!cache.stats().valid && cache.stats().failures == 1, "failed refill never publishes partial data");
    throws([&] { cache.readWgsPoint(10, 5); }, "old bounds cannot expose a partially overwritten image");
    factory->fail_reads = false;
    check(cache.readWgsPoint(10, 5) == 1 && cache.stats().valid, "a later successful request recovers from failure");
    cache.invalidate();
    cache.readWgsPoint(-0.05, -0.025);
    check(cache.stats().bounds.x == -65 && cache.stats().bounds.y == -65,
          "negative half-grid coordinates round away from zero like the SDK");
    const auto negative = factory->creates;
    check(cache.readWgsPoint(-0.05, -0.025) == 0 && factory->creates == negative, "undefined regions are cached");
    throws([&] { cache.readWgsPoint(std::numeric_limits<double>::infinity(), 0); }, "nonfinite coordinates are rejected");

    const auto overlaps = mapset({{1, 0, 3, 4}, {2, 2, 2, 2}});
    galuchat::GaluchatWGSMapSet3Reader raw(overlaps);
    geoputer::CodeCacheBuffer overlapping_pixels{};auto overlapping=test_index::cache(overlapping_pixels,std::make_shared<test_storage::File>(overlaps),overlaps);
    uint32_t rect[4]{};
    galuchat::RasterView<uint32_t> raster(2, 2, rect);
    raw.readWgsRect({100, 100, 2, 2}, raster);
    check(rect[0] == 2, "fixture exercises SDK rectangle overwrite order");
    for (int y = 100; y <= 101; ++y) for (int x = 100; x <= 101; ++x) {
        int64_t point = 0;
        check(raw.readWgsPoint(x, y, point), "overlapping fixture point exists");
        check(overlapping.readWgsPoint(x / 10.0, y / 20.0) == point,
              "cache preserves first-nonzero point priority and transparent zeros");
    }
    const auto limit = mapset({{UINT32_MAX, 0, 0, 0}});
    geoputer::CodeCacheBuffer full_pixels{};auto full=test_index::cache(full_pixels,std::make_shared<test_storage::File>(limit),limit);
    check(full.readWgsPoint(10, 5) == UINT32_MAX, "all uint32 code bits are preserved");
    const auto overflow = mapset({{UINT64_C(1) << 32, 0, 0, 0}});
    geoputer::CodeCacheBuffer tooLarge_pixels{};auto tooLarge=test_index::cache(tooLarge_pixels,std::make_shared<test_storage::File>(overflow),overflow);
    throws([&] { tooLarge.readWgsPoint(10, 5); }, "out-of-range codes cannot silently truncate");
    check(!tooLarge.stats().valid, "code overflow leaves no valid cache");
    check(cache.readGridPoint(100,100)==1 && cache.readGridPoint(101,100)==2 && cache.readGridPoint(100,101)==3 && cache.readGridPoint(101,101)==4,
          "integer cell access agrees with WGS sampling without another coordinate rounding");
    const auto date_line = mapset({{1, 1, 1, 1},{1, 1, 1, 1}},false,{1799,-1800});
    auto date_source=std::make_shared<CountingFile>(date_line);
    CodeCacheBuffer date_pixels{};
    auto date_cache=test_index::cache(date_pixels,date_source,date_line);
    const auto crossing=date_cache.observeGridRegion(1800,100);
    check(crossing.center==1 && crossing.agreeing==6 && crossing.valid_points==6 && date_cache.stats().fills==1 &&
          date_cache.isCached(180.0,5.0),"date-line neighbors count both sides in one request, preserving the centered cache");
    std::cout << "PASS: cache boundaries, zero hits/no map I/O, invalidation, partial read failures, overlaps and uint32 range\n";
}

void testMapCacheFile(const std::string& path, const std::string& book, const std::string& temporary) {
    namespace fs = std::filesystem;
    const auto directory = fs::path(temporary) / "saved-index-cache";
    fs::create_directories(directory);
    const auto map = directory / "map.glc", dictionary = directory / "book.giswordbook";
    fs::copy_file(path, map, fs::copy_options::overwrite_existing);
    fs::copy_file(book, dictionary, fs::copy_options::overwrite_existing);
    test_index::generate(directory.string(), "map.glc", "book.giswordbook");
    const auto index_path = (directory / "_mapindex.dat").string();
    geoputer::ReadFileSlots slots;std::array<uint8_t,4096> memory;geoputer::BorrowedReadBuffer work(memory.data(),memory.size());
    geoputer::FileIoTiming source_io{},index_io{};
    const auto map_path=map.string();
    geoputer::FileReadSource source(map_path,nullptr,&source_io,{},0,&slots.primary()),index(index_path,nullptr,&index_io,{},0,&slots.primary());
    geoputer::CodeCacheBuffer cache_pixels{};geoputer::CachedMapReader cache(cache_pixels,test_storage::Index{}.loadMap(index_path,map_path),source,index);
    galuchat::GaluchatWGSMapSet3Reader point(std::make_shared<galuchat::FileReaderFactory>(path, 4096));
    const std::array<std::pair<double, double>, 4> centers{{
        {140.027194, 35.681641}, {139.7528, 35.6852}, {140.0, 35.0}, {-0.2, -0.1}}};
    unsigned checked = 0;
    for (const auto center : centers) {
        cache.readWgsPoint(center.first, center.second,&work);
        const auto rect = cache.stats().bounds;
        const auto sessions = source_io.opens, index_sessions = index_io.opens;
        for (const int y : {0, 1, 31, 63, 64, 65, 96, 126, 127}) for (const int x : {0, 1, 31, 63, 64, 65, 96, 126, 127}) {
            const int ix = rect.x + x, iy = rect.y + y;
            int64_t expected = 0;
            if (!point.readWgsPoint(ix, iy, expected)) expected = 0;
            check(cache.readWgsPoint(ix / static_cast<double>(point.unit_inv_x), iy / static_cast<double>(point.unit_inv_y),&work) == expected,
                  "real cached code must equal original SDK point code");
            ++checked;
        }
        check(source_io.opens == sessions && index_io.opens == index_sessions,
              "real cache hits open neither map nor saved index");
    }
    std::cout << "PASS: " << checked << " real cached/point comparisons; unitInv=" << point.unit_inv_x << ',' << point.unit_inv_y << '\n';
}
