#include "support/StorageFixture.h"
#include "support/MapIndexFixture.h"
#include "task/storage/MapBuildJob.h"
#include "task/storage/galuchat/PlaceLookup.h"
#include "task/storage/galuchat/MapSource.h"
#include "task/storage/ReadFile.h"
#include "task/storage/galuchat/ObservedFileReader.h"
#include "task/storage/galuchat/ReferenceGrid.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <new>
#include <cstring>
using namespace geoputer;
namespace {bool track=false;size_t four_k=0,allocated=0,reader_allocs=0;void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}}
void* operator new(size_t n){if(track){four_k+=n==4096;allocated+=n;reader_allocs+=n==sizeof(ObservedFileReader);}if(auto*p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](size_t n){return ::operator new(n);}void operator delete(void*p)noexcept{std::free(p);}void operator delete[](void*p)noexcept{std::free(p);}void operator delete(void*p,size_t)noexcept{std::free(p);}void operator delete[](void*p,size_t)noexcept{std::free(p);}
void* operator new(size_t n,const std::nothrow_t&) noexcept {try{return ::operator new(n);}catch(...){return nullptr;}}
void* operator new[](size_t n,const std::nothrow_t&) noexcept {try{return ::operator new[](n);}catch(...){return nullptr;}}
void operator delete(void*p,const std::nothrow_t&) noexcept {std::free(p);}
void operator delete[](void*p,const std::nothrow_t&) noexcept {std::free(p);}

int main(int argc,char**argv){try{
    if(argc!=4)return 2;
    namespace fs=std::filesystem;const std::string dataset_root=argv[1];const fs::path dir=fs::path(dataset_root)/"a01";fs::create_directories(dir);
    fs::create_symlink(fs::absolute(argv[2]),dir/"map.glc");fs::create_symlink(fs::absolute(argv[3]),dir/"names.giswordbook");
    std::ofstream(dir/"dataset.ini")<<"[dataset]\nversion=1\nmap=map.glc\ndefault_language=ja\n[ja]\ntitle=Trial\nwordbook=names.giswordbook\n";
    test_index::generate(dir.string(),"map.glc","names.giswordbook");
    CodeCacheBuffer lookup_pixels{};SelectedDataset selected;test_storage::Lookup lookup(lookup_pixels,selected,"",dataset_root);
    lookup.configure("a01","ja");check(lookup.prepare().state==PlaceState::Ready,"prepare shared dataset");
    fs::rename(dir/"dataset.ini",dir/"dataset.hidden"); // Map reads cannot depend on INI after initialization.
    {
        ReadFileSlot slot;
        const FileReadSource index(selected.file(DatasetFile::Index,dataset_root),nullptr,nullptr,
            {config::IndexReadBufferBytes,0},0,&slot);
        const FileReadSource source(selected.file(DatasetFile::Map,dataset_root),nullptr,nullptr,
            {config::MapRectReadBufferBytes,config::FileReadThroughSkipBytes},0,&slot);
        const DiskIndexedMapReader map(selected.map_index,source,index);
        const int x = referenceCell(1400271940,map.unitInvX());
        const int y = referenceCell(356816410,map.unitInvY());
        constexpr unsigned width = 15, height = 17;
        std::array<uint32_t,width*height> south_to_north{}, north_to_south{};
        std::array<uint8_t,config::IndexReadBufferBytes> bytes;
        BorrowedReadBuffer scratch(bytes.data(),bytes.size());
        map.readRect({x,y,width,height},south_to_north.data(),&scratch);
        readReferenceRows(map,x,y+height-1,width,6,north_to_south.data(),scratch);
        readReferenceRows(map,x,y+height-7,width,height-6,north_to_south.data()+6*width,scratch);
        for (unsigned row = 0; row < height; ++row)
            check(std::equal(north_to_south.data()+row*width,north_to_south.data()+(row+1)*width,
                             south_to_north.data()+(height-row-1)*width),"grid band row order");
        const auto east = 180LL*map.unitInvX();
        const auto north = 90LL*map.unitInvY();
        readReferenceRows(map,east-2,north+2,width,height,north_to_south.data(),scratch);
        check(std::all_of(north_to_south.begin(),north_to_south.end(),[](uint32_t cell) { return cell == 0; }),
              "grid clipped past map coverage");
        check(!slot.inUse() && !scratch.inUse(),"grid releases borrowed file and scratch before TX");
        std::cout<<"PASS: file-backed reference grid band order, edge clipping and loan release\n";
    }
    for(unsigned scale:{1u,2u,4u}){
        map::Request req{};req.token=scale;req.screen_generation=1;req.dataset_generation=selected.info.generation;req.latitude=35.681641;req.longitude=140.027194;req.scale=scale;
        map::FixedBoundaryImage output;req.buffer={output.storageData(),output.Capacity,1};
        map::CodeImageBuffer session_pixels{};map::MapSession session(session_pixels);ReadFileSlot job_file;MapBuildJob job(job_file);check(job.start(req,session),"job start");
        four_k=allocated=0;track=true;map::CodeImageBuffer reference_pixels{};auto owned=test_storage::boundary(selected,req,0,nullptr,map::MapSession(reference_pixels),nullptr,nullptr,dataset_root);track=false;const auto owned_four=four_k,owned_bytes=allocated;
        four_k=allocated=reader_allocs=0;track=true;auto borrowed=test_storage::boundary(selected,req,0,nullptr,std::move(session),job.readBuffer(),job.readFile(),dataset_root);track=false;
        check(owned.info.error==map::Error::None && borrowed.info.error==map::Error::None,"map load");
        check(!reader_allocs && !job.readFile()->inUse(),"map generation allocated a Reader or retained the FIL");
        check(!owned_four && !four_k && !owned_bytes && !allocated,"explicit caller-owned map resources must be heapless");
        check(!job.readBuffer()->inUse(),"precheck/index/GLC Reader escaped the synchronous source read");
        check(owned.info.region==borrowed.info.region && owned.view().count==borrowed.view().count && !std::memcmp(owned.pixels,borrowed.pixels,owned.bytes()),"decoded region raster differs");
        map::BoundaryImage reference;check(reference.resize(owned.info.width,owned.info.height),"reference image");
        check(map::buildBoundaryRows(owned.view(),owned.plan,owned.info.region,0,owned.info.height,reference)==map::Error::None,"reference render");
        job.loaded(std::move(borrowed));check(!job.readBuffer(),"rendering must not lend the ended read layout");
        while(!job.complete())job.step();
        check(job.info().error==map::Error::None,"borrowed render");
        check(!std::memcmp(req.buffer.data,reference.data(),reference.bytes()),"boundary bytes differ after borrowed memory overwritten");
        check(job.release(req),"release");
        ++req.token;req.reuse=true;req.region=0;req.region_known=true;check(job.start(req,session),"recolor");
        while(!job.complete())job.step();
        check(job.info().error==map::Error::None && job.release(req),"repeat use");
        std::cout<<"PASS: scale=1/"<<scale<<" cpp_allocation_bytes="<<allocated<<" region_pixels="<<owned.view().count<<" equal raster/boundary, scratch released before rendering\n";
    }
    // Missing/invalid index data must return the loan before releasing the job.
    fs::resize_file(dir/"_mapindex.dat",0);
    map::Request bad{};bad.token=99;bad.screen_generation=1;bad.dataset_generation=selected.info.generation;
    bad.latitude=35.681641;bad.longitude=140.027194;bad.scale=1;
    map::FixedBoundaryImage output;bad.buffer={output.storageData(),output.Capacity,99};
    map::CodeImageBuffer pixels{};map::MapSession session(pixels);ReadFileSlot job_file;MapBuildJob job(job_file);
    check(job.start(bad,session),"failed-precheck job start");
    auto failed=test_storage::boundary(selected,bad,0,nullptr,std::move(session),job.readBuffer(),job.readFile(),dataset_root);
    check(!job.readFile()->inUse(),"failed precheck retained FIL");
    check(failed.info.error==map::Error::ReadError && !job.readBuffer()->inUse(),"failed precheck retained the loan");
    job.loaded(std::move(failed));check(job.release(bad),"release after failed precheck");
    std::cout<<"PASS: invalid index releases shared memory\n";
    lookup.close();check(!selected.ready() && !selected.map_name[0],"close invalidates shared paths");
    check(lookup.prepare().state==PlaceState::DatasetMissing,"revalidation must reread missing INI");
    const auto old_generation=selected.info.generation;
    fs::rename(dir/"dataset.hidden",dir/"dataset.ini");
    test_index::generate(dir.string(),"map.glc","names.giswordbook");
    lookup.close();check(lookup.prepare().state==PlaceState::Ready && selected.info.generation!=old_generation,"revalidation reloads shared dataset");
    check(test_storage::boundary(selected,bad,0,nullptr,map::MapSession(pixels),nullptr,nullptr,dataset_root).info.error==map::Error::Stale,"reject old dataset generation");
    std::cout<<"PASS: one initialization, INI-free map reads, explicit revalidation and stale generation rejection\n";
}catch(const std::exception&e){track=false;std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
