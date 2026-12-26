"""Check complete NUS wire messages through a fragmented, nonblocking test transport."""
import json
import re
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[1]
ble = root / "application/apps/ble"
flags = ["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-pedantic",
         "-fsanitize=undefined", "-fno-sanitize-recover=all"]
includes = ["-I", str(root / "tests/support"), "-I", str(root / "application")]
sources = [str(ble / "NusRequestParser.cpp"), str(ble / "NusRequests.cpp")]
with TemporaryDirectory(prefix="geoputer-nus-") as directory:
    output = Path(directory) / "test"
    subprocess.run([*flags, *includes, str(root / "tests/nus_requests_tests.cpp"), *sources, "-o", str(output)],
                   check=True, timeout=60)
    wire = subprocess.check_output([str(output)], text=True, timeout=10)
    link = Path(directory) / "link"
    subprocess.run([*flags, "-I", str(root / "tests/support/nus-link"), *includes,
                    str(root / "tests/nus_link_tests.cpp"), *sources, str(ble / "NusService.cpp"), "-o", str(link)],
                   check=True, timeout=60)
    subprocess.run([str(link)], check=True, timeout=10)

messages = {}
for line in wire.splitlines():
    if "\t" in line:
        label, line = line.split("\t", 1)
        messages[label] = []
    if line:
        messages[label].append(json.loads(line))

def check_keys(value):
    if isinstance(value, dict):
        for name, field in value.items():
            assert name == "jsonrpc" or re.fullmatch(r"[a-z]+", name), name
            check_keys(field)
    elif isinstance(value, list):
        for field in value:
            check_keys(field)


for frames in messages.values():
    check_keys(frames)

one = lambda label: messages[label][0]
assert one("info")["id"] is None
assert one("info")["result"]["capabilities"] == ["live", "settings_read"]
assert "ble" not in one("info")["result"]
assert one("large_mtu")["result"]["ble"] == {
    "mtu": 247, "payload": 244, "period": 30000, "latency": 0, "timeout": 4000, "txphy": 2, "rxphy": 1,
}
assert one("default_mtu")["result"]["ble"] == {
    "mtu": 23, "payload": 20, "period": 22500, "latency": 2, "timeout": 3000,
}
assert one("mtu_above_buffer")["result"]["ble"]["payload"] == 255
assert one("settings")["result"]["values"]["logging"] == 10000
assert one("settings")["result"]["values"]["sync"] == "manual"
assert one("state")["result"]["state"]["system"]["sd"] == "unknown"
assert one("state")["result"]["state"]["gps"]["lat"] is None
assert one("unsupported")["error"]["code"] == -32602
assert one("invalid_params")["error"]["code"] == -32602
assert one("invalid_json")["error"]["code"] == -32700
assert one("unknown")["error"]["code"] == -32601
assert one("removed_image")["error"]["code"] == -32601
assert one("old_parameter")["error"]["code"] == -32602
initial = one("subscribe")["result"]
assert initial["subscription"] == 1 and initial["interval"] == 1000
assert one("busy")["error"]["data"]["reason"] == "busy"
fix = one("first_fix")
assert fix["subscription"] == 1 and fix["event"] == "live.gps"
assert fix["data"]["revision"] > initial["revision"] and fix["data"]["gps"]["speed"] == 10000
assert not messages["clock_ticks"] and not messages["too_soon"]
system = one("system_changed")
assert system["event"] == "live.state" and system["data"]["system"]["battery"] == 64
assert one("periodic")["data"]["gps"]["timestamp"] == 1781654400123
reply, lost = messages["queued_and_loss"]
assert reply["id"] == "x" * 7900 and reply["result"]["state"]["gps"]["fix"]
assert lost["event"] == "live.gps" and lost["data"]["gps"]["lat"] is None
assert one("unsubscribe")["result"]["unsubscribed"] is True
assert one("unsub_twice")["result"]["unsubscribed"] is False
assert one("unsub_unknown")["error"]["data"]["reason"] == "invalid_params"
assert one("subscribe_again")["result"]["subscription"] == 2
assert not messages["disconnect"] and not messages["reconnect"] and not messages["oversize"]
assert not messages["waiting_for_lf"] and not messages["revoked_before_execute"]
assert one("log_unavailable")["error"]["data"]["reason"] == "unavailable"
assert "logger" in one("logger_capability")["result"]["capabilities"]
assert one("log_sub")["result"]["state"]["logger"]["state"] == "stopped"
for label, status in (("log_start","starting"),("log_pause","paused"),("log_resume","starting"),("log_stop","stopping")):
    reply, notice = messages[label]
    assert reply["result"]["session"] == 1
    assert notice["event"] == "live.state" and notice["data"]["logger"]["state"] == status
