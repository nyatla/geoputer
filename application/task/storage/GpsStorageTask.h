#pragma once

#include <SPI.h>
#include <atomic>
#include <memory>
#include <optional>
#include "SettingsStore.h"
#include "galuchat/PlaceLookup.h"
#include "log/LogWriter.h"
#include "log/LogReader.h"
#include "dataset/DatasetCatalog.h"
#include "../../GpsMessages.h"
#include "StorageScreenResources.h"
#include "GpsStorageResources.h"
#include "StorageIndexLease.h"
#include "StorageReplies.h"
#include "../../utils/Task.h"

namespace geoputer {

namespace wifi { class Files; }

class GpsStorageTask final : public Task<StorageRequest, 1>, private StorageObserver {
public:
    GpsStorageTask(Queue<AppNotification,8>& notifications,Queue<ReturnMessage,1>& results)
        :notifications_(notifications),results_(results),resources_(this){}
    LogError tryAppendLog(const LogCommand&,LogSnapshot&);
protected:
    void run() override;
private:
    LogSnapshot logSnapshot()const{return resources_.log_.writer().snapshot();}
    void initializeCardHardware();
    void stepMap();
    void completeDatasetJob();
    void clearDatasetSelection(DatasetView& view);
    void measureDatasetRegions(DatasetView& view);
    void maintainDatasetIndex(DatasetView& view);
    void applyDatasetSelection(DatasetView& view);

    enum class JobKind : uint8_t { None, LoadSettings, SearchPlace, ReadPlaceName, CheckDataset, BrowseDatasets, Operation, Export };
    bool hasJob() const { return job_kind_ != JobKind::None; }
    void handle(const StorageRequest& request);
    bool handleCdcFile(const StorageRequest& request, SyncReturn& result);
    bool endCdcFile();
    CdcFileResult beginCdcUpload(const CdcUploadRequest& request);
    CdcFileError writeCdcUpload(const CdcUploadPiece& piece);
    bool closeCdcUpload();
    CdcFileError mutateCdcFile(const CdcFileMutation& request);
    CdcFileResult readCdcDataset(uint32_t session);
    CdcFileResult readCdcDetail(const CdcDetailRequest& request);
    CdcFileError readCdcLog(const CdcDetailRequest&, CdcFileReply&, ReadFileSlot&);
    CdcFileError beginCdcMap(const CdcDetailRequest&, CdcFileReply&, ReadFileSlot&);
    CdcFileError nextCdcMap(CdcFileReply&, ReadFileSlot&);
    static CdcFileError nativeCdcError(int error);
    CdcFileError beginCdcRange(FileReadPath path, uint32_t offset, CdcFileReply&, ReadFileSlot&);
    CdcFileError startCdcChunks(CdcFileReply&);
    CdcFileResult readCdcFile(const CdcFileRequest& request);
    CdcFileChunkResult continueCdcFile(const CdcFileRefill& request);
    CdcFileError fillCdcChunk(uint8_t* target, uint16_t size);
    CdcFileError listCdcFiles(const CdcFileRequest&, const ManagedPath&, CdcFileReply&);
    CdcFileError readCdcRange(const CdcFileRequest&, const ManagedPath&, CdcFileReply&);
    void sendReturn();
    void completeJob();
    void completePlaceJob(StorageReadKind kind);
    bool readPlace(PlaceResult& result);
    void publishJobCompletion(StorageReadKind kind,bool ok,const PlaceCompletion* place=nullptr);
    void reportPlaceJob(const PlaceCompletion& place,const char* detail,const PlaceReadTiming* timing);
    void notifyActivity();
    static void indexProgress(void*,const IndexProgress&);
    void sdBegin() override;
    void beginSdAccess(bool publish);
    void sdEnd() override;
    void cacheState(RgCacheState state, bool new_dataset = false) override;
    static void indexIoCheckpoint(void*);
    void flushLog(bool force=false,bool publish=true);
    void stepLogRead();
    void stepExport();
    void notify();
    void mountCard();
    void closeCard();
    bool formatCard();
    bool prepareDirectories();
    void configureDataset();
    void releaseDataset(PlaceState reason);
    bool loadSettings();
    bool saveSettings(const Settings& value,const DatasetId* id=nullptr);

    Queue<AppNotification, 8>& notifications_;
    Queue<ReturnMessage, 1>& results_;
    SettingsStore settings_store_;
    GpsStorageResources& gpsState(){return resources_;}
    const GpsStorageResources& gpsState()const{return resources_;}
    StorageWorkArea& work(){return resources_.screen_resources_.work;}
    const StorageWorkArea& work()const{return resources_.screen_resources_.work;}
    uint64_t read_barrier_session_=0;
    uint32_t read_barrier_=0, read_request_id_=0, statistics_progress_at_=0;
    uint32_t browse_release_generation_=0;
    bool has_read_=false, read_prepared_=false;
    unsigned sd_depth_ = 0;
    bool sd_dirty_ = false, rg_dirty_ = false;
    SPIClass spi_{FSPI};  // LCD uses SPI3/HSPI. SD owns the other SPI peripheral.
    StorageSnapshot state_{};
    StorageReplies replies_;
    StorageCommand job_{};
    uint32_t job_request_id_ = 0;
    uint32_t sequence_ = 0;
    uint8_t drive_ = 0xFF;
    bool nvs_ready_ = false;
    bool mounted_ = false;
    bool initialized_ = false;
    std::atomic<bool> card_activated_{false};
    JobKind job_kind_ = JobKind::None;
    // Destroy readers/writers while observer state and SPI are still alive.
    GpsStorageResources resources_;
    std::optional<ReadFile> cdc_reader_;
    wifi::Files* cdc_writer_ = nullptr; // Lives in the unused tail of the CDC upload loan.
    uint32_t cdc_remaining_ = 0;
    uint32_t cdc_file_loan_ = 0;

};

}  // namespace geoputer
