import assert from "node:assert/strict";
import { test } from "node:test";
import { LNS, LN_FEATURE, LOCATION_AND_SPEED, LnsClient } from "./lns.mjs";
import { NusClient, NUS, RX, TX } from "./nus.mjs";

function setup(events = {}, readFeature, onWrite) {
  const operations = [];
  const chooserOptions = [];
  const device = new EventTarget();
  const location = new EventTarget();
  location.properties = { notify: true };
  const tx = new EventTarget();
  tx.properties = { notify: true };
  tx.startNotifications = async () => { operations.push("subscribe"); };
  tx.stopNotifications = async () => { operations.push("unsubscribe"); };
  const writes = [];
  const service = {
    async getCharacteristic(uuid) {
      if (uuid === TX) return tx;
      assert.equal(uuid, RX);
      return { properties: { write: true }, async writeValueWithResponse(data) {
        writes.push(data);
        await onWrite?.(data);
      } };
    },
  };
  device.gatt = {
    connected: false,
    async connect() { operations.push("connect"); this.connected = true; return this; },
    async getPrimaryService(uuid) {
      if (uuid === LNS) {
        operations.push("lns");
        return { async getCharacteristic(id) {
          if (id === LOCATION_AND_SPEED) return location;
          assert.equal(id, LN_FEATURE);
          return {
            properties: { read: true },
            async readValue() {
              assert.ok(readFeature, "The LNS lookup alone must not read LN Feature");
              operations.push("readFeature");
              return await readFeature();
            },
          };
        } };
      }
      assert.equal(uuid, NUS);
      operations.push("nus");
      return service;
    },
    disconnect() {
      this.connected = false;
      device.dispatchEvent(new Event("gattserverdisconnected"));
    },
  };
  const client = new NusClient({
    async requestDevice(options) {
      chooserOptions.push(options);
      return device;
    },
  }, events);
  return {
    client, writes, device, tx, operations, chooserOptions,
    receive(text) {
      const bytes = typeof text === "string" ? new TextEncoder().encode(text) : text;
      // One byte per notification, including split UTF-8 characters.
      for (const byte of bytes) {
        tx.value = new DataView(Uint8Array.of(byte).buffer);
        tx.dispatchEvent(new Event("characteristicvaluechanged"));
      }
    },
  };
}

test("sends default-MTU fragments and assembles Notify and JSON-RPC replies independently", async () => {
  const seen = [];
  const { client, writes, receive } = setup({ onMessage: message => seen.push(message) });
  await client.connect();
  const command = '{"jsonrpc":"2.0","id":"t","method":"live.get"}';
  const pending = client.exchange(command);
  receive('{"event":"live.state","subscription":1,"data":{"name":"日本"}}\n');
  receive('{"jsonrpc":"2.0","id":"t","result":{"ok":true}}\n');
  assert.equal((await pending).result.ok, true);
  assert.deepEqual(seen.map(message => message.event ?? message.id), ["live.state", "t"]);
  assert.equal(seen[0].data.name, "日本");
  assert.ok(writes.length > 1 && writes.every(chunk => chunk.length <= 20));
  assert.equal(writes.map(chunk => new TextDecoder().decode(chunk)).join(""), command + "\n");
  client.disconnect();
});

test("uploads a binary file range with a zero-length terminator", async () => {
  const bytes = Uint8Array.from({ length: 259 }, (_, i) => i & 255);
  const params = { path: "/geoputer/dataset/test/map.glc", offset: 0, total: bytes.length };
  const header = Buffer.from(JSON.stringify({
    jsonrpc: "2.0", id: 42, method: "fs.write", params: { ...params, binary: { mode: "single" } },
  }) + "\n");
  const expected = Buffer.concat([header, Buffer.from([3, 1]), bytes, Buffer.from([0, 0])]);
  let sent = 0;
  const { client, writes, receive } = setup({}, undefined, fragment => {
    sent += fragment.length;
    if (sent === expected.length)
      receive('{"jsonrpc":"2.0","id":42,"result":{"offset":259,"complete":true}}\n');
  });
  await client.connect();
  await assert.rejects(client.writeFileChunk(42, params), /不正/);
  assert.equal(writes.length, 0);
  const reply = await client.writeFileChunk(42, params, bytes);
  assert.deepEqual(reply.result, { offset: 259, complete: true });
  assert.deepEqual(Buffer.concat(writes), expected);
  assert.ok(writes.every(chunk => chunk.length <= 20));
  client.disconnect();
});

