#include "PlaceLookup.h"
#include "TextEncoding.h"
#include "PlaceLineOutput.h"
#include "ObservedFileReader.h"
#include "../dataset/DatasetMetadata.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace geoputer {

void PlaceLookup::configure(std::string_view id,std::string_view language) {
    close();
    const bool valid=selected_.id.assign(id) && selected_.setLanguage(id.empty()?std::string_view{}:language);
    if(!valid)selected_.language[0]='\0';
    selected_.info.state=id.empty()?PlaceState::Unselected:valid?PlaceState::Waiting:PlaceState::MetadataError;
}
void PlaceLookup::releaseReaders() {
    alarm_cell_valid_=false;
    const bool had_reader = wordbook_ || map_;
    wordbook_cache_.clear();
    wordbook_.reset(); map_.reset();book_source_.reset();index_source_.reset();map_source_.reset();
    selected_.clearPrepared();
    if (had_reader && observer_) observer_->cacheState(RgCacheState::Unprepared, true);
}

void PlaceLookup::close() {
    releaseReaders();
    auto generation = selected_.info.generation + 1;
    if (!generation) ++generation;
    selected_.info = {selected_.id.empty()?PlaceState::Unselected:PlaceState::Waiting, 0, config::MaxDatasetChunks, generation};
}

PlaceState PlaceLookup::reject(PlaceState state) {
    releaseReaders();
    selected_.info.state = state;
    return state;
}

PlaceState PlaceLookup::readSelection() {
    DatasetMetadata metadata;
    readDatasetMetadataInto(datasetDirectory(selected_.id.view(),root_).view(),UiLanguage::Japanese,selected_.language,
                            metadata,observer_,{}, {drive_,files_ ? files_->tryAvailable() : nullptr});
    if (metadata.error != DatasetError::None) {
        switch (metadata.error) {
            case DatasetError::Missing: return PlaceState::DatasetMissing;
            case DatasetError::Version: return PlaceState::VersionError;
            case DatasetError::Data: return PlaceState::DataError;
            default: return PlaceState::MetadataError;
        }
    }
    if(!selected_.setLanguage(metadata.language))return PlaceState::MetadataError;
    selected_.display = metadata.display;
    selected_.info.place_text_mode = std::string_view(metadata.language)=="ja"
        ? PlaceTextMode::Japanese16 : PlaceTextMode::Ascii8x16;
    if(!selected_.setNames(metadata.map,metadata.wordbook))return PlaceState::MetadataError;
    SdAccessScope access(observer_);
    struct stat status{};
    if (stat(selected_.file(DatasetFile::Map,root_).resolve().c_str(), &status) || !S_ISREG(status.st_mode) ||
        stat(selected_.file(DatasetFile::Wordbook,root_).resolve().c_str(), &status) || !S_ISREG(status.st_mode)) return PlaceState::DatasetMissing;
    return PlaceState::Ready;
}

