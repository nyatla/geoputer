import { waitForGatt } from "./gatt.mjs";

export const LNS = 0x1819;
export const LN_FEATURE = 0x2a6a;
export const LOCATION_AND_SPEED = 0x2a67;

export function hex(view) {
  return Array.from(new Uint8Array(view.buffer, view.byteOffset, view.byteLength),
    byte => byte.toString(16).padStart(2, "0").toUpperCase()).join(" ");
}

export function decodeFeature(view) {
  if (view.byteLength !== 4) throw new Error(`LN Feature は4バイトが必要です（受信 ${view.byteLength} B）`);
  const mask = view.getUint32(0, true);
  return { mask, location: Boolean(mask & 4), matchesGeoputer: mask === 4 };
}

export function decodeLocation(view) {
  if (view.byteLength < 2) throw new Error("位置通知にフラグがありません");
  const flags = view.getUint16(0, true);
  if (flags !== 0 && flags !== 0x0084)
    throw new Error(`Geoputerの位置通知で想定外のフラグ 0x${flags.toString(16).padStart(4, "0")}`);
  const fixed = flags === 0x0084;
  const expected = fixed ? 10 : 2;
  if (view.byteLength !== expected)
    throw new Error(`位置通知は${expected}バイトが必要です（受信 ${view.byteLength} B）`);
  if (!fixed) return { fixed, flags };
  const latitude = view.getInt32(2, true) / 1e7;
  const longitude = view.getInt32(6, true) / 1e7;
  if (Math.abs(latitude) > 90 || Math.abs(longitude) > 180)
    throw new Error("緯度または経度が範囲外です");
  return { fixed, flags, latitude, longitude };
}

export class LnsClient {
  #session = null;
  #bluetooth;
  #onDisconnect;
  #onPacket;
  #onStep;

  constructor(bluetooth, { onDisconnect, onPacket, onStep }) {
    this.#bluetooth = bluetooth;
    this.#onDisconnect = onDisconnect;
    this.#onPacket = onPacket;
    this.#onStep = onStep;
  }

  get connecting() { return Boolean(this.#session); }
  get waitingForServices() { return Boolean(this.#session?.gatt?.connected && !this.#session.location); }
  get ready() { return Boolean(this.#session?.location && this.#session.device.gatt.connected); }
  get subscribed() { return Boolean(this.#session?.subscribed); }

  async connect({ optionalServices = [], waitForPin = false } = {}) {
    let device;
    this.#onStep?.("端末を選択（探索UUID LNS）");
    try {
      device = await this.#bluetooth.requestDevice({
        filters: [{ services: [LNS] }, { name: "Geoputer" }],
        optionalServices: [LNS, ...optionalServices],
      });
    } catch (error) {
      if (error.name === "NotFoundError") return null;
      throw error;
    }
    const session = {
      device, subscribed: false, controller: new AbortController(),
      disconnected: () => {
        if (this.#session !== session) return;
        this.#detach(session);
        this.#onDisconnect(device.name || "BLE端末");
      },
      packet: event => {
        if (this.#session === session) this.#onPacket(event.target.value);
      },
    };
    this.#session = session;
    device.addEventListener("gattserverdisconnected", session.disconnected);
    try {
      this.#onStep?.("GATT接続");
      session.gatt = await this.#wait(session, device.gatt.connect());
    } catch (error) {
      if (this.#session === session) this.disconnect();
      throw error;
    }
    if (!waitForPin) await this.openService();
    return device.name || "BLE端末";
  }

  async openService() {
    if (!this.waitingForServices) throw new Error("BLE接続がサービスを取得できる状態ではありません");
    const session = this.#session;
    try {
      this.#onStep?.("LNSサービス取得");
      const service = await this.#wait(session, session.gatt.getPrimaryService(LNS));
      this.#onStep?.("LN Featureの特性を取得");
      session.feature = await this.#wait(session, service.getCharacteristic(LN_FEATURE));
      this.#onStep?.("Location and Speedの特性を取得");
      const location = await this.#wait(session, service.getCharacteristic(LOCATION_AND_SPEED));
      if (!session.feature.properties.read || !location.properties.notify)
        throw new Error("LN Feature の Read または Location and Speed の Notify が見つかりません");
      session.location = location;
    } catch (error) {
      if (this.#session === session) {
        this.#onStep?.("GATT初期化エラー後にページから切断");
        this.disconnect();
      }
      throw error;
    }
  }

  readFeature() {
    const session = this.#session;
    return this.#wait(session, session.feature.readValue());
  }

  async start() {
    const session = this.#session;
    const { location, packet } = session;
    location.addEventListener("characteristicvaluechanged", packet);
    try {
      await this.#wait(session, location.startNotifications());
      session.subscribed = true;
    } catch (error) {
      location.removeEventListener("characteristicvaluechanged", packet);
      throw error;
    }
  }

  async stop() {
    const session = this.#session;
    const { location, packet } = session;
    await this.#wait(session, location.stopNotifications());
    location.removeEventListener("characteristicvaluechanged", packet);
    session.subscribed = false;
  }

  disconnect() {
    const session = this.#session;
    if (!session) return;
    this.#detach(session);
    session.device.gatt.disconnect();
  }

  releaseDevice() {
    const session = this.#session;
    if (!this.ready || session.subscribed)
      throw new Error("LNSの接続を引き渡せません");
    this.#detach(session);
    return session.device;
  }

  #detach(session) {
    this.#session = null;
    session.controller.abort(new DOMException("接続が終了しました", "AbortError"));
    session.device.removeEventListener("gattserverdisconnected", session.disconnected);
    session.location?.removeEventListener("characteristicvaluechanged", session.packet);
  }

  async #wait(session, promise) {
    const value = await waitForGatt(promise, session.controller.signal);
    if (this.#session !== session) throw new DOMException("接続が終了しました", "AbortError");
    return value;
  }
}
