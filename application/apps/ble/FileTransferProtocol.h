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
    std::array<char, BleFileNameBytes + 8> path{};
    uint16_t path_size = 0;
    bool path_truncated = false;

    std::string_view pathView() const { return {path.data(),path_size}; }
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
        case Op::Write: command.offset = readLe(data + 4,4); break;
        case Op::WriteData:
            command.offset = readLe(data + 4,4);
            body = readLe(data + 8,4);
            break;
        case Op::Move: body += 1 + readLe(data + 4,2); break;
        default: break;
    }
    data += header;
    size -= header;
    return true;
}

// Paths may span writes. Retain only the supported path prefix and basename.
// Write payload and paths for rejected mutations are consumed without buffering.
class Receiver {
public:
    bool append(const uint8_t* data, size_t size) {
        while (size) {
            if (ready_) return false;
            if (!body_ && !decodeHeader(command_,data,size,body_)) return false;
            const auto count = static_cast<size_t>(std::min<uint64_t>(body_,size));
            if (command_.op == Op::Read || command_.op == Op::List) {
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
        return true;
    }

    void reset() { body_ = 0; ready_ = false; }

private:
    Command command_{};
    uint64_t body_ = 0;
    bool ready_ = false;
};

struct Path {
    enum class Kind : uint8_t { Invalid, Root, Directory, File } kind = Kind::Invalid;
    bool exported = false;
    std::string_view name;
};

inline Path parsePath(const Command& command) {
    auto path = command.pathView();
    if (command.path_truncated || path.find('\0') != path.npos) return {};
    if (path == "/") return {Path::Kind::Root,false,{}};
    if (path == "/logs" || path == "/logs/") return {Path::Kind::Directory,false,{}};
    if (path == "/export" || path == "/export/") return {Path::Kind::Directory,true,{}};
    const bool exported = path.substr(0,8) == "/export/";
    if (!exported && path.substr(0,6) != "/logs/") return {};
    path.remove_prefix(exported ? 8 : 6);
    if (!validBleFileName(path)) return {};
    return {Path::Kind::File,exported,path};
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

inline size_t readOnlyReply(uint8_t* bytes, const Command& command) {
    size_t size = 2;
    switch (command.op) {
        case Op::Write: case Op::WriteData: size = 20; break;
        case Op::Mkdir: size = 16; break;
        default: break;
    }
    std::memset(bytes,0,size);
    bytes[0] = command.op == Op::WriteData ? 0x21 : uint8_t(command.op) + 1;
    bytes[1] = uint8_t(Status::ReadOnly);
    if (size == 20) writeLe(bytes + 4,command.offset,4);
    return size;
}

} // namespace geoputer::ble::file_transfer
