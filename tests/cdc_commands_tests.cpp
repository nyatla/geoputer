#include "task/ui/UiCommands.h"
#include "apps/common/ReferenceJson.h"
#include "task/ui/UiFrameBuffer.h"
#include "task/ui/UiCdcExchange.h"
#include "task/storage/dataset/DatasetTypes.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>

namespace {
class MemoryTransport final : public geoputer::CommandTransport {
public:
    Session session() override { return current; }
    size_t read(Session id, uint8_t* bytes, size_t capacity) override {
        assert(id == current);
        const auto count = std::min(capacity,input.size());
        std::memcpy(bytes,input.data(),count);
        input.erase(0,count);
        return count;
    }
    uint16_t maxWriteSize(Session id) override { return id == current ? 31 : 0; }
    size_t write(Session id, const uint8_t* bytes, size_t size) override {
        if (!current || id != current || stalled || !write_budget) return 0;
        const auto count = std::min({size,size_t(7),write_budget}); // Force partial writes.
        write_budget -= count;
        output.append(reinterpret_cast<const char*>(bytes),count);
        return count;
    }
    size_t writeBlock(Session id, const uint8_t* bytes, size_t size) override {
        const auto count = write(id,bytes,size);
        if (count && track_source) pending_source = bytes;
        return count;
    }
    bool txSourcePending() override { return pending_source != nullptr; }
    void close(Session id) override {
        if (id == current) current = 0;
    }
    Session current = 1;
    std::string input, output;
    bool stalled = false;
    bool track_source = false;
    const uint8_t* pending_source = nullptr;
    bool automatic_wake = true, tx_ready = false;
    uint16_t pending_tx = 0;
    size_t write_budget = SIZE_MAX;
    bool takeTxReady() override { return automatic_wake || std::exchange(tx_ready,false); }
    uint16_t pendingTx(Session) override { return write_budget ? pending_tx : 1; }
};
}