assert len(messages["log_repeated"]) == 1 and one("log_repeated")["result"]["accepted"]
assert one("log_stale")["error"]["data"]["reason"] == "stale_state"
assert one("log_busy")["error"]["data"]["reason"] == "busy"
assert one("log_closed")["result"]["state"]["logger"]["state"] == "stopped"
assert one("log_stale_restart")["error"]["data"]["reason"] == "stale_state"
print("PASS: NUS commands, state snapshots, single subscription, fragmentation, overflow and disconnect")

assert one("browse_capability")["result"]["major"] == 4 and one("browse_capability")["result"]["minor"] == 3
assert {"log_points", "log_records", "files_read"} <= set(one("browse_capability")["result"]["capabilities"])
assert one("browse_capability")["result"]["limits"]["entries"] == 3
assert one("invalid_limit")["error"]["data"]["reason"] == "invalid_params"
assert one("invalid_live_param")["error"]["code"] == -32602
assert one("not_public")["error"]["code"] == -32602
assert one("list_no_card")["error"]["data"]["reason"] == "unavailable"
assert not messages["list_pending"]
assert one("list_notify")["event"] == "live.gps"
listing = one("list_result")
assert listing["id"] == 21 and len(listing["result"]["files"]) == 3
a, b, c = listing["result"]["files"]
assert a["id"] == a["name"] and a["version"] == "0000022000000000"
assert a["records"] == 1 and a["readable"] and a["modified"] == 1781654402000
assert b["records"] == 1 and not b["readable"] and b["modified"] is None
assert c["records"] is None and listing["result"]["continuation"] == c["id"]
assert not messages["point_pending"]
point = one("point_result")
assert point["id"] == "point" and "index" not in point["result"]
assert point["result"]["point"] == {
    "time": 1781654402000, "lat": -125000000, "lon": 452500000,
    "altitude": -123456, "speed": 10000, "heading": None,
    "hdop": None, "satellites": None,
}
assert one("point_busy")["error"]["data"]["reason"] == "busy"
assert not messages["archive_disconnected"]
assert len(messages["archive_reconnected"]) == 1 and one("archive_reconnected")["id"] is None
print("PASS: asynchronous log browsing, pagination limits, point units and disconnect isolation")


assert {"geo_lookup", "geo_names", "reboot"} <= set(one("geo_info")["result"]["capabilities"])
assert one("geo_info")["result"]["limits"]["lookups"] == 16
assert one("geo_dataset")["result"]["title"] == '地域"A"'
assert one("geo_dataset")["result"]["wordbooks"] == ["ja", "en"]
assert one("geo_dataset")["result"]["wordbook"] == "ja"
assert (one("geo_dataset")["result"]["id"], one("geo_dataset")["result"]["rev"]) == ("test-map", 3)
for label in ("logger_unsupported", "rect_unsupported"):
    assert one(label)["error"]["code"] == -32010
    assert one(label)["error"]["data"]["reason"] == "unsupported"
assert one("bad_coordinates")["error"]["code"] == -32602
place = one("geo_lookup")["result"]["place"]
assert place["names"] == place["lines"] == ["千葉県", "習志野市"]
assert place["sequence"] is None and place["code"] == 25
assert place["dataset"] == {"id": "test-map", "rev": 3} and place["wordbook"] == "ja"
assert not messages["long_place_pending"]
large, following = messages["long_place_streamed"]
assert large["id"] == 41
assert large["result"]["place"]["names"] == [("\x01\"\\\n" * 256)[:1023]]
assert following["result"]["major"] == 4
assert one("geo_batch_first")["params"]["index"] == 0
assert one("geo_batch_first")["params"]["place"]["status"] == "out_of_coverage"
assert messages["geo_batch_last"][0]["params"]["index"] == 1
assert messages["geo_batch_last"][1]["result"] == {"count": 2, "wordbook": "ja"}
assert one("geo_batch_dictionary_changed")["error"]["data"]["reason"] == "stale_state"
place_item = {name: value for name, value in place.items() if name not in ("dataset", "wordbook")}
assert not messages["geo_names_pending"]
assert one("geo_names_first")["params"] == {"index": 0, "place": place_item}
zero = one("geo_names_zero")["params"]
assert zero["index"] == 1 and zero["place"]["code"] == 0 and zero["place"]["status"] == "out_of_coverage"
missing = one("geo_names_not_found")["params"]
assert missing["index"] == 2 and missing["place"]["code"] == 4294967295
assert missing["place"]["status"] == "not_found" and missing["place"]["names"] == [] and "lines" not in missing["place"]
last, done = messages["geo_names_done"]
assert last["params"] == {"index": 3, "place": place_item}
assert done["result"] == {"count": 4, "wordbook": "ja"}
for label in ("geo_names_bad_dataset", "geo_names_empty", "geo_names_bad_region", "geo_other_with_dataset"):
    assert one(label)["error"]["code"] == -32602
