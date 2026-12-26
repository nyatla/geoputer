import { waitForGatt } from "./gatt.mjs";
import { LNS, LN_FEATURE, hex } from "./lns.mjs";

export const NUS = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
export const RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
export const TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";
const maxRequest = 8192;
const packetSize = 20; // Fits the default ATT MTU even when the browser does not expose it.

class RectDecoder {
  constructor(grid, format, onRow) {
    this.grid = grid;
    this.onRow = onRow;
    this.rle = format === "chunk_u16le;rle;grid";
    this.record = new Uint8Array(this.rle ? 6 : 4);
    this.data = new DataView(this.record.buffer);
    this.row = new Uint32Array(grid.width);
    this.used = this.x = this.y = this.bytes = 0;
  }

  push(bytes) {
    this.bytes += bytes.length;
    for (let offset = 0; offset < bytes.length;) {
      const count = Math.min(this.record.length - this.used, bytes.length - offset);
      this.record.set(bytes.subarray(offset, offset + count), this.used);
      offset += count;
      this.used += count;
      if (this.used < this.record.length) continue;
      this.used = 0;
      let run = this.rle ? this.data.getUint16(0, true) : 1;
      const code = this.data.getUint32(this.rle ? 2 : 0, true);
      const remaining = (this.grid.height - this.y) * this.row.length - this.x;
      if (!run || run > remaining) throw new Error("区域コードのセル数が不正です");
      while (run) {
        const span = Math.min(run, this.row.length - this.x);
        this.row.fill(code, this.x, this.x + span);
        this.x += span;
        run -= span;
        if (this.x === this.row.length) {
          this.onRow(this.grid, this.y++, this.row, this.bytes);
          this.x = 0;
        }
      }
    }
  }

  finish() {
    if (this.used || this.x || this.y !== this.grid.height) throw new Error("区域コードのセル数が一致しません");
  }
}

export class NusClient {
  #bluetooth;
  #events;
  #session = null;

  constructor(bluetooth, events) {
    this.#bluetooth = bluetooth;
    this.#events = events;
  }

