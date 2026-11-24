#pragma once
#include "../../map/MapSession.h"
#include "dataset/DatasetIndexWorkspace.h"
#include "export/LogExporter.h"
#include <cassert>
#include <new>

namespace geoputer {
// One static reservation: map pixels, index scratch, or log export.
class StorageMapMemory {
public:
    using CodeImageBuffer=map::CodeImageBuffer;
    StorageMapMemory()=default;
    ~StorageMapMemory() {assert(role_==Role::Map);}
    StorageMapMemory(const StorageMapMemory&)=delete;
    StorageMapMemory& operator=(const StorageMapMemory&)=delete;
    bool indexing()const {return role_==Role::Index;}
    bool available()const {return role_==Role::Map;}
    bool exporting()const {return role_==Role::Export;}
    map::CodeImageBuffer& image() {assert(available());return data_.map;}
    LogExporter& exporter() {assert(exporting());return data_.exporter;}
private:
    friend class StorageIndexLease;
    friend struct StorageScreenResources;
    DatasetIndexWorkspace* beginIndex() {
        if(!available())return nullptr;
        data_.map.~CodeImageBuffer();
        auto* result=::new(static_cast<void*>(&data_.index)) DatasetIndexWorkspace;
        role_=Role::Index;return result;
    }
    void endIndex() {
        assert(indexing());data_.index.~DatasetIndexWorkspace();
        ::new(static_cast<void*>(&data_.map)) map::CodeImageBuffer;
        role_=Role::Map;
    }
    LogExporter* beginExport() {
        if(!available())return nullptr;
        data_.map.~CodeImageBuffer();
        auto* result=::new(static_cast<void*>(&data_.exporter)) LogExporter;
        role_=Role::Export;return result;
    }
    void endExport() {
        assert(exporting());data_.exporter.~LogExporter();
        ::new(static_cast<void*>(&data_.map)) map::CodeImageBuffer;
        role_=Role::Map;
    }
private:
    enum class Role : uint8_t { Map, Index, Export };
    union Data {
        map::CodeImageBuffer map;
        DatasetIndexWorkspace index;
        LogExporter exporter;
        Data():map{} {}
        ~Data() {}
    } data_;
    Role role_=Role::Map;
};
static_assert(sizeof(LogExporter)<=sizeof(map::CodeImageBuffer),"Log exporter must fit the existing map reservation");
} // namespace geoputer