int main(int argc, char** argv) {
    using namespace geoputer;
    assert(argc == 2);
    MemoryTransport transport;
    CdcOutput output;
    UiCommands commands(output);
    UiFrameBuffer frame;
    for (size_t i = 0; i < sizeof(frame.data); ++i) frame.data[i] = i & 255;
    uint32_t now = 100;
    const auto run = [&](UiCommands& profile) {
        for (unsigned i = 0; i < 4000; ++i) {
            profile.poll(transport,now,true);
            profile.finish(transport,now,frame.data,true);
            ++now;
        }
    };

    const auto pump = [&] { run(commands); };
    const auto checkFrame = [&](std::string_view wire, size_t chunk_limit) {
        const auto header_end = wire.find('\n');
        assert(header_end != wire.npos);
        assert(wire.substr(0,header_end).find(R"("format":"chunk_u16le;frame")") != wire.npos);
        constexpr auto frame_bytes = 240 * 135 * config::UiColorDepth / 8;
        size_t offset = header_end + 1;
        for (size_t sent = 0; sent < frame_bytes;) {
            const auto expected = std::min(chunk_limit,frame_bytes-sent);
            assert(offset + 2 + expected <= wire.size());
            const auto size = static_cast<uint8_t>(wire[offset]) |
                (static_cast<uint8_t>(wire[offset+1]) << 8);
            assert(static_cast<size_t>(size) == expected);
            assert(std::memcmp(wire.data()+offset+2,frame.data+sent,expected) == 0);
            sent += expected;
            offset += 2 + expected;
        }
        assert(wire.substr(offset,2) == std::string_view("\0\0",2));
        assert(wire.substr(offset+2) == R"({"jsonrpc":"2.0","id":null,"result":{"ok":true}})" "\n");
    };

    transport.input = "/sys.";
    commands.poll(transport,now,true);
    assert(transport.output.empty());
    transport.input = "info\r\n";
    pump();
    assert(transport.output.find(R"("mode":"gps_logger")") != std::string::npos);
    transport.output.clear();

    transport.input = "/key right\n";
    const auto key = commands.poll(transport,now,true);
    assert(key.kind == SerialUiInput::Kind::Key && key.key == UiKey::Right);
    assert(commands.waitingForKey());
    commands.finish(transport,now,frame.data,false);
    assert(transport.output.empty());
    pump();
    assert(transport.output == "{\"jsonrpc\":\"2.0\",\"id\":null,\"result\":{\"ok\":true}}\n");
    transport.output.clear();

    transport.input = "/key ctrl-c\n";
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::Screenshot);
    pump();
    transport.output.clear();

    transport.input = "/ss\n";
    commands.poll(transport,now,true);
    assert(commands.holdingFrame() && !commands.startingBinaryTransfer());
    transport.automatic_wake = false;
    for (unsigned i = 0; commands.sending() && i < 400; ++i) {
        transport.write_budget = 63;
        transport.tx_ready = true;
        commands.finish(transport,now++,frame.data,true);
    }
    transport.automatic_wake = true;
    transport.write_budget = SIZE_MAX;
    assert(!commands.sending() && !commands.holdingFrame());
    const auto first = transport.output;
    checkFrame(first,4096);
    transport.output.clear();
    transport.input = "/ss\n";
    pump();
    assert(first == transport.output);
    std::ofstream(argv[1],std::ios::binary).write(first.data(),first.size());

    transport.output.clear();
    transport.input = "/ss\n";
    commands.poll(transport,now,true);
    transport.write_budget = 512; // Leave the first frame chunk in progress.
    commands.finish(transport,now,frame.data,true);
    assert(commands.holdingFrame() && !transport.output.empty());
    transport.stalled = true;
    now += 2000;
    commands.finish(transport,now,frame.data,true);
    assert(!transport.current && !commands.holdingFrame());
    transport.stalled = false;
    transport.write_budget = SIZE_MAX;
    transport.current = 2;
    transport.output.clear();
    transport.input = "/sys.info\n";
    pump();
    assert(transport.output.find(R"("mode":"gps_logger")") != std::string::npos);
    assert(transport.output.front() == '{');
    const std::string apply = R"({"jsonrpc":"2.0","id":"install","method":"dataset.apply","params":{"dataset":{"id":"jp-n03-y2026-1","wordbook":"ja"}}})" "\n";
    const auto receiveApply = [&] {
        transport.input = apply;
        assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
        const auto request = commands.poll(transport,now,true);
        assert(request.kind == SerialUiInput::Kind::DatasetApply);
        assert(request.dataset.id.view() == "jp-n03-y2026-1" && request.dataset.wordbook == "ja");
    };

    transport.output.clear();
    receiveApply();
    transport.input = "/sys.info\n";
    now += 35000; // An index build does not use the response-writing timeout.
    commands.finish(transport,now,frame.data,true);
    assert(transport.current == 2 && transport.output.empty());
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    assert(transport.input == "/sys.info\n");
    transport.input.clear();
    commands.completeDataset(DatasetError::None,now);
    pump();
    assert(transport.output == "{\"jsonrpc\":\"2.0\",\"id\":\"install\",\"result\":{\"ok\":true}}\n");
    transport.output.clear();

    receiveApply();
    transport.current = 3;
    commands.completeDataset(DatasetError::None,now);
    transport.input = "/sys.info\n";
    pump();
    assert(transport.output.find(R"("capabilities":["ui_key","ui_capture","dataset_apply","files_read","files_write"])") != std::string::npos);
    assert(transport.output.find("install") == std::string::npos);
    transport.output.clear();

    receiveApply();
    commands.completeDataset(DatasetError::Busy,now);
    pump();
    assert(transport.output == "{\"jsonrpc\":\"2.0\",\"id\":\"install\",\"error\":{\"code\":-32012,\"message\":\"Busy\"}}\n");
    transport.output.clear();

    const auto requestAtLength = [&](size_t length) {
        transport.input = apply.substr(0, apply.size() - 1);
        transport.input.resize(length,' ');
        transport.input += "\r\n";
        SerialUiInput input{};
        while (!transport.input.empty()) input = commands.poll(transport,now,true);
        return input;
    };
    static_assert(UiCommands::MaxLineBytes == 512);
    assert(requestAtLength(512).kind == SerialUiInput::Kind::DatasetApply);
    commands.completeDataset(DatasetError::None,now);
    pump();
    assert(transport.output.find(R"("ok":true)") != std::string::npos);
    transport.output.clear();

    assert(requestAtLength(513).kind == SerialUiInput::Kind::None);
    pump();
    assert(transport.output.find(R"("code":-32600)") != std::string::npos);
    transport.output.clear();

    transport.input = apply;
    transport.input.replace(transport.input.find("jp-n03-y2026-1"),14,"../bad");
    pump();
    assert(transport.output.find(R"("code":-32602)") != std::string::npos);
    const std::string list = R"({"jsonrpc":"2.0","id":9,"method":"fs.list","params":{"directory":"/geoputer/logs","cursor":30}})" "\n";
    const std::string read = R"({"jsonrpc":"2.0","id":10,"method":"fs.read","params":{"directory":"/geoputer/logs","index":30,"offset":2,"length":4096}})" "\n";
    const auto acceptFile = [&](const std::string& line) {
        transport.output.clear();
        transport.input = line;
        SerialUiInput input{};
        while (!transport.input.empty()) input = commands.poll(transport,now,true);
        assert(input.kind == SerialUiInput::Kind::File && !commands.sending());
        assert(output.tryAcquire());
        output.release();
        return input.file;
    };
    assert(acceptFile(list).list);
    CdcFileReply file(true);
    file.size = 1;
    file.next = 31;
    file.log_list = true;
    file.list.entries[0].index = 30;
    file.list.entries[0].version = 0x000000070123abcdULL;
    file.list.entries[0].directory = false;
    file.list.entries[0].size = 7;
    std::strcpy(file.list.entries[0].name,"record.gps.dat");
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(!commands.holdingFile());
    assert(transport.output == R"({"jsonrpc":"2.0","id":9,"result":{"entries":[{"name":"record.gps.dat","index":30,"directory":false,"bytes":7,"id":"/geoputer/logs/record.gps.dat","version":"000000070123abcd"}],"cursor":31}})" "\n");

    const auto file_request = acceptFile(read);
    assert(!file_request.list && file_request.path == "/geoputer/logs" && file_request.index == 30);
    assert(file_request.offset == 2 && file_request.length == CdcFileRange);
    file = CdcFileReply{};
    file.size = CdcFileRange;
    file.total = CdcFileRange;
    file.eof = true;
    for (unsigned i = 0; i < file.size; ++i) file.data.bytes[i] = i & 255;
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(!commands.holdingFile());
    auto position = transport.output.find('\n') + 1;
    assert(transport.output.substr(0,position).find(R"("format":"chunk_u16le;file")") != std::string::npos);
    assert(transport.output.compare(position,2,std::string("\0\x10",2)) == 0);
    position += 2;
    assert(transport.output.compare(position,CdcFileRange,reinterpret_cast<const char*>(file.data.bytes),CdcFileRange) == 0);
    position += CdcFileRange;
    assert(transport.output.compare(position,2,std::string("\0\0",2)) == 0);
    assert(transport.output.substr(position+2) == R"({"jsonrpc":"2.0","id":10,"result":{"bytes":4096,"eof":true}})" "\n");

    auto multi_read = read;
    multi_read.replace(multi_read.find("4096"),4,"4294967295");
    assert(acceptFile(multi_read).length == UINT32_MAX);
    file.total = CdcFileRange + 3;
    file.eof = true;
    commands.completeFile({&file,CdcFileError::None},now);
    transport.track_source = true;
    commands.finish(transport,now,frame.data,true);
    transport.track_source = false;
    assert(commands.needsFileChunk() && commands.holdingFile() && !output.tryAcquire());
    assert(transport.pending_source >= file.data.bytes && transport.pending_source < file.data.bytes+CdcFileRange);
    assert(!commands.canPrepareFileRefill(transport));
    assert(!commands.prepareFileRefill(transport).session); // The mutating API must also reject compaction.
    transport.pending_source = nullptr;
    assert(commands.canPrepareFileRefill(transport));
    position = transport.output.find('\n') + 1;
    assert(transport.output.substr(0,position).find(R"("bytes":4099)") != std::string::npos);
    assert(transport.output.compare(position,2,std::string("\0\x10",2)) == 0);
    position += 2;
    const std::string first_chunk(reinterpret_cast<char*>(file.data.bytes),CdcFileRange);
    const auto refill = commands.prepareFileRefill(transport);
    assert(refill.session == transport.current);
    assert(refill.offset <= CdcFileBufferBytes - CdcFileRange);
    assert(refill.offset > 0 && transport.output.size() + refill.offset == position+CdcFileRange);
    commands.fileRefillQueued();
    // USB can use all remaining bytes while the refill is still pending.
    commands.finish(transport,now,frame.data,true);
    assert(transport.output.size() == position+CdcFileRange);
    assert(transport.output.compare(position,CdcFileRange,first_chunk) == 0);
    std::memcpy(file.data.bytes+refill.offset,"end",3);
    commands.completeFileChunk({3,CdcFileError::None});
    pump();
    position += CdcFileRange;
    assert(!commands.holdingFile());
    assert(transport.output.compare(position,7,std::string("\x03\0" "end\0\0",7)) == 0);
    assert(transport.output.substr(position+7) == R"({"jsonrpc":"2.0","id":10,"result":{"bytes":4099,"eof":true}})" "\n");

    acceptFile(multi_read);
    file.size = CdcFileRange;
    commands.completeFile({&file,CdcFileError::None},now);
    commands.finish(transport,now,frame.data,true);
    assert(commands.needsFileChunk());
    const auto partial_size = transport.output.size();
    assert(commands.prepareFileRefill(transport).session == transport.current);
    commands.fileRefillQueued();
    commands.completeFileChunk({0,CdcFileError::Io});
    commands.finish(transport,now,frame.data,true);
    assert(!transport.current && !commands.holdingFile() && transport.output.size() == partial_size);
    transport.current = 1;
    file.total = CdcFileRange;

    acceptFile(read);
    commands.completeFile({&file,CdcFileError::None},now);
    transport.automatic_wake = false;
    transport.write_budget = 80;
    commands.finish(transport,now,frame.data,true);
    assert(commands.holdingFile() && !output.tryAcquire());
    assert(transport.output.size() == 80); // One wake fills all the space available.
    transport.write_budget = SIZE_MAX;
    commands.finish(transport,now+10,frame.data,true);
    assert(transport.output.size() == 80); // Time or unrelated App activity cannot retry a blocked write.
    transport.tx_ready = true;
    transport.pending_tx = 1;
    commands.finish(transport,now+2001,frame.data,true);
    assert(!commands.holdingFile() && commands.sendingFileRange() && !output.tryAcquire());
    assert(transport.output.find(R"("bytes":4096,"eof":true)") != std::string::npos);
    transport.pending_tx = 0;
    transport.tx_ready = true;
    commands.finish(transport,now+2002,frame.data,true);
    assert(!commands.sendingFileRange());
    now += 2002;

    acceptFile(read);
    commands.completeFile({&file,CdcFileError::None},now);
    transport.pending_tx = 1;
    commands.finish(transport,now,frame.data,true);
    assert(!commands.holdingFile() && commands.sendingFileRange());
    commands.finish(transport,now+29999,frame.data,true);
    assert(commands.sendingFileRange() && transport.current);
    commands.finish(transport,now+30000,frame.data,true);
    assert(!commands.sendingFileRange() && !transport.current);
    now += 30000;
    transport.current = 2;
    transport.pending_tx = 0;

    acceptFile(read);
    commands.completeFile({&file,CdcFileError::None},now);
    transport.write_budget = 80;
    commands.finish(transport,now,frame.data,true);
    assert(commands.holdingFile() && !output.tryAcquire());
    transport.current = 0;
    commands.finish(transport,now,frame.data,true);
    assert(!commands.holdingFile() && output.tryAcquire());
    transport.write_budget = SIZE_MAX;
    transport.automatic_wake = true;
    output.release();
    transport.current = 3;

    acceptFile(read);
    commands.completeFile({nullptr,CdcFileError::Active},now);
    pump();
    assert(transport.output.find(R"("message":"active_file")") != std::string::npos);
    const auto uploadLine = [](unsigned total) {
        return R"({"jsonrpc":"2.0","id":11,"method":"fs.write","params":{"path":"/geoputer/dataset/staging/sample.bin","total":)" +
            std::to_string(total) + R"(,"binary":{"mode":"single","format":"chunk_u16le;file"}}})" "\n";
    };
    CdcFileReply upload;
    const auto startUpload = [&](unsigned size, bool can_cancel = false) {
        transport.output.clear();
        transport.input = uploadLine(size);
        if (can_cancel) {
            const auto where = transport.input.find("chunk_u16le;file");
            transport.input.replace(where,std::strlen("chunk_u16le;file"),CdcUploadCancelFormat);
        }
        SerialUiInput input{};
        while (!transport.input.empty()) input = commands.poll(transport,now,true);
        assert(input.kind == SerialUiInput::Kind::UploadBegin &&
               input.upload.path == "/geoputer/dataset/staging/sample.bin" && input.upload.total == size);
        commands.completeUploadBegin({&upload,CdcFileError::None},now);
        for (unsigned i=0;i<100 && !commands.receivingFile();++i) {
            commands.poll(transport,now,true);
            commands.finish(transport,now,frame.data,true);
        }
        assert(commands.receivingFile() && commands.holdingFile());
        assert(transport.output == R"({"jsonrpc":"2.0","id":11,"params":{"ready":true}})" "\n");
    };
    const unsigned uploadSize = 2 * CdcFileRange + 5;
    std::string expected(uploadSize,'\0');
    for (size_t i=0;i<expected.size();++i) expected[i] = char(i % 251);
    startUpload(uploadSize);
    const auto firstLength = static_cast<uint16_t>(CdcFileRange + 25);
    // Split both the two-byte header and the payload across calls. The
    // first wire chunk straddles the boundary between two SD writes.
    transport.input = static_cast<char>(firstLength);
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    transport.input = static_cast<char>(firstLength >> 8);
    transport.input += expected.substr(0,firstLength);
    std::string stored;
    const auto acceptPieces = [&] {
        while (!transport.input.empty() && commands.receivingFile()) {
            const auto part = commands.poll(transport,now,true);
            if (part.kind == SerialUiInput::Kind::None) continue;
            assert(part.kind == SerialUiInput::Kind::UploadWrite);
            stored.append(reinterpret_cast<const char*>(upload.data.bytes) + (part.upload_piece.second ? CdcFileRange : 0),part.upload_piece.size);
            commands.completeUploadWrite(CdcFileError::None,part.upload_piece.final,now);
            if (part.upload_piece.final) break;
        }
    };
    acceptPieces();
    assert(stored.size() == CdcFileRange && commands.receivingFile());
    const auto secondLength = uploadSize - firstLength;
    transport.input += static_cast<char>(secondLength);
    transport.input += static_cast<char>(secondLength >> 8);
    transport.input += expected.substr(firstLength);
    acceptPieces();
    assert(stored.size() == 2 * CdcFileRange && commands.receivingFile());
    transport.input += std::string("\0\0",2);
    acceptPieces();
    pump();
    assert(stored == expected && !commands.holdingFile());
    assert(transport.output.find(R"("result":{"offset":8197,"complete":true})") != std::string::npos);

    // Receive a second page before Storage completes the first. A failed
    // first write must suppress the second write and any successful commit.
    startUpload(2 * CdcFileRange);
    transport.input = std::string("\0\x20",2) + expected.substr(0,2*CdcFileRange) + std::string(2,'\0');
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    const auto queuedPage = commands.poll(transport,now,true);
    assert(queuedPage.kind == SerialUiInput::Kind::UploadWrite && !queuedPage.upload_piece.second);
    commands.uploadQueued();
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    assert(commands.uploadBlocked() && transport.input.size() == 2);
    assert(!std::memcmp(upload.data.bytes,expected.data(),2*CdcFileRange));
    commands.completeFileChunk({0,CdcFileError::Io});
    assert(commands.uploadReady());
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    pump();
    assert(!commands.holdingFile() && transport.output.find("error") != std::string::npos);

    startUpload(3);
    transport.input = std::string("\x04\0" "data\0\0",8);
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    pump();
    assert(transport.input.empty() && !commands.holdingFile());
    assert(transport.output.find(R"("message":"invalid_range")") != std::string::npos);

    startUpload(0);
    transport.input = std::string("\0\0",2);
    const auto emptyUpload = commands.poll(transport,now,true);
    assert(emptyUpload.kind == SerialUiInput::Kind::UploadWrite && emptyUpload.upload_piece.final && !emptyUpload.upload_piece.size);
    commands.completeUploadWrite(CdcFileError::None,true,now);
    pump();
    assert(transport.output.find(R"("result":{"offset":0,"complete":true})") != std::string::npos);

    startUpload(UINT16_MAX);
    transport.input = std::string("\xff\xff",2) + std::string(CdcFileRange,'x');
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None); // First 4 KiB include the header.
    const auto legacyChunk = commands.poll(transport,now,true);
    assert(legacyChunk.kind == SerialUiInput::Kind::UploadWrite && legacyChunk.upload_piece.size == CdcFileRange);
    transport.current = 0;
    commands.poll(transport,now,true);
    assert(!commands.holdingFile());
    transport.current = 9;

    startUpload(2,true);
    transport.input = std::string("\x02\0\xff\xff",4);
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    assert(commands.receivingFile()); // The body contains the marker bytes. Only the next header may cancel.
    transport.input = std::string("\xff",1);
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    transport.input = std::string("\xff",1) + R"({"jsonrpc":"2.0","id":12,"method":"fs.cancel"})" "\n";
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::UploadCancel);
    commands.completeUploadCancel(CdcFileError::None,now);
    pump();
    assert(transport.current == 9 && !commands.holdingFile() && !commands.receivingFile());
    const auto cancelled = transport.output.find(R"("id":11,"error":{"code":-32010,"message":"cancelled","data":{"reason":"cancelled"}})");
    const auto cancel_reply = transport.output.find(R"("id":12,"result":{"ok":true})");
    assert(cancelled != std::string::npos && cancel_reply != std::string::npos && cancelled < cancel_reply);

    const auto mutate = [&](std::string_view method, std::string_view params) {
        transport.output.clear();
        transport.input = R"({"jsonrpc":"2.0","id":14,"method":")";
        transport.input.append(method);
        transport.input += R"(","params":)";
        transport.input.append(params);
        transport.input += "}\n";
        SerialUiInput input{};
        while (!transport.input.empty()) input = commands.poll(transport,now,true);
        return input;
    };
    auto mutation = mutate("fs.mkdir",R"({"path":"/geoputer/dataset/test/"})");
    assert(mutation.kind == SerialUiInput::Kind::Mutation && mutation.mutation.change == DatasetFileChange::Mkdir &&
           mutation.mutation.path == "/geoputer/dataset/test" && mutation.mutation.session == transport.current);
    commands.completeMutation(CdcFileError::None,now);
    pump();
    assert(transport.output == R"({"jsonrpc":"2.0","id":14,"result":{"ok":true}})" "\n");
    mutation = mutate("fs.move",R"({"path":"/geoputer/dataset/test","to":"/geoputer/dataset/test2"})");
    assert(mutation.kind == SerialUiInput::Kind::Mutation && mutation.mutation.change == DatasetFileChange::Move &&
           mutation.mutation.target == "/geoputer/dataset/test2");
    commands.completeMutation(CdcFileError::None,now);
    pump();
    mutation = mutate("fs.remove",R"({"path":"/geoputer/logs"})");
    assert(mutation.kind == SerialUiInput::Kind::Mutation && mutation.mutation.change == DatasetFileChange::Remove);
    commands.completeMutation(CdcFileError::ReadOnly,now);
    pump();
    assert(transport.output.find(R"("reason":"read_only")") != std::string::npos);
    assert(mutate("fs.move",R"({"path":"/geoputer/dataset/test"})").kind == SerialUiInput::Kind::None);
    pump();
    assert(transport.output.find(R"("code":-32602)") != std::string::npos);
    assert(mutate("fs.cancel",R"({"path":"/geoputer/dataset/test"})").kind == SerialUiInput::Kind::None);
    pump();
    assert(transport.output.find(R"("code":-32602)") != std::string::npos);

    startUpload(4);
    transport.input = std::string("\x04\0" "data",6);
    assert(commands.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    commands.poll(transport,now+15000,true);
    assert(!transport.current && !commands.holdingFile());
    now += 15000;

    transport.current = 4;
    const auto getReference = [&](const std::string& command) {
        transport.output.clear();
        transport.input = command;
        SerialUiInput input{};
        while (!transport.input.empty()) input = commands.poll(transport,now,true);
        assert(input.kind == SerialUiInput::Kind::Reference);
        return input.reference;
    };
    transport.output.clear();
    transport.input = R"({"jsonrpc":"2.0","id":20,"method":"sys.info"})" "\n";
    pump();
    assert(transport.output.find(R"("live_get","logger_read","geo_dataset")") != std::string::npos);
    assert(transport.output.find(R"("files_manage","files_cancel")") != std::string::npos);
    assert(transport.output.find(R"("request":512,"entries":8,"range":4294967295,"segment":4096,"upload":2147483647)") != std::string::npos);
    assert(transport.output.find("interval") == std::string::npos); // No subscription capability yet.

    CdcReferenceSnapshot snapshot{};
    snapshot.settings = {1000,5000,540,true};
    assert(getReference(R"({"jsonrpc":"2.0","id":21,"method":"cfg.get","params":{}})" "\n").kind == CdcReference::Config);
    commands.completeReference(snapshot,now);
    pump();
    assert(transport.output == R"({"jsonrpc":"2.0","id":21,"result":{"values":{"logging":1000,"flush":5000,"sync":"gps","timezone":540}}})" "\n");

    snapshot.revision = 42;
    snapshot.live.gps.reception = GpsReception::Fix;
    snapshot.live.gps.fix.valid = true;
    snapshot.live.gps.fix.latitude = 35.68;
    snapshot.live.gps.sample_seq = 7;
    snapshot.live.battery = {81,true,true};
    snapshot.live.log.card = CardState::Mounted;
    snapshot.live.utc_offset_hours = 9;
    assert(getReference(R"({"jsonrpc":"2.0","id":22,"method":"live.get","params":{"topics":["gps","system"]}})" "\n").topics == (GpsTopic|SystemTopic));
    commands.completeReference(snapshot,now);
    transport.automatic_wake = false;
    transport.write_budget = 12;
    commands.poll(transport,now,true);
    commands.finish(transport,now,frame.data,true);
    assert(transport.output.size() == 12 && !output.tryAcquire());
    transport.write_budget = SIZE_MAX;
    commands.finish(transport,now+10,frame.data,true);
    assert(transport.output.size() == 12 && commands.txWait(now+10,false) > 1000);
    transport.tx_ready = true;
    assert(commands.txWait(now+10,true) == 0);
    commands.finish(transport,now+10,frame.data,true);
    assert(!commands.sending());
    transport.automatic_wake = true;
    pump();
    assert(transport.output.find(R"("revision":42,"state":{"gps":{"fix":true,"sequence":7)") != std::string::npos);
    assert(transport.output.find(R"("lat":356800000)") != std::string::npos);
    assert(transport.output.find(R"("mode":"gps_logger","clock":0,"timezone":540,"sd":"mounted","battery":81,"charging":true,"dataset":null)") != std::string::npos);
    assert(transport.output.find(R"("logger":)") == std::string::npos);

    // Driver contention has no TX completion to wait for. Retry the final
    // flush without sending another copy of the JSON line.
    assert(getReference("/log.get\n").topics == LoggerTopic);
    commands.completeReference(snapshot,now);
    transport.automatic_wake = false;
    transport.pending_tx = UINT16_MAX;
    commands.finish(transport,now,frame.data,true);
    const auto written = transport.output;
    assert(written.back() == '\n' && commands.sending() && commands.txWait(now,false) == 1);
    transport.pending_tx = 0;
    commands.finish(transport,now+1,frame.data,true);
    assert(!commands.sending() && transport.output == written);
    transport.automatic_wake = true;

    assert(getReference("/log.get\n").topics == LoggerTopic);
    commands.completeReference(snapshot,now);
    pump();
    assert(transport.output.find(R"("state":{"logger":{"state":"stopped")") != std::string::npos);
    assert(transport.output.find(R"("actions":[])") != std::string::npos);

    transport.output.clear();
    transport.input = R"({"jsonrpc":"2.0","id":23,"method":"live.get","params":{"topics":["place"]}})" "\n";
    pump();
    assert(transport.output.find(R"("code":-32602)") != std::string::npos);

    const std::string datasetRequest = R"({"jsonrpc":"2.0","id":24,"method":"geo.dataset"})" "\n";
    assert(getReference(datasetRequest).kind == CdcReference::Dataset);
    commands.completeDatasetReference({nullptr,CdcFileError::DatasetUnavailable},now);
    pump();
    assert(transport.output.find(R"("data":{"reason":"dataset_unavailable"})") != std::string::npos);
    assert(getReference(datasetRequest).kind == CdcReference::Dataset);
    new (&file.dataset) CdcDatasetReply{};
    file.dataset.id.assign("test-map");
    file.dataset.revision = 17;
    std::strcpy(file.dataset.title,"日本");
    std::strcpy(file.dataset.wordbook,"ja");
    std::strcpy(file.dataset.available.ids[0].data(),"ja");
    std::strcpy(file.dataset.available.ids[1].data(),"en");
    file.dataset.available.count = 2;
    commands.completeDatasetReference({&file,CdcFileError::None},now);
    pump();
    assert(!commands.holdingFile());
    assert(transport.output == R"({"jsonrpc":"2.0","id":24,"result":{"id":"test-map","rev":17,"wordbook":"ja","title":"日本","wordbooks":["ja","en"]}})" "\n");

    const auto detailRequest = [&](std::string_view method, std::string_view params) {
        transport.output.clear();
        transport.input = R"({"jsonrpc":"2.0","id":27,"method":")";
        transport.input.append(method);
        transport.input += R"(","params":)";
        transport.input.append(params);
        transport.input += "}\n";
        SerialUiInput input{};
        while (!transport.input.empty()) input = commands.poll(transport,now,true);
        return input;
    };
    constexpr auto infoParams = R"({"file":"/geoputer/logs/record.gps.dat","version":"000000070123abcd"})";
    auto detail = detailRequest("log.info",infoParams);
    assert(detail.kind == SerialUiInput::Kind::Detail && detail.detail.kind == CdcDetail::LogInfo);
    assert(detail.detail.input == "/geoputer/logs/record.gps.dat" && detail.detail.version == 0x70123abcdULL);
    file = CdcFileReply{};
    file.log_info = {1760000000000ULL,150,1};
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(transport.output.find(R"("format":1,"records":150,"started":1760000000000)") != std::string::npos);
    assert(detailRequest("log.info",R"({"file":"/geoputer/export/record.gps.dat","version":"000000070123abcd"})").kind == SerialUiInput::Kind::None);
    pump();
    assert(transport.output.find(R"("code":-32602)") != std::string::npos);
    assert(detailRequest("log.info",infoParams).detail.kind == CdcDetail::LogInfo);
    commands.completeFile({nullptr,CdcFileError::Stale},now);
    pump();
    assert(transport.output.find(R"("reason":"stale_state")") != std::string::npos);
    assert(detailRequest("log.point",R"({"file":"/geoputer/logs/record.gps.dat","version":"000000070123abcd","index":7})").detail.index == 7);
    std::memset(file.data.bytes,0,LogRecordBytes);
    logPut(file.data.bytes+8,uint32_t(-350000000),4);
    logPut(file.data.bytes+12,1400000000,4);
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(transport.output.find(R"("point":{"time":null,"lat":-350000000,"lon":1400000000)") != std::string::npos);
    assert(detailRequest("log.record",R"({"file":"/geoputer/logs/record.gps.dat","version":"000000070123abcd","index":7,"count":1})").detail.count == 1);
    file.total = file.size = LogRecordBytes;
    file.eof = true;
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(transport.output.find(R"("format":"chunk_u16le;record")") != std::string::npos);
    position = transport.output.find('\n')+1;
    assert(transport.output[position] == LogRecordBytes && transport.output[position+1] == 0);
    assert(transport.output.compare(position+2,LogRecordBytes,reinterpret_cast<char*>(file.data.bytes),LogRecordBytes) == 0);
    assert(transport.output.substr(position+LogRecordBytes+4) == R"({"jsonrpc":"2.0","id":27,"result":{"count":1,"eof":true}})" "\n");

    detail = detailRequest("geo.batch",R"({"points":[{"lon":1400000000,"lat":350000000},{"lat":0,"lon":0}]})");
    assert(detail.detail.kind == CdcDetail::Batch && detail.detail.count == 2);
    file = CdcFileReply{};
    new (&file.grid_info) CdcGridInfo{};
    file.grid_info.dataset.assign("test-map");
    file.grid_info.revision = 17;
    new (&file.places) CdcPlaces{};
    file.places.count = 2;
    std::strcpy(file.places.language,"ja");
    file.places.place.code = 7;
    file.places.place.depth = 2;
    constexpr char names[] = "千葉県\0習志野市";
    std::memcpy(file.places.place.text,names,sizeof(names));
    std::strcpy(file.places.place.lines[0],"千葉県");
    std::strcpy(file.places.place.lines[1],"習志野市");
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(commands.needsFileChunk() && commands.holdingFile() && !output.tryAcquire());
    assert(transport.output.find(R"("index":0,"place":{"status":"ok","sequence":null,"code":7,"names":["千葉県","習志野市"])") != std::string::npos);
    commands.fileRefillQueued();
    ++file.places.index;
    file.places.place = {};
    commands.completeFileChunk({0,CdcFileError::None});
    pump();
    assert(transport.output.find(R"("index":1,"place":{"status":"out_of_coverage","sequence":null,"code":0,"names":[])") != std::string::npos);
    assert(transport.output.find(R"("result":{"count":2,"wordbook":"ja"})") != std::string::npos && !commands.holdingFile());
    detail = detailRequest("geo.names",R"({"codes":[123,0],"dataset":{"id":"test-map","rev":17}})");
    assert(detail.detail.kind == CdcDetail::Names && detail.detail.dataset == "test-map" && detail.detail.revision == 17);
    file.places.index = 0;
    file.places.place.code = 123;
    file.places.place.missing = true;
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(transport.output.find(R"("status":"not_found")") != std::string::npos && commands.needsFileChunk());
    commands.fileRefillQueued();
    commands.completeFileChunk({0,CdcFileError::DatasetUnavailable});
    pump();
    assert(transport.current && !commands.holdingFile());
    assert(transport.output.find(R"("reason":"dataset_unavailable")") != std::string::npos);

    constexpr auto rectParams = R"({"lat":350000000,"lon":1400000000,"width":2,"height":2})";
    detail = detailRequest("geo.rect",rectParams);
    assert(detail.detail.kind == CdcDetail::Grid && detail.detail.rle && detail.detail.width == 2);
    new (&file.grid) CdcGridData;
    file.grid_info.width = file.grid_info.height = 2;
    file.rle = true;
    file.size = 6;
    file.eof = false;
    const char firstBand[] = "\x06\x00\x02\x00\x07\x00\x00\x00";
    std::memcpy(file.grid.bytes,firstBand+2,file.size);
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    const auto grid_refill = commands.prepareFileRefill(transport);
    assert(grid_refill.session == transport.current && grid_refill.offset == 0 && !output.tryAcquire());
    assert(transport.output.find(R"("format":"chunk_u16le;rle;grid")") != std::string::npos);
    position = transport.output.find('\n')+1;
    assert(transport.output.substr(position) == std::string(firstBand,sizeof(firstBand)-1));
    commands.fileRefillQueued();
    const char lastBand[] = "\x0c\x00\x01\x00\x08\x00\x00\x00\x01\x00\x09\x00\x00\x00\x00\x00";
    file.size = 12;
    file.eof = true;
    std::memcpy(file.grid.bytes,lastBand+2,file.size);
    commands.completeFileChunk({file.size,CdcFileError::None});
    pump();
    assert(transport.output.substr(position+sizeof(firstBand)-1) == std::string(lastBand,sizeof(lastBand)-1) +
        R"({"jsonrpc":"2.0","id":27,"result":{"cells":4}})" "\n");
    assert(detailRequest("geo.rect",R"({"lat":350000000,"lon":1400000000,"width":2,"height":2,"encoding":"raw"})").detail.rle == false);
    file.rle = false;
    file.size = 8;
    file.eof = false;
    logPut(file.grid.bytes,7,4);
    logPut(file.grid.bytes+4,9,4);
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(transport.output.find(R"("format":"chunk_u16le;grid")") != std::string::npos && commands.needsFileChunk());
    commands.fileRefillQueued();
    commands.completeFileChunk({0,CdcFileError::DatasetUnavailable});
    commands.finish(transport,now,frame.data,true);
    assert(!transport.current && !commands.holdingFile());
    assert(transport.output.find(R"("result":)") == std::string::npos);
    transport.current = 8;
    assert(detailRequest("geo.block",R"({"lat":0,"lon":0})").detail.kind == CdcDetail::Block);
    file.size = 0;
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(transport.output.find(R"("status":"out_of_coverage","dataset":{"id":"test-map","rev":17})") != std::string::npos);

    // BLE CDC supplies the same UI protocol and only the BLE capabilities.
    UiCommands ble(output, BootMode::BleRemote);
    transport.current = 4;
    transport.output.clear();
    transport.input = "/sys.info\n";
    run(ble);
    assert(transport.output.find(R"("mode":"ble_remote")") != std::string::npos);
    assert(transport.output.find("dataset_apply") == std::string::npos);
    transport.output.clear();
    transport.input = apply;
    run(ble);
    assert(transport.output == "{\"jsonrpc\":\"2.0\",\"id\":\"install\",\"error\":{\"code\":-32601,\"message\":\"Method not found\"}}\n");

    transport.output.clear();
    transport.input = list;
    run(ble);
    assert(transport.output.find(R"("code":-32601)") != std::string::npos);

    transport.output.clear();
    transport.input = "/key 0\n";
    const auto setting = ble.poll(transport,now,true);
    assert(setting.kind == SerialUiInput::Kind::Key && setting.key == UiKey::OpenSettings);
    run(ble);
    transport.output.clear();

    transport.input = "/ss\n";
    ble.poll(transport,now,true);
    assert(ble.holdingFrame() && !output.tryAcquire());
    for (unsigned i = 0; i < 10; ++i) {
        now += 1000;
        ble.finish(transport,now,frame.data,true);
        assert(ble.holdingFrame() && !output.tryAcquire());
    }
    run(ble);
    assert(!ble.holdingFrame() && output.tryAcquire());
    const auto ble_frame = transport.output;
    checkFrame(ble_frame,256);
    output.release();

    transport.output.clear();
    CommandJsonWriter::Cursor cursor{};
    output.start(now);
    const std::string_view message = "first line\n\"second\" \\ tail";
    while (!output.writeJson(transport, transport.current, now, cursor, [&](CommandJsonWriter& json) {
        json.object();
        json.field("text", message);
        json.end();
        json.newline();
    })) {}
    assert(transport.output == R"({"text":"first line\u000a\"second\" \\ tail"})" "\n");

    // Neither a raw USB disconnect nor a continuously slow host keeps the frame.
    transport.output.clear();
    transport.input = "/ss\n";
    ble.poll(transport,now,true);
    ble.finish(transport,now,frame.data,true);
    assert(ble.holdingFrame());
    transport.current = 0;
    ble.poll(transport,now,true);
    assert(!ble.holdingFrame());
    transport.current = 5;
    transport.input = "/ss\n";
    ble.poll(transport,now,true);
    for (unsigned elapsed=0; elapsed<=30000; elapsed+=1000)
        ble.finish(transport,now+elapsed,frame.data,true);
    assert(!transport.current && !ble.holdingFrame());
    // App waits for the UI grant while retaining the ordinary command deadline.
    UiCdcExchange ui;
    assert(!ui.ready());
    ui.markReady();
    assert(ui.ready());
    transport.current = 6;
    transport.output.clear();
    transport.input = "/ss\n";
    ble.poll(transport,now,true);
    ui.requestFrame();
    assert(ui.frame() == UiCdcExchange::Frame::Requested);
    ble.finish(transport,now,nullptr,true,false);
    assert(ble.holdingFrame() && transport.output.empty());
    bool granted = false;
    assert(ui.grantFrame(true,&granted) && granted && ui.frame() == UiCdcExchange::Frame::Borrowed);
    assert(ui.grantFrame(true,&granted) && !granted);
    run(ble);
    assert(!ble.holdingFrame() && transport.output == ble_frame);
    ui.returnFrame();
    assert(!ui.grantFrame(true));

    transport.input = "/ss\n";
    ble.poll(transport,now,true);
    ui.requestFrame();
    ble.finish(transport,now+2000,nullptr,true,false);
    assert(!ble.holdingFrame() && transport.current == 6);
    ui.returnFrame();
    assert(!ui.grantFrame(true)); // A late UI iteration cannot grant a cancelled loan.

    ui.postKey({SerialUiInput::Kind::Key,UiKey::OpenSettings});
    const auto abandoned = ui.takeKey();
    assert(abandoned.id && abandoned.key == UiKey::OpenSettings && !ui.keyReady());
    ui.cancelKey();
    ui.postKey({SerialUiInput::Kind::Key,UiKey::Down});
    const auto next = ui.takeKey();
    assert(!ui.completeKey(abandoned.id));
    assert(next.id != abandoned.id && next.key == UiKey::Down && !ui.keyReady());
    assert(ui.completeKey(next.id));
    assert(ui.keyReady());
    UiCommands wifi(output, BootMode::WifiManagement);
    transport.output.clear();
    transport.input = R"({"jsonrpc":"2.0","id":9,"method":"sys.info"})" "\n";
    run(wifi);
    assert(transport.output.find(R"("id":9)") != std::string::npos);
    assert(transport.output.find(R"("mode":"wifi_management")") != std::string::npos);
    assert(transport.output.find(R"("limits":{"request":512})") != std::string::npos);
    assert(transport.output.find(R"("files_read")") == std::string::npos);
    transport.output.clear();
    transport.input = list;
    run(wifi);
    assert(transport.output.find(R"("code":-32601)") != std::string::npos);
    transport.output.clear();
    transport.input = "/ss\n";
    run(wifi);
    checkFrame(transport.output,CdcFileRange);
    UiCommands usb(output, BootMode::UsbStorage);
    transport.output.clear();
    transport.input = "/sys.info\n";
    run(usb);
    assert(transport.output.find(R"("mode":"usb_storage")") != std::string::npos);
    assert(transport.output.find(R"("files_read")") == std::string::npos);
    transport.output.clear();
    transport.input = "/key ctrl-c\n";
    assert(usb.poll(transport,now,true).kind == SerialUiInput::Kind::None);
    run(usb);
    assert(transport.output.find(R"("error")") != std::string::npos);
    transport.output.clear();
    transport.input = "/ss\n";
    transport.track_source = true;
    run(usb);
    checkFrame(transport.output,CdcFileRange);
    assert(!transport.txSourcePending());
    std::puts("PASS: GPS/BLE/Wi-Fi/USB CDC profiles, debug notifications, frame isolation, disconnect and timeouts");
}
