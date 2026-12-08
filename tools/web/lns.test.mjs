import test from "node:test";
import assert from "node:assert/strict";
import { LNS, LN_FEATURE, LOCATION_AND_SPEED, LnsClient, decodeFeature, decodeLocation, hex } from "./lns.mjs";

const data = (...bytes) => new DataView(Uint8Array.from(bytes).buffer);

test("Geoputer feature mask and byte order", () => {
  assert.deepEqual(decodeFeature(data(4, 0, 0, 0)), { mask: 4, location: true, matchesGeoputer: true });
  assert.equal(decodeFeature(data(5, 0, 0, 0)).matchesGeoputer, false);
  assert.equal(decodeFeature(data(0, 0, 0, 128)).mask, 0x80000000);
  assert.throws(() => decodeFeature(data(4)), /4バイト/);
});

test("position notifications, signed coordinates and offset views", () => {
  const buffer = new ArrayBuffer(14);
  const fix = new DataView(buffer, 2, 10);
  fix.setUint16(0, 0x0084, true);
  fix.setInt32(2, -123456789, true);
  fix.setInt32(6, 1700000001, true);
  assert.equal(hex(fix), "84 00 EB 32 A4 F8 01 F1 53 65");
  assert.deepEqual(decodeLocation(fix), { flags: 132, fixed: true, latitude: -12.3456789, longitude: 170.0000001 });
  assert.deepEqual(decodeLocation(data(0, 0)), { flags: 0, fixed: false });
  assert.throws(() => decodeLocation(data(0)), /フラグ/);
  assert.throws(() => decodeLocation(data(4, 0)), /想定外/);
  assert.throws(() => decodeLocation(data(132, 0, 0)), /10バイト/);
  fix.setInt32(2, 910000000, true);
  assert.throws(() => decodeLocation(fix), /範囲外/);
});

function mockDevice({ omitService = false } = {}) {
  const device = new EventTarget();
  device.name = "Geoputer";
  const feature = { properties: { read: true }, readValue: async () => data(4, 0, 0, 0) };
  const location = new EventTarget();
  location.properties = { notify: true };
  location.startNotifications = location.stopNotifications = async () => location;
  location.send = () => {
    location.value = data(0, 0);
    location.dispatchEvent(new Event("characteristicvaluechanged"));
  };
  device.gatt = {
    connected: false,
    async connect() { this.connected = true; return this; },
    disconnect() {
      this.connected = false;
      device.dispatchEvent(new Event("gattserverdisconnected"));
    },
    async getPrimaryService(uuid) {
      assert.equal(uuid, LNS);
      if (omitService) throw new DOMException("Missing service", "NotFoundError");
      return {
        async getCharacteristic(id) {
          if (id === LN_FEATURE) return feature;
          assert.equal(id, LOCATION_AND_SPEED);
          return location;
        },
      };
    },
  };
  const bluetooth = { async requestDevice(options) {
    assert.deepEqual(options.optionalServices, [LNS]);
    return device;
  } };
  return { bluetooth, device, feature, location };
}

test("discover, read, subscribe, stop, resubscribe and reconnect", async () => {
  const { bluetooth, device, location } = mockDevice();
  let disconnected = 0;
  const packets = [];
  const client = new LnsClient(bluetooth, {
    onDisconnect: () => disconnected++,
    onPacket: view => packets.push(decodeLocation(view)),
  });
  assert.equal(await client.connect(), "Geoputer");
  assert.equal(client.ready, true);
  assert.equal(decodeFeature(await client.readFeature()).location, true);
  await client.start();
  location.send();
  assert.equal(client.subscribed, true);
  assert.equal(packets.length, 1);
  await client.stop();
  location.send();
  assert.equal(client.subscribed, false);
  assert.equal(packets.length, 1);
  await client.start();
  location.send();
  assert.equal(packets.length, 2);
  device.gatt.disconnect();
  location.send();
  assert.equal(disconnected, 1);
  assert.equal(client.ready, false);
  assert.equal(packets.length, 2);
  await client.connect();
  client.disconnect();
  assert.equal(client.ready, false);
  assert.equal(disconnected, 1);
});

test("can hold the GATT connection while the user enters the PIN", async () => {
  const { bluetooth, device } = mockDevice();
  const getService = device.gatt.getPrimaryService;
  let requests = 0;
  device.gatt.getPrimaryService = uuid => { ++requests; return getService(uuid); };
  const client = new LnsClient(bluetooth, { onDisconnect() {}, onPacket() {} });
  await client.connect({ waitForPin: true });
  assert.equal(client.waitingForServices, true);
  assert.equal(client.ready, false);
  assert.equal(requests, 0);
  await client.openService();
  assert.equal(client.ready, true);
  assert.equal(requests, 1);
  client.disconnect();
});

test("chooser cancellation, missing service and a disconnect during a read", async () => {
  const callbacks = { onDisconnect() {}, onPacket() {} };
  const cancelled = new LnsClient({
    async requestDevice() { throw new DOMException("cancelled", "NotFoundError"); },
  }, callbacks);
  assert.equal(await cancelled.connect(), null);

  const missing = mockDevice({ omitService: true });
  await assert.rejects(new LnsClient(missing.bluetooth, callbacks).connect(), /Missing service/);
  assert.equal(missing.device.gatt.connected, false);

  const { bluetooth, device, feature } = mockDevice();
  const client = new LnsClient(bluetooth, callbacks);
  await client.connect();
  feature.readValue = () => new Promise(() => {});
  const reading = client.readFeature();
  device.gatt.disconnect();
  await assert.rejects(reading, { name: "AbortError" });
});