test("reads the protected LN Feature before subscribing on the same connection", async () => {
  const steps = [];
  const { client, chooserOptions, operations, receive } = setup(
    { onStep: step => steps.push(step) },
    async () => new DataView(Uint8Array.of(4, 0, 0, 0).buffer),
  );
  await client.connect({ lnsFirst: true, lnsFilter: false });
  assert.deepEqual(operations, ["connect", "lns", "readFeature", "nus", "subscribe"]);
  assert.ok(steps.includes("LN Feature 応答 04 00 00 00"));
  const reply = client.exchange("/sys.info");
  receive('{"jsonrpc":"2.0","id":null,"result":{"major":4}}\n');
  assert.equal((await reply).result.major, 4);
  client.disconnect();

  operations.length = 0;
  await client.connect({ lnsFirst: true });
  assert.deepEqual(operations, ["connect", "lns", "readFeature", "nus", "subscribe"]);
  assert.deepEqual(chooserOptions.map(options => options.filters), [
    [{ services: [NUS] }, { name: "Geoputer" }],
    [{ services: [LNS] }, { name: "Geoputer" }],
  ]);
  assert.deepEqual(chooserOptions.map(options => options.optionalServices), [[LNS, NUS], [LNS, NUS]]);
  client.disconnect();
});

test("uses the LNS chooser by default and can vary the optional service order", async () => {
  const { client, chooserOptions, operations } = setup();
  for (const options of [undefined, { nusFirstOptionalServices: true }]) {
    operations.length = 0;
    await client.connect(options);
    assert.deepEqual(operations, ["connect", "lns", "nus", "subscribe"]);
    client.disconnect();
  }
  const [first, second] = chooserOptions;
  assert.deepEqual(first, { filters: [{ services: [LNS] }, { name: "Geoputer" }], optionalServices: [LNS, NUS] });
  assert.deepEqual(second, { ...first, optionalServices: [NUS, LNS] });
});

test("can compare the first primary service lookup with the same chooser options", async () => {
  const { client, chooserOptions, operations } = setup();
  await client.connect();
  assert.deepEqual(operations, ["connect", "lns", "nus", "subscribe"]);
  client.disconnect();

  operations.length = 0;
  await client.connect({ firstService: NUS });
  assert.deepEqual(operations, ["connect", "nus", "subscribe"]);
  assert.deepEqual(chooserOptions[0], chooserOptions[1]);
  client.disconnect();
});

test("can wait after connecting without accessing any service", async () => {
  const { client, operations, device } = setup();
  await client.connect({ firstService: NUS, waitForPin: true });
  assert.equal(client.waitingForServices, true);
  assert.equal(client.ready, false);
  assert.deepEqual(operations, ["connect"]);
  await client.openServices();
  assert.deepEqual(operations, ["connect", "nus", "subscribe"]);
  client.disconnect();

  operations.length = 0;
  await client.connect({ firstService: NUS, waitForPin: true });
  device.gatt.disconnect();
  assert.equal(client.waitingForServices, false);
  await assert.rejects(client.openServices());
  assert.deepEqual(operations, ["connect"]);
});

test("can retry a failed GATT operation without reconnecting or duplicating listeners", async () => {
  const notifications = [];
  const { client, device, operations, receive } = setup({
    onMessage: message => notifications.push(message),
  });
  await client.connect({ firstService: NUS, waitForPin: true });
  const service = await device.gatt.getPrimaryService(NUS);
  const tx = await service.getCharacteristic(TX);
  const subscribe = tx.startNotifications;
  tx.startNotifications = async () => {
    operations.push("subscribe-error");
    throw new DOMException("Authentication required", "NetworkError");
  };
  operations.length = 0;

  await assert.rejects(client.openServices({ keepConnectionOnError: true }), { name: "NetworkError" });
  assert.equal(device.gatt.connected, true);
  receive('{"event":"live.state"}\n');
  assert.deepEqual(notifications, []);

  tx.startNotifications = subscribe;
  await client.openServices({ keepConnectionOnError: true });
  receive('{"event":"live.state"}\n');
  assert.deepEqual(notifications, [{ event: "live.state" }]);
  assert.deepEqual(operations, ["nus", "subscribe-error", "nus", "subscribe"]);
  client.disconnect();
});

