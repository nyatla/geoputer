#!/usr/bin/env python3
"""Compare grouped and interleaved geo.lookup round trips over Geoputer NUS."""

import argparse
import asyncio
import csv
import json
import math
from pathlib import Path
import statistics
import sys
import time


NUS = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
ATT_PAYLOAD = 20
MAX_REPLY_BYTES = 65536


class NusLink:
    def __init__(self, client):
        self.client = client
        self.buffer = bytearray()
        self.pending = None
        self.request_id = 0

    def receive(self, _characteristic, data):
        self.buffer.extend(data)
        try:
            while (end := self.buffer.find(b"\n")) >= 0:
                message = json.loads(self.buffer[:end])
                del self.buffer[:end + 1]
                if (self.pending is not None and not self.pending.done()
                        and isinstance(message, dict) and message.get("jsonrpc") == "2.0"
                        and message.get("id") == self.request_id
                        and ("result" in message or "error" in message)):
                    self.pending.set_result(message)
            if len(self.buffer) > MAX_REPLY_BYTES:
                raise ValueError("NUS応答が64 KiBを超えました")
        except ValueError as error:
            self.buffer.clear()
            if self.pending is not None and not self.pending.done():
                self.pending.set_exception(RuntimeError(f"NUS応答を解析できません: {error}"))

    def disconnected(self, _client):
        if self.pending is not None and not self.pending.done():
            self.pending.set_exception(ConnectionError("BLE接続が切れました"))

    async def request(self, method, params=None, *, timeout):
        if self.pending is not None:
            raise RuntimeError("NUSで応答を待っている要求があります")
        self.request_id += 1
        command = {"jsonrpc": "2.0", "id": self.request_id, "method": method}
        if params is not None:
            command["params"] = params
        line = (json.dumps(command, separators=(",", ":")) + "\n").encode("utf-8")

        async def exchange():
            for offset in range(0, len(line), ATT_PAYLOAD):
                await self.client.write_gatt_char(RX, line[offset:offset + ATT_PAYLOAD], response=True)
            return await self.pending

        self.pending = asyncio.get_running_loop().create_future()
        try:
            reply = await asyncio.wait_for(exchange(), timeout)
        except asyncio.TimeoutError as error:
            raise RuntimeError(f"{method} の応答が {timeout:g} 秒でタイムアウトしました") from error
        finally:
            if self.pending.done() and not self.pending.cancelled():
                self.pending.exception()
            self.pending.cancel()
            self.pending = None
        if "error" in reply:
            error = reply["error"]
            reason = (error.get("data") or {}).get("reason", error.get("message", "error"))
            raise RuntimeError(f"{method} {error['code']} {reason}")
        return reply["result"]


def make_clusters(centers, count, spacing):
    side = math.isqrt(count - 1) + 1
    clusters = []
    used = set()
    for lat, lon in centers:
        if not math.isfinite(lat) or not math.isfinite(lon) or abs(lat) >= 90 or abs(lon) > 180:
            raise ValueError("中心の緯度は -90～90度の内側、経度は -180～180度で指定してください")
        east = spacing / (111320 * math.cos(math.radians(lat)))
        north = spacing / 111320
        points = []
        for n in range(count):
            row, column = divmod(n, side)
            if row % 2:
                column = side - 1 - column
            point = (lat + (row - (side - 1) / 2) * north,
                     lon + (column - (side - 1) / 2) * east)
            if abs(point[0]) > 90 or abs(point[1]) > 180:
                raise ValueError("生成した点が緯度経度の範囲外です")
            points.append(tuple(round(degrees * 10_000_000) for degrees in point))
        if len(set(points)) != count:
            raise ValueError("座標が重なりました。点の間隔を広げてください")
        if used.intersection(points):
            raise ValueError("座標群が重なりました。中心をさらに離してください")
        used.update(points)
        clusters.append(points)
    return clusters


async def benchmark(link, clusters, repeats, timeout):
    groups = [list(enumerate(points, 1)) for points in clusters]
    grouped = [(group, n, coords) for group, points in enumerate(groups, 1) for n, coords in points]
    interleaved = [(group, n, coords) for row in zip(*groups)
                   for group, (n, coords) in enumerate(row, 1)]
    seed = grouped[-1]

    async def lookup(item):
        group, number, (lat, lon) = item
        started = time.perf_counter()
        result = await link.request("geo.lookup", {"lat": lat, "lon": lon}, timeout=timeout)
        elapsed_ms = (time.perf_counter() - started) * 1000
        if result["place"]["status"] != "ok":
            raise RuntimeError(f"座標群 {group} の点 {number} で地名を取得できません "
                               f"({result['place']['status']})")
        return elapsed_ms

    samples = []
    for trial in range(1, repeats + 1):
        cases = [("grouped", grouped), ("interleaved", interleaved)]
        if trial % 2 == 0:
            cases.reverse()
        for mode, items in cases:
            await lookup(seed)  # Start both orders with the same preceding lookup.
            for item in items:
                elapsed_ms = await lookup(item)
                samples.append((trial, mode, item[0], item[1], elapsed_ms))
            print(f"{trial}/{repeats} {mode}: {len(items)} 点", flush=True)
    return samples


