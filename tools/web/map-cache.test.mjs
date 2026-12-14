import assert from "node:assert/strict";
import { test } from "node:test";
import { blockGeometry, decodeBlock, MapBlockCache, paintBlock } from "./webui/map-cache.mjs";

const dataset = { id: "fixture", rev: 1 };
const grid = { dataset, north: 100000, west: -200000, east: 100000, south: 100000, width: 3, height: 2 };
const raw = (...codes) => Uint8Array.of(0, 0x70, ...codes);

test("stitches native GI01 blocks north up and crops padding at the chunk edge", () => {
  const cache = new MapBlockCache(dataset, null);
  const layout = { left: -2, top: 1, width: 4, height: 2, step: 1 };
  cache.invX = cache.invY = 10000;
  const view = cache.createFrame(layout);
  for (const [number, bytes] of [raw(1, 2, 3, 4), raw(5, 0, 6, 0)].entries()) {
    const tile = blockGeometry({ grid, block: { chunk: 0, number, square: 2 } });
    paintBlock(layout, view, cache.addLocal({ ...tile, codes: decodeBlock(tile, bytes) }));
  }
  assert.deepEqual([...view.codes], [3, 4, 6, 0, 1, 2, 5, 0]);
  assert.deepEqual([...view.known], [1, 1, 1, 0, 1, 1, 1, 0]);
  assert.equal(cache.codeAt({ lat: 0, lon: -500 }), 2, "negative half cells round away from zero");
  assert.equal(cache.codeAt({ lat: 0, lon: 1000 }), null);
});

test("only caches a block after confirming its length, map revision and position", async () => {
  const cache = new MapBlockCache(dataset, null);
  const point = { lat: 1000, lon: -1000, fix: true };
  const params = { grid, block: { chunk: 0, number: 0, square: 2 } };
  const bytes = raw(1, 2, 3, 4);
  const receive = (method, request, options, header = params) => {
    assert.equal(method, "geo.block");
    assert.deepEqual(request, { lat: point.lat, lon: point.lon });
    options.onBinaryChunk(header, bytes.subarray(0, 3));
    options.onBinaryChunk(header, bytes.subarray(3));
  };
  await assert.rejects(cache.fetch(point, (...args) => {
    receive(...args);
    return { dataset, status: "ok", bytes: bytes.length + 1 };
  }), /Invalid GLC block transfer/);
  await assert.rejects(cache.fetch(point, (...args) => {
    receive(...args);
    return { dataset: { ...dataset, rev: 2 }, status: "ok", bytes: bytes.length };
  }), /mapset changed/);
  await assert.rejects(cache.fetch(point, (...args) => {
    receive(...args, { ...params, grid: { ...grid, west: 0 } });
    return { dataset, status: "ok", bytes: bytes.length };
  }), /does not contain/);
  assert.equal(cache.codeAt(point), null);
  assert.equal(await cache.fetch(point, (...args) => {
    receive(...args);
    return { dataset, status: "ok", bytes: bytes.length };
  }).then(tile => tile.key), "0:0");
  assert.equal(cache.codeAt(point), 4);
});

test("drawn cells survive when a zoomed-out view exceeds the decoded LRU", () => {
  const cache = new MapBlockCache(dataset, "device");
  cache.invX = cache.invY = 10000;
  const layout = { left: 0, top: 511, width: 17 * 128, height: 1, step: 4 };
  const frame = cache.createFrame(layout);
  for (let i = 0; i < 17; ++i) {
    const tile = cache.addLocal({ key: String(i), x: i * 512, y: 0, width: 512, height: 512,
      square: 512, invX: 10000, invY: 10000, codes: new Uint32Array(512 * 512).fill(i + 1) });
    paintBlock(layout, frame, tile);
  }
  assert.equal(cache.decoded.has("0"), false);
  assert.equal(cache.tiles.has("0"), true);
  assert.ok(frame.known.every(Boolean));
  for (let i = 0; i < 17; ++i) assert.equal(frame.codes[i * 128], i + 1);
});