test("can retry a denied sys.info write on the existing NUS session", async () => {
  const { client, device, operations, receive } = setup();
  const service = await device.gatt.getPrimaryService(NUS);
  const rx = await service.getCharacteristic(RX);
  const write = rx.writeValueWithResponse;
  const getCharacteristic = service.getCharacteristic;
  service.getCharacteristic = uuid => uuid === RX ? Promise.resolve(rx) : getCharacteristic(uuid);
  rx.writeValueWithResponse = async () => {
    throw new DOMException("GATT operation not authorized.", "SecurityError");
  };
  operations.length = 0;

  await client.connect({ firstService: NUS });
  await assert.rejects(client.exchange("/sys.info", { keepConnectionOnError: true }), { name: "SecurityError" });
  assert.equal(client.ready, true);

  rx.writeValueWithResponse = write;
  const pending = client.exchange("/sys.info", { keepConnectionOnError: true });
  receive('{"jsonrpc":"2.0","id":null,"result":{"ok":true}}\n');
  assert.equal((await pending).result.ok, true);
  assert.deepEqual(operations, ["connect", "nus", "subscribe"]);
  client.disconnect();
});

test("waits for the protected LN Feature before opening NUS on the same connection", async () => {
  let authenticated = false;
  const { client, device, operations, chooserOptions, writes, receive } = setup({}, async () => {
    if (!authenticated) throw new DOMException("GATT operation not authorized", "SecurityError");
    return new DataView(Uint8Array.of(4, 0, 0, 0).buffer);
  });
  const getService = device.gatt.getPrimaryService.bind(device.gatt);
  let first = true;
  device.gatt.getPrimaryService = async uuid => {
    if (uuid === LNS && first) {
      first = false;
      operations.push("lns denied");
      throw new DOMException("GATT operation not authorized", "NetworkError");
    }
    return getService(uuid);
  };

  const pair = () => client.connect({ lnsFirst: true, waitForPin: true });
  await pair();
  assert.deepEqual(operations, ["connect"]);
  assert.deepEqual(chooserOptions[0].filters, [{ services: [LNS] }, { name: "Geoputer" }]);
  assert.deepEqual(chooserOptions[0].optionalServices, [LNS, NUS]);
  let retries = 0;
  const feature = await client.confirmAuthentication({ retryMs: 1, onRetry() {
    assert.equal(device.gatt.connected, true);
    assert.equal(operations.includes("nus"), false);
    if (++retries === 2) authenticated = true;
  } });
  assert.equal(feature.getUint32(0, true), 4);
  assert.equal(retries, 2);
  assert.equal(client.ready, false);
  assert.deepEqual(operations, ["connect", "lns denied", "lns", "readFeature", "readFeature"]);
  assert.deepEqual(writes, []);
  await client.openServices();
  assert.deepEqual(operations.slice(-2), ["nus", "subscribe"]);
  const pending = client.exchange("/sys.info");
  receive('{"jsonrpc":"2.0","id":null,"result":{"major":4}}\n');
  assert.equal((await pending).result.major, 4);
  assert.deepEqual(writes.map(bytes => new TextDecoder().decode(bytes)), ["/sys.info\n"]);
  client.disconnect();

  operations.length = 0;
  await pair();
  await client.confirmAuthentication({ onRetry: assert.fail });
  await client.openServices();
  assert.deepEqual(operations, ["connect", "lns", "readFeature", "nus", "subscribe"]);
  client.disconnect();
});

