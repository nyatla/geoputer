#pragma once

#include "Ellipsis.h"
#include <cstring>

namespace geoputer {

// Clip UTF-8 text at a pixel boundary without allocating or splitting a code point.
inline void clipUiText(const char* source,bool japanese,char* out,size_t capacity,unsigned max_pixels) {
    if(!capacity)return;
    out[0]='\0';
    if(!source)return;
    size_t input=0,used=0,short_bytes=0;
    unsigned pixels=0;
    bool clipped=false;
    while(source[input]) {
        const auto first=static_cast<unsigned char>(source[input]);
        const size_t length=utf8CharacterBytes(first);
        const unsigned width=japanese || (first>=128 && !isEllipsis(source+input))?16:8;
        if(pixels+width>max_pixels || used+length>=capacity) {clipped=true;break;}
        std::memcpy(out+used,source+input,length);
        input+=length;used+=length;pixels+=width;
        if(pixels+(japanese?16:8)<=max_pixels && used+EllipsisBytes<capacity)short_bytes=used;
    }
    if(clipped && capacity>EllipsisBytes) {
        used=short_bytes;
        std::memcpy(out+used,EllipsisUtf8,EllipsisBytes);
        used+=EllipsisBytes;
    }
    out[used]='\0';
}

// A large Japanese cell is 16px; English ASCII is 8px, Japanese remains 16px.
inline unsigned uiTextLines(const char* text,bool japanese,unsigned wanted,char* out,size_t capacity,unsigned columns) {
    unsigned row=0,width=0;size_t used=0;
    if(capacity) out[0]=0;
    for(size_t i=0;text[i];) {
        const auto c=static_cast<unsigned char>(text[i]);
        const size_t bytes=c<0x80?1:c<0xe0?2:c<0xf0?3:4;
        const unsigned advance=japanese || (c>=0x80 && !isEllipsis(text+i))?2:1;
        if(width+advance>columns) {++row;width=0;}
        if(row==wanted && used+bytes<capacity) {std::memcpy(out+used,text+i,bytes);used+=bytes;out[used]=0;}
        width+=advance;i+=bytes;
    }
    return row+1;
}

} // namespace geoputer
