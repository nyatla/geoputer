#include "task/ui/UiCommands.h"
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
    void close(Session id) override {
        if (id == current) current = 0;
    }
    Session current = 1;
    std::string input, output;
    bool stalled = false;
    bool automatic_wake = true, tx_ready = false;
    uint16_t pending_tx = 0;
    size_t write_budget = SIZE_MAX;
    bool takeTxReady() override { return automatic_wake || std::exchange(tx_ready,false); }
    uint16_t pendingTx(Session) override { return pending_tx; }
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
    assert(commands.holdingFrame());
    pump();
    assert(!commands.holdingFrame());
    const auto first = transport.output;
    assert(first.find(R"("format":"chunk_u16le;frame")") != std::string::npos);
    transport.output.clear();
    transport.input = "/ss\n";
    pump();
    assert(first == transport.output);
    std::ofstream(argv[1],std::ios::binary).write(first.data(),first.size());

    transport.output.clear();
    transport.input = "/ss\n";
    commands.poll(transport,now,true);
    commands.finish(transport,now,frame.data,true);
    assert(commands.holdingFrame() && !transport.output.empty());
    transport.stalled = true;
    now += 2000;
    commands.finish(transport,now,frame.data,true);
    assert(!transport.current && !commands.holdingFrame());
    transport.stalled = false;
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
    commands.completeDataset(DatasetError::None);
    pump();
    assert(transport.output == "{\"jsonrpc\":\"2.0\",\"id\":\"install\",\"result\":{\"ok\":true}}\n");
    transport.output.clear();

    receiveApply();
    transport.current = 3;
    commands.completeDataset(DatasetError::None);
    transport.input = "/sys.info\n";
    pump();
    assert(transport.output.find(R"("capabilities":["ui_key","ui_capture","dataset_apply","files_read"])") != std::string::npos);
    assert(transport.output.find("install") == std::string::npos);
    transport.output.clear();

    receiveApply();
    commands.completeDataset(DatasetError::Busy);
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
    commands.completeDataset(DatasetError::None);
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
    file.list.entries[0].index = 30;
    file.list.entries[0].directory = false;
    file.list.entries[0].size = 7;
    std::strcpy(file.list.entries[0].name,"record.gps.dat");
    commands.completeFile({&file,CdcFileError::None},now);
    pump();
    assert(!commands.holdingFile());
    assert(transport.output == R"({"jsonrpc":"2.0","id":9,"result":{"entries":[{"name":"record.gps.dat","index":30,"directory":false,"bytes":7}],"cursor":31}})" "\n");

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
    commands.finish(transport,now,frame.data,true);
    assert(commands.needsFileChunk() && commands.holdingFile() && !output.tryAcquire());
    position = transport.output.find('\n') + 1;
    assert(transport.output.substr(0,position).find(R"("bytes":4099)") != std::string::npos);
    assert(transport.output.compare(position,2,std::string("\0\x10",2)) == 0);
    position += 2;
    const std::string first_chunk(reinterpret_cast<char*>(file.data.bytes),CdcFileRange);
    const auto refill = commands.prepareFileRefill();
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
    commands.prepareFileRefill();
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
    assert(!ble.holdingFrame() && transport.output == first && output.tryAcquire());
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
    assert(ui.grantFrame(true) && ui.frame() == UiCdcExchange::Frame::Borrowed);
    run(ble);
    assert(!ble.holdingFrame() && transport.output == first);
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
    ui.completeKey(abandoned.id);
    assert(next.id != abandoned.id && next.key == UiKey::Down && !ui.keyReady());
    ui.completeKey(next.id);
    assert(ui.keyReady());
    std::puts("PASS: GPS/BLE CDC profiles, debug notifications, frame isolation, disconnect and timeouts");
}