async def windows_pair(device, timeout):
    from winrt.windows.devices.bluetooth import BluetoothLEDevice
    from winrt.windows.devices.enumeration import DevicePairingResultStatus

    address = int(device.address.replace(":", ""), 16)
    peer = await asyncio.wait_for(BluetoothLEDevice.from_bluetooth_address_async(address), timeout)
    if peer is None:
        raise RuntimeError("WindowsがGeoputerのデバイス情報を取得できません")
    try:
        pairing = peer.device_information.pairing
        if pairing.is_paired:
            print("Windowsではペアリング済みです。", flush=True)
        else:
            print("Windowsのペアリング画面で、Geoputerに表示された6桁のPINを入力してください。", flush=True)
            try:
                result = await asyncio.wait_for(pairing.pair_async(), timeout)
            except asyncio.TimeoutError as error:
                raise RuntimeError(f"Windowsのペアリングが {timeout:g} 秒でタイムアウトしました") from error
            if result.status not in (DevicePairingResultStatus.PAIRED, DevicePairingResultStatus.ALREADY_PAIRED):
                raise RuntimeError(f"Windowsのペアリング結果: {result.status.name}")
        return peer
    except BaseException:
        peer.close()
        raise


async def run(args, clusters):
    from bleak import BleakClient, BleakScanner

    scanned = await BleakScanner.discover(timeout=args.scan_timeout, return_adv=True)
    devices = [device for device, adv in scanned.values()
               if (args.address and device.address.casefold() == args.address.casefold())
               or (not args.address and (NUS in adv.service_uuids
                   or (adv.local_name or device.name) == "Geoputer"))]
    if len(devices) != 1:
        candidates = ", ".join(device.address for device in devices)
        raise RuntimeError(f"対象のGeoputerは {len(devices)} 台です。"
                           + (f" --address で選択してください ({candidates})" if candidates
                              else " BLEモードで広告中か確認してください。"))

    peer = await windows_pair(devices[0], args.auth_timeout) if args.pair else None
    link = None
    try:
        client = BleakClient(devices[0], services=[NUS], timeout=args.auth_timeout,
                             disconnected_callback=lambda disconnected_client: link.disconnected(disconnected_client))
        link = NusLink(client)
        print("BLE接続とGATTサービスの取得中。PINを求められたら、"
              "Geoputerに表示された6桁のPINを入力してください。", flush=True)
        async with client:
            print("GATTサービスを取得しました。NUSの通知を購読します。", flush=True)
            await asyncio.wait_for(client.start_notify(TX, link.receive), args.auth_timeout)
            info = await link.request("sys.info", timeout=args.auth_timeout)
            capabilities = info.get("capabilities", [])
            print(f"NUS応答を確認  firmware={info['firmware_version']}  "
                  f"capabilities={','.join(capabilities)}")
            if args.check:
                return
            if "geo_lookup" not in capabilities:
                raise RuntimeError("このファームウェアは geo.lookup に未対応です")
            dataset = await link.request("geo.dataset", timeout=args.timeout)
            dataset_id = dataset.get("id", dataset.get("dataset_id"))
            wordbook = dataset.get("wordbook", dataset.get("wordbook_id"))
            print(f"dataset={dataset_id}  wordbook={wordbook}")
            samples = await benchmark(link, clusters, args.repeat, args.timeout)
    finally:
        if peer is not None:
            peer.close()

    for mode in ("grouped", "interleaved"):
        timings = sorted(row[-1] for row in samples if row[1] == mode)
        p95 = timings[math.ceil(len(timings) * 0.95) - 1]
        print(f"{mode:11} n={len(timings):3}  p50={statistics.median(timings):8.1f} ms"
              f"  p95={p95:8.1f} ms  max={timings[-1]:8.1f} ms")
    if args.csv:
        with args.csv.open("w", newline="", encoding="utf-8") as output:
            writer = csv.writer(output)
            writer.writerow(("trial", "order", "group", "point", "round_trip_ms"))
            writer.writerows((*row[:-1], f"{row[-1]:.3f}") for row in samples)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="NUSへの接続とsys.infoのみ確認")
    parser.add_argument("--pair", action="store_true", help="Windowsのペアリング画面からPINを入力")
    parser.add_argument("--address", help="対象のBLEアドレスを指定")
    parser.add_argument("--center", nargs=2, type=float, action="append", metavar=("LAT", "LON"),
                        help="座標群の中心。測定時は離れた中心を2つ以上指定")
    parser.add_argument("--points-per-center", type=int, default=12)
    parser.add_argument("--spacing-m", type=float, default=10)
    parser.add_argument("--repeat", type=int, default=3)
    parser.add_argument("--scan-timeout", type=float, default=6)
    parser.add_argument("--auth-timeout", type=float, default=75)
    parser.add_argument("--timeout", type=float, default=12, help="検索1要求のタイムアウト（秒）")
    parser.add_argument("--csv", type=Path, help="個々の応答時間を保存（座標の記載なし）")
    args = parser.parse_args()
    if args.pair and sys.platform != "win32":
        parser.error("--pair はWindows版Pythonで使用してください")
    if args.points_per_center < 2 or args.repeat < 1 or any(
        not math.isfinite(value) or value <= 0
        for value in (args.spacing_m, args.scan_timeout, args.auth_timeout, args.timeout)
    ):
        parser.error("点は各群2点以上、試行回数は1以上、間隔とタイムアウトは正の値を指定してください")
    if not args.check and len(args.center or []) < 2:
        parser.error("測定には --center LAT LON を2回以上指定してください")
    try:
        clusters = [] if args.check else make_clusters(args.center, args.points_per_center, args.spacing_m)
        asyncio.run(run(args, clusters))
    except ModuleNotFoundError as error:
        parser.exit(1, f"{error}\nWindowsではWindows版Pythonで python -m pip install bleak を実行してください。\n")
    except (OSError, RuntimeError, ValueError, KeyError) as error:
        parser.exit(1, f"{error}\n")
    except Exception as error:
        parser.exit(1, f"BLE通信に失敗しました ({type(error).__name__}) {error}\n")


if __name__ == "__main__":
    main()