test("confirms NUS with the documented JSON-RPC request and never reads TX", async () => {
  let authenticated = false;
  let received = "";
  const { client, device, tx, operations, receive } = setup({}, undefined, bytes => {
    if (!authenticated) throw new DOMException("GATT operation not authorized", "SecurityError");
    received += new TextDecoder().decode(bytes);
    if (received.endsWith("\n")) receive('{"jsonrpc":"2.0","id":42,"result":{"major":4}}\n');
  });
  tx.properties.read = true;
  tx.readValue = async () => assert.fail("Do not read TX even if cached GATT properties say it is readable");
  const getService = device.gatt.getPrimaryService.bind(device.gatt);
  let first = true;
  device.gatt.getPrimaryService = async uuid => {
    assert.equal(uuid, NUS);
    if (first) {
      first = false;
      operations.push("nus denied");
      throw new DOMException("GATT operation not authorized", "NetworkError");
    }
    return getService(uuid);
  };

  await client.connect({ firstService: NUS, waitForPin: true });
  assert.deepEqual(operations, ["connect"]);
  const retries = [];
  const reply = await client.confirmNusAuthentication(42, { retryMs: 1, onRetry(error) {
    assert.equal(device.gatt.connected, true);
    retries.push(error.name);
    if (error.name === "SecurityError") authenticated = true;
  } });
  assert.equal(reply.result.major, 4);
  assert.deepEqual(retries, ["NetworkError", "SecurityError"]);
  assert.deepEqual(operations, ["connect", "nus denied", "nus", "subscribe"]);
  assert.equal(received, '{"jsonrpc":"2.0","id":42,"method":"sys.info"}\n');
  client.disconnect();
});

test("does not retry a partially written JSON-RPC probe on the same stream", async () => {
  const { client, device, writes } = setup({}, undefined, () => {
    if (writes.length === 2) throw new DOMException("Write failed", "NetworkError");
  });
  await client.connect({ firstService: NUS, waitForPin: true });
  await assert.rejects(client.confirmNusAuthentication(42, { onRetry: assert.fail }), { name: "NetworkError" });
  assert.equal(writes.length, 2);
  assert.equal(device.gatt.connected, false);
});

test("cancelling LN Feature authentication prevents another attempt", async () => {
  const { client, operations } = setup({}, async () => {
    throw new DOMException("Denied", "SecurityError");
  });
  await client.connect({ lnsFirst: true, waitForPin: true });
  await assert.rejects(client.confirmAuthentication({ retryMs: 1, onRetry: () => client.disconnect() }),
    { name: "AbortError" });
  assert.deepEqual(operations, ["connect", "lns", "readFeature"]);
});

test("link loss stops an outstanding LN Feature read before NUS access", async () => {
  let start;
  const reading = new Promise(resolve => { start = resolve; });
  const { client, device, operations } = setup({}, () => {
    start();
    return new Promise(() => {});
  });
  await client.connect({ lnsFirst: true, waitForPin: true });
  const pending = client.confirmAuthentication({ onRetry: assert.fail });
  await reading;
  device.gatt.disconnect();
  await assert.rejects(pending, { name: "AbortError" });
  assert.deepEqual(operations, ["connect", "lns", "readFeature"]);
});

test("LN Feature authentication wait is bounded even when GATT remains connected", async () => {
  const { client, operations } = setup({}, async () => {
    throw new DOMException("Denied", "SecurityError");
  });
  await client.connect({ lnsFirst: true, waitForPin: true });
  await assert.rejects(client.confirmAuthentication({ retryMs: 100, windowMs: 25 }), { name: "TimeoutError" });
  assert.deepEqual(operations, ["connect", "lns", "readFeature"]);
  client.disconnect();
});

