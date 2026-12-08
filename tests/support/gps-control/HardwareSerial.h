#pragma once
#include <cstddef>
#include <string>
#include <cstdint>
constexpr unsigned SERIAL_8N1=0;
class HardwareSerial {
public:
    explicit HardwareSerial(int){}
    bool opened=false, fail_write=false;
    std::string sent, incoming;
    std::size_t rx_buffer_size=256;
    unsigned begin_calls=0, rx_flushes=0, baud_rate=0, config=0;
    int rx_pin=-1, tx_pin=-1;
    std::size_t setRxBufferSize(std::size_t size){
        if(opened)return 0;
        rx_buffer_size=size;
        return size;
    }
    void begin(unsigned baud,unsigned format,int rx,int tx){
        ++begin_calls;
        baud_rate=baud;
        config=format;
        rx_pin=rx;
        tx_pin=tx;
        opened=true;
    }
    explicit operator bool()const{return opened;}
    int available()const{return incoming.size();}
    int read(){if(incoming.empty())return -1;const auto c=static_cast<unsigned char>(incoming[0]);incoming.erase(0,1);return c;}
    size_t write(const uint8_t* bytes,size_t n){if(fail_write)return 0;sent.append(reinterpret_cast<const char*>(bytes),n);return n;}
    void flush(){}
    void flush(bool tx_only){
        if(!tx_only){++rx_flushes;incoming.clear();}
    }
};
inline HardwareSerial Serial1{1};
