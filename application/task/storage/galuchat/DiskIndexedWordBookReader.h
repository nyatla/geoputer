#pragma once
#include <galuchat/gis_wordbook_reader.hpp>
#include "../dataset/DatasetIndex.h"
#include "ScopedReaderSource.h"
#include "WordBookWorkspace.h"
#include "TextEncoding.h"
#include "../../../PlaceText.h"

namespace geoputer {
// Owns validated header only. Input descriptions outlive this consumer.
// Index and body Readers end in turn, sharing one per-call work buffer.
class DiskIndexedWordBookReader {
public:
    DiskIndexedWordBookReader(DatasetWordBookIndex info,ScopedReaderSource book,ScopedReaderSource index)
        :info_(info),book_(book),index_(index){}
    bool readPlaceLinesByCode(int64_t code,char (&lines)[2][config::PlaceResultLineBytes],
                             const PlaceDisplayFormat& format,WordBookWorkspace& scratch,
                             BorrowedReadBuffer* work,PlaceTextMode mode=PlaceTextMode::Japanese16) const;
    unsigned pathDepth()const;
    uint32_t recordCount()const;
    // Consecutive NUL-terminated UTF-8 hierarchy components in parent-first order.
    // Returns an empty view if the complete path does not fit.
    WordBookNames readNames(uint32_t code,char* output,size_t capacity,WordBookWorkspace& scratch,BorrowedReadBuffer* work) const;
private:
    DatasetWordBookIndex info_;
    ScopedReaderSource book_,index_;
};
void formatIndexedPlaceNames(WordBookNames names,char (&lines)[2][config::PlaceCachedLineBytes],
                             const PlaceDisplayFormat& format,PlaceTextMode mode);
void formatIndexedPlaceNames(WordBookNames names,char (&lines)[2][config::PlaceResultLineBytes],
                             const PlaceDisplayFormat& format,PlaceTextMode mode);
} // namespace geoputer
