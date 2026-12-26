#pragma once
#include "StorageWorkArea.h"
#include "StorageMapMemory.h"
namespace geoputer {
// Sessions follow the displayed map; the worker follows accepted jobs.
// GpsStorageTask admits one read/map job, independently of the retained raster.
struct StorageScreenResources {
    explicit StorageScreenResources(map::CodeImageBuffer& pixels,StorageObserver* observer=nullptr)
        :live_map(pixels),log_map(pixels),work(observer){}
    map::MapSession live_map,log_map;
    map::MapSession& session(map::SessionId id) {return id==map::SessionId::Log?log_map:live_map;}
    size_t retainedMapBytes() const {return live_map.bytes()+log_map.bytes();}
    void clearMaps() {live_map.clear();log_map.clear();}
    void selectMap(map::SessionId id) {session(id==map::SessionId::Live?map::SessionId::Log:map::SessionId::Live).clear();}
    LogExporter* beginExport(StorageMapMemory& memory,uint8_t drive) {
        if(!memory.available() || work.mapBusy())return nullptr;
        if(auto* logs=work.activeLogs();logs && (!logs->done() || !logs->releaseForReuse()))return nullptr;
        if(work.files().inUse())return nullptr;
        live_map.unbind();log_map.unbind();
        auto* exporter=memory.beginExport();assert(exporter);
        exporter->setDrive(drive);
        return exporter;
    }
    bool endExport(StorageMapMemory& memory) {
        if(!memory.exporting())return true;
        if(!memory.exporter().closeFiles())return false;
        memory.endExport();
        live_map.bind(memory.image());log_map.bind(memory.image());
        return true;
    }
    CdcFileReply* beginFile(StorageMapMemory& memory, bool listing) {
        if (!memory.available() || work.mapBusy()) return nullptr;
        live_map.unbind();
        log_map.unbind();
        return memory.beginFile(listing);
    }
    void endFile(StorageMapMemory& memory) {
        if (!memory.sendingFile()) return;
        memory.endFile();
        live_map.bind(memory.image());
        log_map.bind(memory.image());
    }
    StorageWorkArea work;
};
} // namespace geoputer
