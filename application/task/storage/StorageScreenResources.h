#pragma once
#include "StorageWorkArea.h"
#include "StorageMapMemory.h"
namespace geoputer {
// The retained raster belongs to the last map request. The worker follows accepted jobs.
// GpsStorageTask admits one read/map job, independently of the retained raster.
struct StorageScreenResources {
    explicit StorageScreenResources(map::CodeImageBuffer& pixels,StorageObserver* observer=nullptr)
        :map_session(pixels),work(observer){}
    map::MapSession map_session;
    size_t retainedMapBytes() const {return map_session.bytes();}
    void selectMap(map::SessionId id) {
        if (map_session.info.request.session != id) map_session.clear();
    }
    LogExporter* beginExport(StorageMapMemory& memory,uint8_t drive) {
        if(!memory.available() || work.mapBusy())return nullptr;
        if(auto* logs=work.activeLogs();logs && (!logs->done() || !logs->releaseForReuse()))return nullptr;
        if(work.files().inUse())return nullptr;
        map_session.unbind();
        auto* exporter=memory.beginExport();assert(exporter);
        exporter->setDrive(drive);
        return exporter;
    }
    bool endExport(StorageMapMemory& memory) {
        if(!memory.exporting())return true;
        if(!memory.exporter().closeFiles())return false;
        memory.endExport();
        map_session.bind(memory.image());
        return true;
    }
    CdcFileReply* beginFile(StorageMapMemory& memory, bool listing) {
        if (!memory.available() || work.mapBusy()) return nullptr;
        map_session.unbind();
        return memory.beginFile(listing);
    }
    void endFile(StorageMapMemory& memory) {
        if (!memory.sendingFile()) return;
        memory.endFile();
        map_session.bind(memory.image());
    }
    StorageWorkArea work;
};
} // namespace geoputer
