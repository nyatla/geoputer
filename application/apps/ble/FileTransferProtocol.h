#pragma once

#include "BleLogBrowseTypes.h"
#include <array>
#include <algorithm>
#include <cstring>
#include <string_view>

namespace geoputer::ble::file_transfer {

enum class Op : uint8_t {
    Read = 0x10, ReadNext = 0x12, Write = 0x20, WriteData = 0x22, Delete = 0x30,
    Mkdir = 0x40, List = 0x50, Move = 0x60
};
enum class Status : uint8_t { Ok = 1, Error = 2, ReadOnly = 5 };
inline constexpr size_t ReadHeaderBytes = 16, ListHeaderBytes = 28, NotifyBytes = 255;

inline uint32_t readLe(const uint8_t* bytes, unsigned length) {
    uint32_t value = 0;
    for (unsigned i = 0; i < length; ++i) value |= uint32_t(bytes[i]) << (8 * i);
    return value;
}

inline void writeLe(uint8_t* bytes, uint64_t value, unsigned length) {
    for (unsigned i = 0; i < length; ++i) {
        bytes[i] = static_cast<uint8_t>(value);
        value >>= 8;
    }
}

struct Command {
    Op op{};
    uint32_t offset = 0, length = 0;
    std::array<char, 2 * ManagedPathBytes + 1> path{};
    uint16_t path_size = 0, source_size = 0;
    bool path_truncated = false;

    std::string_view pathView() const {
        return {path.data(), op == Op::Move ? std::min(source_size, path_size) : path_size};
    }
    std::string_view destination() const {
        return op == Op::Move && path_size > source_size ?
            std::string_view(path.data() + source_size + 1, path_size - source_size - 1) : std::string_view{};
    }
};

inline bool decodeHeader(Command& command, const uint8_t*& data, size_t& size, uint64_t& body) {
    command = {};
    command.op = static_cast<Op>(data[0]);
    size_t header;
    switch (command.op) {
        case Op::Read: case Op::ReadNext: case Op::WriteData: header = 12; break;
        case Op::List: case Op::Delete: header = 4; break;
        case Op::Write: header = 20; break;
        case Op::Mkdir: header = 16; break;
        case Op::Move: header = 6; break;
        default: return false;
    }
    if (size < header) return false;
    body = command.op == Op::ReadNext || command.op == Op::WriteData ? 0 : readLe(data + 2,2);
    switch (command.op) {
        case Op::Read: case Op::ReadNext:
            command.offset = readLe(data + 4,4);
            command.length = readLe(data + 8,4);
            if (command.op == Op::ReadNext && data[1] != uint8_t(Status::Ok)) command.length = 0;
            break;
        case Op::Write:
            command.offset = readLe(data + 4,4);
            command.length = readLe(data + 16,4);
            break;
        case Op::WriteData:
            command.offset = readLe(data + 4,4);
            body = command.length = readLe(data + 8,4);
            if (data[1] != uint8_t(Status::Ok)) command.path_truncated = true;
            break;
        case Op::Move:
            command.source_size = static_cast<uint16_t>(body);
            body += 1 + readLe(data + 4,2);
            break;
        default: break;
    }
    if (command.op == Op::WriteData ? body > BleBulkChunkBytes : body > command.path.size()) return false;
    data += header;
    size -= header;
    return true;
}

// Paths can span writes. Write data goes directly into the App's granted buffer.
class Receiver {
public:
    bool append(const uint8_t* data, size_t size) {
        while (size) {
            if (ready_) return false;
            if (!body_ && !decodeHeader(command_,data,size,body_)) return false;
            const auto count = static_cast<size_t>(std::min<uint64_t>(body_,size));
            if (command_.op == Op::WriteData) {
                const auto offset = command_.length - body_;
                if (!destination_ || command_.length > capacity_ || command_.path_truncated) command_.path_truncated = true;
                else if (count) std::memcpy(destination_ + offset,data,count);
            } else {
                const auto stored = std::min(count,command_.path.size() - command_.path_size);
                std::memcpy(command_.path.data() + command_.path_size,data,stored);
                command_.path_size += stored;
                command_.path_truncated |= stored != count;
            }
            body_ -= count;
            data += count;
            size -= count;
            ready_ = body_ == 0;
        }
        return true;
    }

    bool take(Command& command) {
        if (!ready_) return false;
        command = command_;
        ready_ = false;
        if (command.op == Op::WriteData) grant(nullptr,0);
        return true;
    }

    void grant(uint8_t* destination, size_t capacity) { destination_ = destination; capacity_ = capacity; }
    void reset() { body_ = 0; ready_ = false; grant(nullptr,0); }

private:
    Command command_{};
    uint8_t* destination_ = nullptr;
    size_t capacity_ = 0;
    uint64_t body_ = 0;
    bool ready_ = false;
};

inline ManagedPath parsePath(const Command& command) {
    return command.path_truncated ? ManagedPath{} : managedPath(command.pathView());
}

inline void readHeader(uint8_t* bytes, Status status, uint32_t offset, uint32_t total, uint32_t chunk) {
    std::memset(bytes,0,ReadHeaderBytes);
    bytes[0] = 0x11;
    bytes[1] = uint8_t(status);
    writeLe(bytes + 4,offset,4);
    writeLe(bytes + 8,total,4);
    writeLe(bytes + 12,chunk,4);
}

inline size_t listEntry(uint8_t* bytes, Status status, uint32_t index, uint32_t total,
                        std::string_view name = {}, bool directory = false,
                        uint64_t modified_ms = UINT64_MAX, uint32_t size = 0) {
    std::memset(bytes,0,ListHeaderBytes);
    bytes[0] = 0x51;
    bytes[1] = uint8_t(status);
    writeLe(bytes + 2,name.size(),2);
    writeLe(bytes + 4,index,4);
    writeLe(bytes + 8,total,4);
    writeLe(bytes + 12,directory,4);
    constexpr uint64_t NsPerMs = 1'000'000;
    if (modified_ms <= UINT64_MAX / NsPerMs) writeLe(bytes + 16,modified_ms * NsPerMs,8);
    writeLe(bytes + 24,size,4);
    if (!name.empty()) std::memcpy(bytes + ListHeaderBytes,name.data(),name.size());
    return ListHeaderBytes + name.size();
}

inline size_t mutationReply(uint8_t* bytes, const Command& command, Status status, uint32_t offset = 0, uint32_t free = 0) {
    size_t size = 2;
    switch (command.op) {
        case Op::Write: case Op::WriteData: size = 20; break;
        case Op::Mkdir: size = 16; break;
        default: break;
    }
    std::memset(bytes,0,size);
    bytes[0] = command.op == Op::WriteData ? 0x21 : uint8_t(command.op) + 1;
    bytes[1] = uint8_t(status);
    if (size == 20) {
        writeLe(bytes + 4,offset,4);
        writeLe(bytes + 16,free,4);
    }
    return size;
}

} // namespace geoputer::ble::file_transfer