PlaceState PlaceLookup::open(BorrowedReadBuffer* work) {
    if (map_ && wordbook_) return PlaceState::Ready;
    // A rejected dataset stays rejected until an explicit close/re-open (e.g.
    // SD remount). GPS samples must not repeatedly scan an unusable file.
    if (datasetInactive(selected_.info.state)) return selected_.info.state;
    selected_.info.limit = config::MaxDatasetChunks;
    const auto selection=readSelection();
    if(selection!=PlaceState::Ready)return selection;
    // Descriptions borrow stable selection paths. Consumers and every scoped
    // Reader are destroyed before these descriptions or paths are reset.
    try {
        map_source_.emplace(selected_.file(DatasetFile::Map,root_),observer_,&timing_.map_io,
            FileReadOptions{config::MapRectReadBufferBytes,config::FileReadThroughSkipBytes},drive_,files_?&files_->secondary():nullptr);
        selected_.map_index=DatasetIndex(drive_,observer_,nullptr,nullptr,files_).loadMap(selected_.file(DatasetFile::Index,root_).resolve().view(),selected_.file(DatasetFile::Map,root_).resolve().view(),&timing_.map_io,&timing_.index_io,&selected_.book_index,selected_.language,work);
        index_source_.emplace(selected_.file(DatasetFile::Index,root_),observer_,&timing_.index_io,
            FileReadOptions{config::IndexReadBufferBytes,0},drive_,files_?&files_->secondary():nullptr);
        map_.emplace(pixels_,selected_.map_index,*map_source_,*index_source_,observer_);
    } catch (const MapChunkLimitExceeded& error) {
        selected_.info.chunks=error.count;
        return selected_.info.state=PlaceState::TooManyChunks;
    }
    selected_.info.chunks=map_->chunkCount();
    selected_.info.unit_inv_x=map_->unitInvX();selected_.info.unit_inv_y=map_->unitInvY();
    DatasetIndex(drive_,observer_,nullptr,nullptr,files_).checkWordBook(selected_.book_index,selected_.file(DatasetFile::Wordbook,root_).resolve().view(),&timing_.wordbook_io,work);
    book_source_.emplace(selected_.file(DatasetFile::Wordbook,root_),observer_,&timing_.wordbook_io,
        FileReadOptions{config::WordBookReadBufferBytes,config::FileReadThroughSkipBytes},drive_,files_?&files_->secondary():nullptr);
    wordbook_.emplace(selected_.book_index,*book_source_,*index_source_);
    selected_.info.protocol_revision = datasetMapRevision(selected_.map_index);
    selected_.info.state = PlaceState::Ready;
    return PlaceState::Ready;
}

void PlaceLookup::prepareInto(DatasetPreparation& result,BorrowedReadBuffer* work) {
    result={};
    PlaceState state;
    try { state = open(work); }
    catch (const std::bad_alloc&) { state = PlaceState::OutOfMemory; }
    catch (const std::exception& error) {
        state = PlaceState::DataError;
        std::snprintf(result.detail, sizeof(result.detail), "%s", error.what());
    }
    if (datasetUnavailable(state)) reject(state);
    result.dataset = selected_.info;
    if (state == PlaceState::TooManyChunks)
        std::snprintf(result.detail, sizeof(result.detail), "Chunks: %llu / Max: %lu",
                      static_cast<unsigned long long>(selected_.info.chunks), static_cast<unsigned long>(selected_.info.limit));
}