assert one("geo_names_limit")["error"]["data"]["reason"] == "limit_exceeded"
assert one("geo_names_stale")["error"]["data"]["reason"] == "stale_state"
assert one("geo_names_before_removal")["params"]["index"] == 0
assert one("geo_names_removed")["error"]["data"]["reason"] == "dataset_unavailable"
assert not messages["geo_names_selected"]
assert one("geo_names_selected_first")["params"]["place"] == place_item
assert messages["geo_names_selected_done"][-1]["result"] == {"count": 2, "wordbook": "ja"}
assert one("place_subscribe")["result"]["state"]["place"]["status"] == "pending"
assert one("place_notification")["event"] == "live.place"
assert one("place_notification")["data"]["place"]["sequence"] == 42
snapshot, removal = messages["state_and_place_lost"]
assert snapshot["id"] == 42
assert snapshot["result"]["state"]["system"]["sd"] == "mounted"
assert snapshot["result"]["state"]["place"]["status"] == "ok"
assert removal["data"]["place"]["reason"] == "dataset_unavailable"
assert one("geo_unavailable")["error"]["data"]["reason"] == "dataset_unavailable"
assert one("reboot_busy")["error"]["data"]["reason"] == "busy"
assert one("reboot_response")["result"] == {"accepted": True}
print("PASS: dataset, signed coordinates, ordered batch, live place, SD loss and reboot acknowledgement")


assert one("rect_caps")["result"]["map"]["rect"]["columns"] == 512
assert one("rect_limit")["error"]["data"]["reason"] == "limit_exceeded"
def split_binary(label):
    header, payload = bytes.fromhex(one(label)["hex"]).split(b"\n",1)
    return json.loads(header), payload

def chunks_and_final(payload):
    chunks = []
    while True:
        length = int.from_bytes(payload[:2],"little")
        payload = payload[2:]
        if not length:
            return chunks, json.loads(payload)
        chunks.append(payload[:length])
        payload = payload[length:]

assert not messages["rect_start"]
header, payload = split_binary("rect_wire")
grid = header["params"]["grid"]
assert (grid["width"], grid["height"], grid["dataset"]) == (512,133,{"id":"test-map","rev":3})
assert set(header["params"]) == {"index","grid","binary"}
assert header["params"]["binary"] == {"mode":"single","format":"chunk_u16le;rle;grid"}
chunks, final = chunks_and_final(payload)
assert b"".join(chunks) == bytes.fromhex("ff ff 07 00 00 00 01 08 07 00 00 00 00 02 0a 00 00 00")
assert final["result"] == {"cells":512*133}
print("PASS: one geo.rect binary, RLE across bands and maximum run length")
assert not messages["rect_disconnect_pending"] and not messages["rect_disconnected"]
assert "geo_rect" in one("rect_connect_while_draining")["result"]["capabilities"]
print("PASS: rectangle session cancellation, reconnection with pending Storage loan and stale reply isolation")

assert not messages["rect_mtu_255_start"]
header, payload = split_binary("rect_mtu_255_wire")
assert header["params"]["grid"]["width"] == 64
assert header["params"]["binary"] == {"mode":"single"}
chunks, final = chunks_and_final(payload)
assert [len(chunk) for chunk in chunks] == [252,4]
assert b"".join(chunks) == (7).to_bytes(4,"little") * 64
assert final["result"] == {"cells":64}
assert not messages["rect_cut_pending"]
header, payload = split_binary("rect_cut_wire")
assert header["id"] == 48 and not payload
assert one("rect_reconnect")["result"]["major"] == 4
print("PASS: 255-byte TX buffer, raw framing and SD failure during rectangle")

assert "geo_block" in one("rect_caps")["result"]["capabilities"]
assert one("rect_caps")["result"]["map"]["block"]["maximum"] == 4294967295
assert not messages["export_pending"]
exported = one("export_listing")["result"]
assert exported["continuation"] == "track.gpx"
assert len(exported["files"]) == 1
entry = exported["files"][0]
assert entry["name"] == "track.gpx" and entry["id"] == "export/track.gpx" and "records" not in entry