test("hands the authenticated LNS connection to NUS without reconnecting", async () => {
  const { client: nus, device, operations, receive } = setup(
    {},
    async () => new DataView(Uint8Array.of(4, 0, 0, 0).buffer),
  );
  const lns = new LnsClient({ async requestDevice(options) {
    assert.deepEqual(options.filters, [{ services: [LNS] }, { name: "Geoputer" }]);
    assert.deepEqual(options.optionalServices, [LNS, NUS]);
    return device;
  } }, { onDisconnect() { assert.fail("LNS already handed off the connection"); } });
  await lns.connect({ optionalServices: [NUS] });
  assert.equal((await lns.readFeature()).getUint32(0, true), 4);
  await nus.attach(lns.releaseDevice());
  assert.equal(lns.ready, false);
  assert.equal(device.gatt.connected, true);
  assert.deepEqual(operations, ["connect", "lns", "readFeature", "nus", "subscribe"]);
  const response = nus.exchange('{"jsonrpc":"2.0","id":1,"method":"sys.info"}');
  receive('{"jsonrpc":"2.0","id":1,"result":{"major":4}}\n');
  assert.equal((await response).result.major, 4);
  nus.disconnect();
  assert.equal(device.gatt.connected, false);
});

test("matches slash responses, rejects a second request and cancels on disconnect", async () => {
  const { client, receive, device } = setup();
  await client.connect();
  const pending = client.exchange("/sys.info");
  await assert.rejects(client.exchange("/live.get"));
  receive('{"jsonrpc":"2.0","id":null,"result":{"major":4}}\n');
  assert.equal((await pending).result.major, 4);
  const inFlight = client.exchange("/live.get");
  device.gatt.disconnect();
  await assert.rejects(inFlight, { name: "AbortError" });
  assert.equal(client.ready, false);
});

test("receives a chunked rectangle with binary LF bytes and resumes JSON", async () => {
  const { client, receive } = setup();
  await client.connect();
  const got = [];
  const pending = client.exchange('{"jsonrpc":"2.0","id":8,"method":"geo.rect"}', {
    onRectRow: (_grid, y, codes, bytes) => got.push([y, Array.from(codes), bytes]),
  });
  receive('{"id":8,"params":{"index":0,"grid":{"width":2,"height":2},"binary":{"mode":"single","format":"chunk_u16le;rle;grid"}}}\n');
  // The first run spans two rows, and its byte record spans two chunks.
  receive(Uint8Array.of(3, 0, 3, 0, 10, 9, 0, 0, 0, 0, 1, 0, 13, 10, 0, 0, 0, 0));
  receive('{"jsonrpc":"2.0","id":8,"result":{"cells":4}}\n');
  assert.deepEqual((await pending).result, { cells: 4 });
  assert.deepEqual(got, [[0, [10, 10], 12], [1, [10, 2573], 12]]);
  client.disconnect();
});

test("streams file and GLC bytes across notifications and resumes JSON", async () => {
  const { client, receive } = setup();
  await client.connect();
  for (const [id, method, format] of [[61, "fs.read", undefined], [62, "geo.block", "chunk_u16le;glc"]]) {
    const got = [];
    const pending = client.exchange(JSON.stringify({ jsonrpc: "2.0", id, method }), {
      onBinaryChunk: (header, bytes) => got.push([header.index, Array.from(bytes)]),
    });
    receive(JSON.stringify({ id, params: { index: 0, binary: { mode: "single", format } } }) + "\n");
    receive(Uint8Array.of(3));
    receive(Uint8Array.of(0, 10, 0));
    receive(Uint8Array.of(255, 1, 0, 62, 0));
    receive(Uint8Array.of(0));
    receive(JSON.stringify({ jsonrpc: "2.0", id, result: { bytes: 4 } }) + "\n");
    assert.equal((await pending).result.bytes, 4);
    assert.deepEqual(got, [[0, [10, 0, 255]], [0, [62]]]);
  }
  client.disconnect();
});

test("delivers only intermediate results belonging to the active request", async () => {
  const { client, receive } = setup();
  await client.connect();
  const got = [];
  const pending = client.exchange('{"jsonrpc":"2.0","id":8,"method":"geo.names","params":{"codes":[23]}}', {
    onIntermediate: message => got.push(message.params.place.code),
  });
  receive('{"id":7,"params":{"index":0,"place":{"code":22}}}\n');
  receive('{"id":8,"params":{"index":0,"place":{"code":23}}}\n');
  receive('{"jsonrpc":"2.0","id":8,"result":{"count":1,"wordbook":"ja"}}\n');
  assert.deepEqual(got, [23]);
  assert.equal((await pending).result.wordbook, "ja");
  client.disconnect();
});
