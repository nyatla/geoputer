#include "DatasetMetadata.h"
#include "../ReadFile.h"
#include "../../../utils/Utf8.h"
#include "../../../utils/Ellipsis.h"
#include <algorithm>
#include <cstring>
#include <cerrno>

namespace geoputer {
namespace {
void trim(std::string_view& s) {
    const auto first=s.find_first_not_of(" \t"),last=s.find_last_not_of(" \t");
    s=first==std::string_view::npos?std::string_view{}:s.substr(first,last-first+1);
}
bool filename(std::string_view name,const char* extension) {
    const size_t n=std::strlen(extension);
    return name.size()>n && name.size()<config::DatasetFilenameBytes && name.find_first_of("/\\:")==std::string_view::npos && name.compare(name.size()-n,n,extension)==0;
}

// The existing line buffer also holds the unread part of the last block.
class MetadataInput {
public:
    MetadataInput(DatasetMetadataSource source,StorageObserver* observer)
        : file_(source.drive,source.file),observer_(observer) {}
    ~MetadataInput() {
        if (file_.opened()) {
            SdAccessScope access(observer_);
            file_.close();
        }
    }
    [[gnu::noinline]] DatasetError open(std::string_view directory) {
        if (!TemporaryPath::fits({directory,"/dataset.ini"})) return DatasetError::Data;
        const TemporaryPath path({directory,"/dataset.ini"});
        SdAccessScope access(observer_);
#ifdef ARDUINO_ARCH_ESP32
        const auto status = file_.openNativeRead(path.view());
        if (status == FR_OK) return DatasetError::None;
        return status == FR_NO_FILE || status == FR_NO_PATH ? DatasetError::Missing : DatasetError::Data;
#else
        if (file_.openRead(path.view())) return DatasetError::None;
        return errno == ENOENT || errno == ENOTDIR ? DatasetError::Missing : DatasetError::Data;
#endif
    }
    DatasetError rewind() {
        {
            SdAccessScope access(observer_);
            if (!file_.seek(0)) return DatasetError::Data;
        }
        begin_ = end_ = 0;
        eof_ = false;
        if (!refill()) return DatasetError::Data;
        if (end_ && static_cast<uint8_t>(bytes_[0]) == 0xef) {
            if (end_ < 3 || std::memcmp(bytes_,"\xef\xbb\xbf",3)) return DatasetError::Metadata;
            begin_ = 3;
        }
        return DatasetError::None;
    }
    // 1 = line, 0 = EOF, -1 = invalid/I/O.
    int line(std::string_view& value) {
        for (;;) {
            value = {bytes_ + begin_,end_ - begin_};
            const auto newline = value.find('\n');
            if (newline != value.npos) {
                begin_ += newline + 1;
                value = value.substr(0,newline);
                if (!value.empty() && value.back() == '\r') value.remove_suffix(1);
                return validLine(value) ? 1 : -1;
            }
            if (eof_) {
                begin_ = end_;
                if (value.empty()) return 0;
                return validLine(value) ? 1 : -1;
            }
            if (value.size() == sizeof(bytes_)) {
                // A maximum-length line may fill the buffer with its trailing CR.
                if (value.back() != '\r') return -1;
                uint8_t lf = 0;
                SdAccessScope access(observer_);
                if (!file_.read(&lf,1) || lf != '\n') return -1;
                begin_ = end_ = 0;
                value.remove_suffix(1);
                return validLine(value) ? 1 : -1;
            }
            if (!refill()) return -1;
        }
    }
private:
    static bool validLine(std::string_view value) {
        return value.size() < config::DatasetLineBytes && value.find('\r') == value.npos && value.find('\0') == value.npos;
    }
    bool refill() {
        const auto retained = end_ - begin_;
        if (retained && begin_) std::memmove(bytes_,bytes_ + begin_,retained);
        begin_ = 0;
        const auto available = sizeof(bytes_) - retained;
        size_t read = 0;
        SdAccessScope access(observer_);
        if (!file_.read(reinterpret_cast<uint8_t*>(bytes_ + retained),available,read)) return false;
        end_ = retained + read;
        eof_ = read < available;
        return true;
    }
    ReadFile file_;
    StorageObserver* observer_;
    char bytes_[config::DatasetLineBytes];
    size_t begin_ = 0, end_ = 0;
    bool eof_ = false;
};
}
void datasetCopyText(char* target,size_t capacity,std::string_view source) {
    if(!target || !capacity) return;
    const bool clipped=source.size()>=capacity && capacity>=4;
    size_t bytes=std::min(capacity-(clipped?4:1),source.size());
    if(bytes<source.size()) while(bytes && (static_cast<unsigned char>(source[bytes])&0xc0)==0x80) --bytes;
    if(bytes)std::memcpy(target,source.data(),bytes);
    if(clipped) {std::memcpy(target+bytes,EllipsisUtf8,EllipsisBytes);bytes+=EllipsisBytes;}
    target[bytes]='\0';
}
void readDatasetMetadataInto(std::string_view directory,UiLanguage ui,const char* requested,
    DatasetMetadata& result,StorageObserver* observer,DatasetMetadataText text,DatasetLanguages& choices,
    DatasetMetadataSource source) {
    result={};
    datasetCopyText(text.title,text.title_capacity,{});datasetCopyText(text.description,text.description_capacity,{});
    choices={};
#ifndef ARDUINO_ARCH_ESP32
    ReadFileSlot host_file;
    if (!source.file) source.file = &host_file;
#endif
    if (!source.file || source.file->inUse()) { result.error=DatasetError::Busy; return; }
    MetadataInput file(source,observer);
    result.error = file.open(directory);
    if (result.error != DatasetError::None) return;
    char default_language[config::DatasetLanguageBytes]{};
    char section_storage[config::DatasetLanguageBytes]{};
    std::string_view section; unsigned common=0,fields=0; bool common_seen=false,title_present=false;
    auto fail=[&](DatasetError e=DatasetError::Metadata) {
        result.error=e;
        choices={};
        datasetCopyText(text.title,text.title_capacity,{});datasetCopyText(text.description,text.description_capacity,{});
    };
    auto finish=[&]() {return section.empty() || section=="dataset" || (fields&5)==5;};
    // Pass one validates every section but retains only common values and language IDs.
    for(unsigned pass=0;pass<2;++pass) {
        if (const auto error = file.rewind(); error != DatasetError::None) return fail(error);
        section={}; fields=0;
        std::string_view display_language;
        if(pass) {
            display_language=ui==UiLanguage::Japanese?"ja":"en";
            if(choices.find(display_language)==choices.count) display_language=default_language;
        }
        int status;
        std::string_view value;
        while((status=file.line(value))>0) {
            if(!validUtf8(value)) return fail();
            trim(value);if(value.empty() || value[0]=='#') continue;
            if(value[0]=='[') {
                if(value.back()!=']' || (!pass && !finish())) return fail();
                const auto next=value.substr(1,value.size()-2);
                if(next.size()>=sizeof(section_storage) || (next!="dataset" && !validDatasetLanguage(next))) return fail();
                std::memcpy(section_storage,next.data(),next.size());section_storage[next.size()]='\0';
                section={section_storage,next.size()};fields=0;
                if(section=="dataset") {if(!pass && common_seen) return fail();common_seen=true;}
                else if(!pass) {
                    if(choices.find(section)!=choices.count) return fail();
                    if(choices.count==choices.ids.size())return fail();
                    std::memcpy(choices.ids[choices.count++].data(),section_storage,next.size()+1);
                }
                continue;
            }
            const auto equal=value.find('=');if(section.empty() || equal==std::string_view::npos) return fail();
            auto key=value.substr(0,equal);value.remove_prefix(equal+1);trim(key);trim(value);
            if(key.empty()) return fail();
            if(section=="dataset") {
                if(pass) continue;
                unsigned bit=0;
                if(key=="version") {bit=1;if(value!="1") return fail(DatasetError::Version);}
                else if(key=="map") {bit=2;if(!filename(value,".glc")) return fail();std::memcpy(result.map,value.data(),value.size());result.map[value.size()]=0;}
                else if(key=="default_language") {bit=4;if(!validDatasetLanguage(value)) return fail();std::memcpy(default_language,value.data(),value.size());default_language[value.size()]=0;}
                if(bit && (common&bit)) return fail();
                common|=bit;
            } else {
                unsigned bit=key=="title"?1:key=="description"?2:key=="wordbook"?4:
                    key=="display_line1"?8:key=="display_line2"?16:0;
                if(!pass) {
                    if(bit && (fields&bit)) return fail();
                    fields|=bit;
                    if((bit==1 && value.empty()) || (bit==4 && !filename(value,".giswordbook"))) return fail();
                    if ((bit == 8 || bit == 16) && !validPlaceFormat(value)) return fail();
                } else {
                    if(key=="wordbook" && !filename(value,".giswordbook")) return fail();
                    if(section==display_language && key=="title") {title_present=!value.empty();datasetCopyText(text.title,text.title_capacity,value);}
                    if(section==display_language && key=="description")datasetCopyText(text.description,text.description_capacity,value);
                    if(section==result.language && key=="wordbook") {std::memcpy(result.wordbook,value.data(),value.size());result.wordbook[value.size()]=0;}
                    if(section==result.language && (key=="display_line1" || key=="display_line2")) {
                        if (!validPlaceFormat(value)) return fail();
                        result.display.specified = true;
                        if(!result.display.setLine(key=="display_line1"?0:1,value)) return fail();
                    }
                }
            }
        }
        if(status<0) return fail();
        if(!pass) {
            if(!finish() || common!=7 || !choices.count || choices.find(default_language)==choices.count)return fail();
            auto selected=choices.find(requested && *requested?requested:default_language);
            if(selected==choices.count)return fail(DatasetError::Missing);
            std::memcpy(result.language,choices.ids[selected].data(),sizeof(result.language));
            result.language_count=choices.count;result.language_index=selected;
        }
    }
    if(!title_present || !result.wordbook[0])return fail();
}

void readDatasetMetadataInto(std::string_view directory,UiLanguage ui,const char* requested,
    DatasetMetadata& result,StorageObserver* observer,DatasetMetadataText text,DatasetMetadataSource source) {
    DatasetLanguages choices;
    readDatasetMetadataInto(directory,ui,requested,result,observer,text,choices,source);
}

} // namespace geoputer