assert not messages["file_pending"]
header, payload = split_binary("file_wire")
assert header == {"id": 50, "params": {"index": 0, "binary": {"mode": "single"}}}
chunks, final = chunks_and_final(payload)
assert chunks == [bytes([10])*8192, bytes([35])*8190]
assert final["id"] == 50 and final["result"] == {"bytes": 16382, "eof": True}
assert one("file_eof")["result"] == {"bytes": 0, "eof": True}
assert one("file_error")["error"]["data"]["reason"] == "stale_state"
assert one("file_path_refused")["error"]["code"] == -32602

header, payload = split_binary("block_wire")
assert header["id"] == 52 and header["params"]["block"] == {"chunk": 13, "number": 9, "square": 128}
grid = header["params"]["grid"]
assert (grid["width"],grid["height"],grid["west"],grid["north"]) == (512,1024,-1700,1100)
chunks, final = chunks_and_final(payload)
assert chunks == [bytes([0x88])*12]
assert final["result"] == {"status": "ok", "bytes": 12, "dataset": {"id": "test-map", "rev": 3}}
assert one("block_outside")["result"]["status"] == "out_of_coverage"
assert one("block_overlap")["error"]["data"]["reason"] == "unsupported"
assert split_binary("file_cut_off")[1] == (8192).to_bytes(2,"little") + bytes([10])*8192
assert one("file_reconnect")["result"]["major"] == 4
print("PASS: export list, multipart file range, GLC block and mid-stream disconnect")

assert not messages["geo_names_old_pending"]
assert not messages["geo_names_resume_wait"] and not messages["geo_names_old_completion"]
item, complete, next_request = messages["geo_names_reconnected"]
assert item["params"] == {"index": 0, "place": place_item}
assert complete["id"] == 61 and complete["result"]["count"] == 1
assert next_request["id"] is None and next_request["result"]["minor"] == 3
print("PASS: Wordbook lookup by region, batch order, stale map, missing region and reconnect")

assert not messages["log_info_pending"] and not messages["log_record_pending"]
assert one("log_info")["result"] == {"format": 1, "records": 262, "started": 1781654400123}
assert one("log_info_unknown")["result"]["started"] is None
for label in ("log_info_invalid", "log_record_invalid"):
    assert one(label)["error"]["code"] == -32602
header, payload = split_binary("log_record_wire")
assert header == {"id": 71, "params": {"index": 0, "binary": {"mode": "single"}}}
chunks, final = chunks_and_final(payload)
assert chunks == [bytes([0x17])*8192, bytes([0x37])*96]
assert final["id"] == 71 and final["result"] == {"count": 259, "eof": True}
assert one("log_record_eof")["result"] == {"count": 0, "eof": True}
assert one("log_record_range")["error"]["data"]["reason"] == "invalid_params"
print("PASS: DAT metadata and binary record ranges, including EOF and invalid parameters")

assert "files_write" in one("manage_capability")["result"]["capabilities"]
assert one("manage_list")["result"]["files"][0]["id"] == "/geoputer/dataset/new-map"
assert one("manage_list")["result"]["files"][0]["directory"]
assert one("manage_busy")["error"]["data"]["reason"] == "busy"
assert not messages["manage_busy_partial"] and not messages["manage_write_partial"]
assert messages["manage_busy"][1]["result"]["minor"] == 3
assert one("manage_format")["error"]["data"]["reason"] == "unsupported"
assert messages["manage_format"][1]["result"]["minor"] == 3
for label in ("manage_legacy", "manage_oversize", "manage_past_total", "manage_missing_data"):
    assert one(label)["error"]["code"] == -32602, label
assert one("manage_write")["result"] == {"offset": 4, "complete": False}
assert one("manage_write_final")["result"] == {"offset": 8, "complete": True}
assert one("manage_empty")["result"] == {"offset": 0, "complete": True}
assert one("manage_max")["result"] == {"offset": 2048, "complete": True}
assert not messages["manage_stall_partial"] and not messages["manage_stall"]
assert not messages["manage_unknown_framing"]
assert one("manage_reconnect")["result"]["minor"] == 3
assert one("manage_cancel")["result"]["ok"]
assert one("manage_protected")["error"]["data"]["reason"] == "read_only"
print("PASS: binary upload framing, limits, cancellation, reconnect and protected paths")