bool PlaceLookup::searchRegionInto(const PlaceRequest& request,PlaceResult& result,BorrowedReadBuffer* work) {
    if(!work)throw std::invalid_argument("Place work memory is required");
    if constexpr (config::DetailedDiagnostics) timing_ = {};
    ElapsedTime total(timing_.total_us);
    result={};
    result.request = request;
    result.dataset = selected_.info;
    if (datasetInactive(selected_.info.state)) { result.state = selected_.info.state; return false; }
    if (!request.fix.valid || !std::isfinite(request.fix.latitude) || !std::isfinite(request.fix.longitude) ||
        std::abs(request.fix.latitude) > 90 || std::abs(request.fix.longitude) > 180) {
        result.state = PlaceState::NoFix;
        return false;
    }
    try {
        {
            ElapsedTime elapsed(timing_.open_us);
            result.state = open(work);
        }
        result.dataset = selected_.info;
        if (result.state != PlaceState::Ready) { reject(result.state); result.dataset = selected_.info; return false; }
        // GLC decoding ends before Wordbook lookup. Each Wordbook phase also
        // closes its index Reader before opening the body, sharing one buffer.
        uint32_t code;
        const auto misses = map_->stats().misses;
        const auto hits = map_->stats().hits;
        const auto map_reads = timing_.map_io.reads;
        const auto index_reads = timing_.index_io.reads;
        const auto recordCacheLookup = [&](bool failed) {
            if constexpr (config::DetailedDiagnostics) {
                const auto& stats = map_->stats();
                if (stats.misses != misses) {
                    timing_.rect_us = stats.last_rect_us;
                    timing_.map_cache = CacheLookup::Miss;
                } else if (failed) {
                    timing_.map_cache = CacheLookup::Error;
                } else if (timing_.map_io.reads != map_reads || timing_.index_io.reads != index_reads) {
                    timing_.map_cache = CacheLookup::Partial;
                } else {
                    timing_.map_cache = stats.hits != hits ? CacheLookup::Hit : CacheLookup::Reused;
                }
            }
        };
        try {
            ElapsedTime elapsed(timing_.map_us);
            if(request.alarm_sample) {
                const auto x=galuchat::detail::roundedInt(request.fix.longitude*map_->unitInvX(),"alarm longitude cell");
                const auto y=galuchat::detail::roundedInt(request.fix.latitude*map_->unitInvY(),"alarm latitude cell");
                if(!alarm_cell_valid_ || alarm_cell_x_!=x || alarm_cell_y_!=y || alarm_neighborhood_!=request.neighborhood) {
                    alarm_observation_=map_->observeGridRegion(x,y,request.neighborhood,work);
                    alarm_cell_x_=x;alarm_cell_y_=y;alarm_neighborhood_=request.neighborhood;alarm_cell_valid_=true;
                }
                result.alarm=alarm_observation_;
                code=result.alarm.center;
            } else code = map_->readWgsPoint(request.fix.longitude,request.fix.latitude,work);
        } catch (...) {
            recordCacheLookup(true);
            throw;
        }
        recordCacheLookup(false);
        if (code == 0) {
            result.state = PlaceState::NotFound;
            return false;
        }
        result.region_code = code;
        if (!request.include_name) return false;
        const auto cached = wordbook_cache_.find(code);
        if constexpr (config::DetailedDiagnostics) timing_.wordbook_cache = cached ? CacheLookup::Hit : CacheLookup::Miss;
        if (cached) formatIndexedPlaceNames(cached,result.lines,selected_.display,selected_.info.place_text_mode);
        return !cached;
    } catch (const std::bad_alloc&) {
        result.state = PlaceState::OutOfMemory;
    } catch (const std::exception& error) {
        result.state = PlaceState::DataError;
        std::snprintf(result.detail, sizeof(result.detail), "%s", error.what());
    }
    discardFailedPlace(result);
    return false;
}

void PlaceLookup::finishNameInto(PlaceResult& result,BorrowedReadBuffer* work,GpsWordBookWorkspace& scratch) {
    {
        ElapsedTime elapsed(timing_.wordbook_us);
        const auto code=static_cast<uint32_t>(result.region_code);
        try {
            WordBookNames names;
            try {
                names = wordbook_->readNames(code,scratch.names.data(),scratch.names.size(),scratch.tokens,work);
            } catch (const PlaceEncodingError&) {
                // The display reader only decodes components used by the format.
            }
            if (names) {
                formatIndexedPlaceNames(names,result.lines,selected_.display,selected_.info.place_text_mode);
                wordbook_cache_.remember(code,names);
            } else if (!wordbook_->readPlaceLinesByCode(code,result.lines,selected_.display,scratch.tokens,work,
                                                       selected_.info.place_text_mode)) {
                throw std::runtime_error("invalid region code");
            }
        } catch(const std::bad_alloc&) {
            result.state=PlaceState::OutOfMemory;
        } catch(const PlaceEncodingError& error) {
            result.state=PlaceState::EncodingError;
            std::snprintf(result.detail,sizeof(result.detail),"%s",error.what());
        } catch(const std::exception& error) {
            result.state=PlaceState::DataError;
            std::snprintf(result.detail,sizeof(result.detail),"%s",error.what());
        }
    }
    if constexpr(config::DetailedDiagnostics)timing_.total_us+=timing_.wordbook_us;
    discardFailedPlace(result);
}

void PlaceLookup::discardFailedPlace(PlaceResult& result) {
    if (datasetUnavailable(result.state)) {
        reject(result.state);
        result.region_code = 0;
        std::memset(result.lines, 0, sizeof(result.lines));
    }
    result.dataset = selected_.info;
}

}  // namespace geoputer
