#pragma once

#include "BleLogBrowseTypes.h"
#include <optional>
#include "../../task/storage/ReadFile.h"
#include "../../task/storage/dataset/SelectedDataset.h"
#include "../../task/storage/galuchat/CachedMapReader.h"
#include "../../task/storage/galuchat/WordBookCache.h"

namespace geoputer {

class BleGeo {
public:
    explicit BleGeo(std::string_view root=config::DatasetRoot):root_(root) {}
    void configure(const DatasetId& id, std::string_view language);
    void read(BleGeoReply& out,const BleLogBrowseRequest& request,uint8_t drive,StorageObserver& observer);
    void readRect(BleRectBand& out,const BleRectRequest& rect,uint8_t drive,StorageObserver& observer);
    LogReadError locateBlock(BleBlockInfo& out,uint32_t& offset,uint32_t& bytes,int32_t latitude,
                             int32_t longitude,uint8_t drive,StorageObserver& observer);
    FileReadPath mapPath() const { return selected_.file(DatasetFile::Map,root_); }
private:
    void clearMapCache();
    void invalidateSelection();
    bool prepare(BorrowedReadBuffer& work,uint8_t drive,StorageObserver& observer,UiLanguage language,
                 BleGeoReply* details=nullptr);
    [[gnu::noinline]] void validateSelection(BorrowedReadBuffer& work,uint8_t drive,StorageObserver& observer);
    [[gnu::noinline]] bool readSelection(StorageObserver& observer,UiLanguage language,BleGeoReply* details);
    [[gnu::noinline]] uint32_t readCode(int32_t latitude,int32_t longitude,bool follow_gps,uint8_t drive,
                                       StorageObserver& observer,BorrowedReadBuffer& work);
    [[gnu::noinline]] bool readNames(BleGeoReply& out,uint8_t drive,StorageObserver& observer,BorrowedReadBuffer& work);
    [[gnu::noinline]] WordBookNames readNamesFromBook(BleGeoReply& out,uint8_t drive,StorageObserver& observer,
                                                      BorrowedReadBuffer& work);

    std::string_view root_;
    std::array<uint8_t,config::IndexReadBufferBytes> bytes_;
    ReadFileSlot file_; // Index, GLC and Wordbook readers close before the next begins.
    SelectedDataset selected_;
    CodeCacheBuffer codes_;
    std::optional<FileReadSource> map_source_, index_source_;
    std::optional<CachedMapReader> map_cache_;
    WordBookCache<config::BleWordBookCacheBytes> wordbook_cache_;
};

} // namespace geoputer
