#pragma once
#include <cstdio>
#include <cstdint>
class USBCDC {public:
    virtual size_t write(uint8_t byte) { return write(&byte, 1); }
    virtual size_t write(const uint8_t*, size_t size) { return size; }
    template<class... Args> void printf(const char* f,Args... args){std::printf(f,args...);}
    void println(const char* value){std::puts(value);}
};