  get deviceId() { return this.#session?.device.id ?? null; }
  get idle() { return this.ready && !this.#session.pending; }
  get ready() { return Boolean(this.#session?.ready && this.#session.device.gatt.connected); }
  get waitingForServices() { return Boolean(this.#session?.gatt?.connected && !this.#session.ready); }

  async connect({
    lnsFirst = false, lnsFilter = true, nusFirstOptionalServices = false, firstService = LNS, waitForPin = false,
  } = {}) {
    let device;
    const optionalServices = nusFirstOptionalServices ? [NUS, LNS] : [LNS, NUS];
    const order = nusFirstOptionalServices ? "NUS → LNS" : "LNS → NUS";
    this.#events.onStep?.(`端末を選択（探索UUID ${lnsFilter ? "LNS" : "NUS"}、optionalServices ${order}）`);
    try {
      device = await this.#bluetooth.requestDevice({
        filters: [{ services: [lnsFilter ? LNS : NUS] }, { name: "Geoputer" }],
        optionalServices,
      });
    } catch (error) {
      if (error.name === "NotFoundError") {
        this.#events.onStep?.("端末未選択");
        return null;
      }
      throw error;
    }
    return this.#start(device, {
      firstService: lnsFirst ? LNS : firstService,
      readLnFeature: lnsFirst,
      waitForPin,
    });
  }

  attach(device) {
    if (!device.gatt.connected) throw new Error("BLE接続がすでに終了しています");
    return this.#start(device);
  }

  async #start(device, { firstService = NUS, readLnFeature = false, waitForPin = false } = {}) {
    const session = {
      device, controller: new AbortController(), decoder: new TextDecoder("utf-8", { fatal: true }),
      buffer: "", ready: false, pending: null, firstService, readLnFeature, lnFeatureRead: false,
      onPacket: event => {
        if (this.#session === session) this.#receive(session, event.target.value);
      },
      onDisconnect: () => {
        if (this.#session !== session) return;
        this.#detach(session);
        this.#events.onDisconnect?.(device.name || "BLE端末");
      },
    };
    this.#session = session;
    device.addEventListener("gattserverdisconnected", session.onDisconnect);
    const wait = promise => waitForGatt(promise, session.controller.signal);
    try {
      const alreadyConnected = device.gatt.connected;
      this.#events.onStep?.(alreadyConnected
        ? "既存のGATT接続を使用"
        : `GATT接続 ${device.name || "BLE端末"}`);
      session.gatt = alreadyConnected ? device.gatt : await wait(device.gatt.connect());
    } catch (error) {
      if (this.#session === session) this.disconnect();
      throw error;
    }
    if (!waitForPin) await this.openServices();
    return device.name || "BLE端末";
  }

  async #openLns(session, wait) {
    if (!session.lns) {
      this.#events.onStep?.("LNSサービス取得");
      session.lns = await wait(() => session.gatt.getPrimaryService(LNS));
      this.#events.onStep?.("LNSサービス取得完了");
    }
    return session.lns;
  }

  async #readLnFeature(session, wait) {
    const lns = await this.#openLns(session, wait);
    session.lnFeature ??= await wait(() => lns.getCharacteristic(LN_FEATURE));
    this.#events.onStep?.("LN Feature 読出し");
    const value = await wait(() => session.lnFeature.readValue());
    session.controller.signal.throwIfAborted();
    session.lnFeatureRead = true;
    this.#events.onStep?.(`LN Feature 応答 ${hex(value)}`);
    return value;
  }

  async openServices({ keepConnectionOnError = false, timeoutMs } = {}) {
    if (!this.waitingForServices) throw new Error("BLE接続がサービスを取得できる状態ではありません");
    const session = this.#session;
    const { gatt, firstService, readLnFeature } = session;
    const signal = session.controller.signal;
    const wait = operation => {
      signal.throwIfAborted();
      return waitForGatt(operation(), signal, timeoutMs);
    };
    try {
      if (firstService === LNS && !session.lnFeatureRead) {
        if (readLnFeature) await this.#readLnFeature(session, wait);
        else await this.#openLns(session, wait);
      }
      this.#events.onStep?.("NUSサービス取得");
      const service = await wait(() => gatt.getPrimaryService(NUS));
      this.#events.onStep?.("NUSの送受信特性を取得");
      session.rx = await wait(() => service.getCharacteristic(RX));
      session.tx = await wait(() => service.getCharacteristic(TX));
      if (!session.rx.properties.write || !session.tx.properties.notify)
        throw new Error("NUSの書き込みまたは通知に対応していません");
      session.tx.addEventListener("characteristicvaluechanged", session.onPacket);
      this.#events.onStep?.("NUS通知を購読");
      await wait(() => session.tx.startNotifications());
      session.ready = true;
    } catch (error) {
      if (this.#session === session) {
        if (keepConnectionOnError) {
          session.tx?.removeEventListener("characteristicvaluechanged", session.onPacket);
          session.tx = session.rx = null;
        } else {
          this.#events.onStep?.("GATT初期化エラー後にページから切断");
          this.disconnect();
        }
      }
      throw error;
    }
  }

  writeFileChunk(id, { path, offset, total }, bytes) {
    const line = JSON.stringify({
      jsonrpc: "2.0", id, method: "fs.write", params: { path, offset, total, binary: { mode: "single" } },
    });
    return this.exchange(line, { upload: bytes });
  }

  async exchange(line, { upload, keepConnectionOnError = false, onRectRow, onBinaryChunk, onIntermediate, timeoutMs, writeTimeoutMs } = {}) {
    const session = this.#session;
    if (!this.ready || session.pending) throw new Error("NUSへ送信できません");
    if (!line.trim() || /[\r\n]/.test(line)) throw new Error("電文は1行で入力してください");
    const bytes = new TextEncoder().encode(line + "\n");
    if (bytes.length > maxRequest + 1) throw new Error("電文が8192バイトを超えています");
    let request;
    try { request = JSON.parse(line); } catch { /* Send malformed input for testing. */ }
    const parts = [bytes];
    const binaryWrite = request?.method === "fs.write" && request.params?.binary?.mode === "single";
    if (upload !== undefined || binaryWrite) {
      if (!binaryWrite || !(upload instanceof Uint8Array) || upload.length > 2048)
        throw new Error("ファイル書き込みのバイナリ電文が不正です");
      if (upload.length) parts.push(Uint8Array.of(upload.length & 255, upload.length >>> 8), upload);
      parts.push(Uint8Array.of(0, 0));
    }

    const response = new Promise(resolve => {
      session.pending = { id: request?.id ?? null, method: request?.method, resolve, onRectRow, onBinaryChunk, onIntermediate };
    });
    const signal = session.controller.signal;
    let sent = 0;
    try {
      for (const part of parts) {
        for (let offset = 0; offset < part.length; offset += packetSize) {
          const fragment = part.subarray(offset, offset + packetSize);
          await waitForGatt(session.rx.writeValueWithResponse(fragment), signal, writeTimeoutMs);
          sent += fragment.length;
        }
      }
      return await waitForGatt(response, signal, timeoutMs);
    } catch (error) {
      // Retrying on a partial text line or binary stream would corrupt its boundary.
      const partialWrite = sent > 0 && sent < bytes.length;
      if (this.#session === session && (partialWrite || upload !== undefined || !keepConnectionOnError)) this.disconnect();
      throw error;
    } finally {
      session.pending = null;
    }
  }

  confirmAuthentication(options) {
    return this.#awaitAuthentication((session, timeout) =>
      this.#readLnFeature(session, operation => {
        const signal = session.controller.signal;
        signal.throwIfAborted();
        const limit = timeout();
        return waitForGatt(operation(), signal, limit);
      }), options);
  }

  confirmNusAuthentication(id, { onStage, ...options } = {}) {
    const line = JSON.stringify({ jsonrpc: "2.0", id, method: "sys.info" });
    return this.#awaitAuthentication(async (_session, timeout) => {
      if (!this.ready) {
        onStage?.("services");
        await this.openServices({ keepConnectionOnError: true, timeoutMs: timeout() });
      }
      onStage?.("probe");
      const timeoutMs = timeout();
      this.#events.onStep?.("NUSで sys.info を取得");
      return this.exchange(line, { keepConnectionOnError: true, timeoutMs, writeTimeoutMs: timeoutMs });
    }, options);
  }

  async #awaitAuthentication(attempt, { retryMs = 1000, windowMs = 60000, onRetry } = {}) {
    const session = this.#session;
    if (!session?.gatt?.connected) throw new Error("BLE接続がすでに終了しています");
    const signal = session.controller.signal;
    const deadline = performance.now() + windowMs;
    const timeout = () => {
      const remaining = Math.ceil(deadline - performance.now());
      if (remaining <= 0) throw new DOMException("BLE authentication timed out", "TimeoutError");
      return Math.min(remaining, 45000);
    };
    for (;;) {
      signal.throwIfAborted();
      try {
        return await attempt(session, timeout);
      } catch (error) {
        if (signal.aborted || !session.gatt.connected ||
            (error.name !== "SecurityError" && error.name !== "NetworkError")) throw error;
        onRetry?.(error);
      }
      signal.throwIfAborted();
      let timer;
      try {
        const limit = timeout();
        await waitForGatt(new Promise(resolve => { timer = setTimeout(resolve, retryMs); }), signal, limit);
      } finally {
        clearTimeout(timer);
      }
    }
  }

  async stopNotifications() {
    const session = this.#session;
    if (this.idle) await waitForGatt(session.tx.stopNotifications(), session.controller.signal);
  }

  #receive(session, view) {
    try {
      const bytes = new Uint8Array(view.buffer, view.byteOffset, view.byteLength);
      let offset = 0;
      while (offset < bytes.length) {
        const binary = session.binary;
        if (binary) {
          if (binary.remaining) {
            const count = Math.min(binary.remaining, bytes.length - offset);
            binary.bytes.set(bytes.subarray(offset, offset + count), binary.used);
            binary.used += count;
            binary.remaining -= count;
            offset += count;
            if (!binary.remaining) {
              if (binary.rect) binary.rect.push(binary.bytes);
              else session.pending.onBinaryChunk(binary.params, binary.bytes);
            }
          } else if (binary.low === null) binary.low = bytes[offset++];
          else {
            binary.remaining = binary.low + 256 * bytes[offset++];
            binary.low = null;
            binary.used = 0;
            if (!binary.remaining) {
              binary.rect?.finish();
              session.binary = null;
            } else binary.bytes = new Uint8Array(binary.remaining);
          }
          continue;
        }

        const end = bytes.indexOf(10, offset);
        if (end < 0) {
          session.buffer += session.decoder.decode(bytes.subarray(offset), { stream: true });
          if (session.buffer.length > 65536) throw new Error("受信電文の終端が見つかりません");
          break;
        }
        const line = session.buffer + session.decoder.decode(bytes.subarray(offset, end));
        session.buffer = "";
        offset = end + 1;
        const message = JSON.parse(line);
        this.#events.onMessage?.(message, line);
        const pending = session.pending;
        const params = message.params;
        if (params?.binary) {
          if (!pending || message.id !== pending.id || params.binary.mode !== "single")
            throw new Error("バイナリ電文の形式が不正です");
          const expected = pending.method === "fs.read" ? "chunk_u16le;file"
            : pending.method === "geo.block" ? "chunk_u16le;glc" : "chunk_u16le;grid";
          const format = params.binary.format ?? expected;
          let rect = null;
          if (expected === "chunk_u16le;grid") {
            const { grid } = params;
            if (pending.rectStarted || !pending.onRectRow ||
                !["chunk_u16le;grid", "chunk_u16le;rle;grid"].includes(format) ||
                !Number.isInteger(grid?.width) || !Number.isInteger(grid?.height) ||
                grid.width < 1 || grid.width > 512 || grid.height < 1 || grid.height > 512)
              throw new Error("区域コード電文の形式が不正です");
            pending.rectStarted = true;
            rect = new RectDecoder(grid, format, pending.onRectRow);
          } else if (!pending.onBinaryChunk || format !== expected) {
            throw new Error("ファイルまたはGLCのバイナリ形式が不正です");
          }
          session.binary = { params, rect, bytes: null, used: 0, low: null, remaining: 0 };
        } else if (pending && message.id === pending.id && Number.isInteger(params?.index)) {
          pending.onIntermediate?.(message);
        } else if (pending && message?.jsonrpc === "2.0" &&
                   (message.id === pending.id || (message.id === null && message.error)) &&
                   (Object.hasOwn(message,"result") || Object.hasOwn(message,"error"))) pending.resolve(message);
      }
    } catch (error) {
      this.#events.onError?.(error);
      this.disconnect();
      this.#events.onDisconnect?.(session.device.name || "BLE端末");
    }
  }

  disconnect() {
    const session = this.#session;
    if (!session) return;
    this.#detach(session);
    session.device.gatt.disconnect();
  }

  #detach(session) {
    this.#session = null;
    session.controller.abort(new DOMException("接続が終了しました", "AbortError"));
    session.device.removeEventListener("gattserverdisconnected", session.onDisconnect);
    session.tx?.removeEventListener("characteristicvaluechanged", session.onPacket);
  }
}
