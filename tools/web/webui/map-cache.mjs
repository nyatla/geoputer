import { GaluchatImageDataChunk01Reader } from "./vendor/galuchat.mjs";

const MiB = 1024 * 1024;
const ramBudget = 16 * MiB;
const diskBudget = 64 * MiB;
const maxEntries = 4096;
const nano = 1e9;
const rpcScale = 1e7;
// Match the firmware's std::llround at half-cell coordinates.
const roundCell = value => value < 0 ? -Math.round(-value) : Math.round(value);

export const sameDataset = (a, b) => Boolean(a && b && a.id === b.id && a.rev === b.rev);

function mbuint(value) {
  if (value < 252) return [value];
  let base = 252;
  for (let bytes = 1; bytes <= 4; ++bytes) {
    const capacity = 256 ** bytes;
    if (value < base + capacity) {
      const delta = value - base;
      return [256 - bytes, ...Array.from({ length: bytes }, (_, index) =>
        Math.floor(delta / 256 ** (bytes - index - 1)) % 256)];
    }
    base += capacity;
  }
  throw new RangeError("Invalid GI01 size");
}

export function blockGeometry({ grid, block }) {
  if (!grid || !block || ![grid.width, grid.height, grid.north, grid.west, grid.east, grid.south,
      block.square, block.chunk, block.number].every(Number.isSafeInteger)) throw new Error("Invalid GLC block header");
  const { square, chunk, number } = block;
  if (square < 1 || square > 1024 || (square & (square - 1)) || chunk < 0 || number < 0 ||
      grid.width < 1 || grid.height < 1 || grid.east < 1 || grid.south < 1)
    throw Object.assign(new Error("Unsupported GLC block geometry"), { reason: "unsupported" });
  const columns = Math.ceil(grid.width / square);
  const dx = (number % columns) * square;
  const dy = Math.floor(number / columns) * square;
  if (dy >= grid.height) throw new Error("GLC block outside its chunk");
  const invX = Math.round(nano / grid.east), invY = Math.round(nano / grid.south);
  if (!invX || !invY) throw new Error("Invalid GLC grid spacing");
  // GI01 block numbers and data rows increase from south to north.
  return {
    key: chunk + ":" + number, square, invX, invY,
    x: Math.round(grid.west * invX / nano) + dx,
    y: Math.round(grid.north * invY / nano) - grid.height + 1 + dy,
    width: Math.min(square, grid.width - dx), height: Math.min(square, grid.height - dy),
  };
}

export function decodeBlock(tile, bytes) {
  // The wire carries one block with its GI01 block header. Wrap it as a
  // single-block chunk so every compression mode uses the SDK reader.
  const header = [...mbuint(tile.width), ...mbuint(tile.height), Math.log2(tile.square)];
  const prefix = [71, 73, 48, 49, ...mbuint(header.length + bytes.length), ...header];
  const chunk = new Uint8Array(prefix.length + bytes.length);
  chunk.set(prefix);
  chunk.set(bytes, prefix.length);
  return GaluchatImageDataChunk01Reader.fromUint8Array(chunk).toRaster().data;
}

function requestResult(request) {
  return new Promise((resolve, reject) => {
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
}

let database;
function openCache() {
  database ??= (async () => {
    if (!globalThis.indexedDB) return null;
    const request = indexedDB.open("geoputer-remote-map", 1);
    request.onupgradeneeded = () => {
      request.result.createObjectStore("blocks");
      request.result.createObjectStore("bounds", { keyPath: "id" }).createIndex("scope", "scope");
    };
    return requestResult(request);
  })().catch(() => null);
  return database;
}

async function readBounds(scope) {
  const db = await openCache();
  return db ? requestResult(db.transaction("bounds").objectStore("bounds").index("scope").getAll(scope)) : [];
}

async function readTile(id) {
  const db = await openCache();
  if (!db) return null;
  const tx = db.transaction(["bounds", "blocks"], "readwrite");
  const bounds = tx.objectStore("bounds");
  const meta = await requestResult(bounds.get(id));
  if (!meta) return null;
  bounds.put({ ...meta, used: Date.now() });
  return requestResult(tx.objectStore("blocks").get(id));
}

async function saveTile(meta, bytes) {
  const db = await openCache();
  if (!db) return;
  const tx = db.transaction(["bounds", "blocks"], "readwrite");
  const complete = new Promise((resolve, reject) => {
    tx.oncomplete = resolve;
    tx.onabort = () => reject(tx.error);
  });
  const bounds = tx.objectStore("bounds"), blocks = tx.objectStore("blocks");
  // This store contains only small records. Compressed blocks stay in a second store.
  const entries = await requestResult(bounds.getAll()).catch(() => []);
  let total = bytes.length, count = 1;
  for (const entry of entries) {
    if (entry.id === meta.id) continue;
    total += entry.size;
    ++count;
  }
  entries.sort((a, b) => a.used - b.used);
  for (const entry of entries) {
    if (total <= diskBudget && count <= maxEntries) break;
    if (entry.id === meta.id) continue;
    bounds.delete(entry.id);
    blocks.delete(entry.id);
    total -= entry.size;
    --count;
  }
  bounds.put({ ...meta, used: Date.now() });
  blocks.put(bytes, meta.id);
  await complete;
}

const inTile = (tile, x, y) => x >= tile.x && x < tile.x + tile.width && y >= tile.y && y < tile.y + tile.height;

// Each view stores the visible cells so eviction from the decoded LRU cannot
// blank areas already received for that view.
export function paintBlock(view, { codes, known }, tile) {
  const { left, top, width, height, step } = view;
  const x0 = Math.max(0, Math.ceil((tile.x - left) / step));
  const x1 = Math.min(width, Math.ceil((tile.x + tile.width - left) / step));
  const y0 = Math.max(0, Math.floor((top - tile.y - tile.height) / step) + 1);
  const y1 = Math.min(height, Math.floor((top - tile.y) / step) + 1);
  for (let y = y0; y < y1; ++y) {
    const source = (top - y * step - tile.y) * tile.width + left - tile.x;
    for (let x = x0; x < x1; ++x) {
      const index = y * width + x;
      codes[index] = tile.codes[source + x * step];
      known[index] = 1;
    }
  }
}

export class MapBlockCache {
  constructor(ref, deviceId) {
    this.ref = ref;
    // The browser's BLE identity keeps same-named maps on separate devices apart.
    this.scope = deviceId ? JSON.stringify([deviceId, ref.id, ref.rev]) : null;
    this.tiles = new Map();
    this.decoded = new Map();
    this.outside = new Set();
    this.bytes = 0;
    this.invX = this.invY = 0;
  }

  async restore() {
    if (!this.scope) return;
    for (const tile of await readBounds(this.scope).catch(() => [])) {
      this.tiles.set(tile.key, tile);
      this.invX = tile.invX;
      this.invY = tile.invY;
    }
  }

  xy(point) {
    return { x: roundCell(point.lon * this.invX / rpcScale), y: roundCell(point.lat * this.invY / rpcScale) };
  }

  point(x, y) {
    return { lat: Math.round(y * rpcScale / this.invY), lon: Math.round(x * rpcScale / this.invX) };
  }

  rememberDecoded(tile, codes) {
    if (this.decoded.has(tile.key)) this.bytes -= this.decoded.get(tile.key).codes.byteLength;
    this.decoded.delete(tile.key);
    const decoded = { ...tile, codes };
    this.decoded.set(tile.key, decoded);
    this.bytes += codes.byteLength;
    while (this.bytes > ramBudget) {
      const key = this.decoded.keys().next().value;
      this.bytes -= this.decoded.get(key).codes.byteLength;
      this.decoded.delete(key);
      if (!this.scope) this.tiles.delete(key);
    }
    return decoded;
  }

  async restoreTile(tile) {
    const resident = this.decoded.get(tile.key);
    if (resident) {
      this.decoded.delete(tile.key);
      this.decoded.set(tile.key, resident);
      return resident;
    }
    const bytes = this.scope && await readTile(tile.id).catch(() => null);
    if (bytes) {
      try { return this.rememberDecoded(tile, decodeBlock(tile, bytes)); }
      catch { /* A cached copy can be replaced by a new transfer. */ }
    }
    this.tiles.delete(tile.key);
    return null;
  }

  addLocal(tile) {
    const { codes, ...meta } = tile;
    this.invX = tile.invX;
    this.invY = tile.invY;
    this.tiles.set(meta.key, meta);
    return this.rememberDecoded(meta, codes);
  }

  isOutside({ lat, lon }) {
    return this.outside.has(lat + ":" + lon);
  }

  async fetch({ lat, lon }, rpc) {
    if (this.isOutside({ lat, lon })) return null;
    let header, size = 0;
    const parts = [];
    const reply = await rpc("geo.block", { lat, lon }, {
      timeoutMs: 15 * 60 * 1000,
      onBinaryChunk(params, chunk) {
        header = params;
        size += chunk.length;
        if (size <= 8 * MiB) parts.push(chunk);
      },
    });
    if (!sameDataset(reply.dataset, this.ref)) throw new Error("The mapset changed during transfer");
    if (reply.status === "out_of_coverage") {
      if (this.outside.size >= 1024) this.outside.clear();
      this.outside.add(lat + ":" + lon);
      return null;
    }
    if (reply.status !== "ok" || !header || !sameDataset(header.grid?.dataset, this.ref) ||
        size !== reply.bytes) throw new Error("Invalid GLC block transfer");
    if (size > 8 * MiB) throw Object.assign(new RangeError("GLC block is too large"), { reason: "unsupported" });
    const tile = blockGeometry(header);
    if (this.invX && (this.invX !== tile.invX || this.invY !== tile.invY)) throw new Error("Inconsistent GLC grid spacing");
    const bytes = new Uint8Array(size);
    let offset = 0;
    for (const chunk of parts) {
      bytes.set(chunk, offset);
      offset += chunk.length;
    }
    const codes = decodeBlock(tile, bytes);
    const target = { x: roundCell(lon * tile.invX / rpcScale), y: roundCell(lat * tile.invY / rpcScale) };
    if (!inTile(tile, target.x, target.y)) throw new Error("GLC block does not contain the requested position");
    this.invX = tile.invX;
    this.invY = tile.invY;
    const meta = { ...tile, scope: this.scope, id: this.scope + ":" + tile.key, size };
    this.tiles.set(tile.key, meta);
    const decoded = this.rememberDecoded(meta, codes);
    if (this.scope) void saveTile(meta, bytes).catch(() => {});
    return decoded;
  }

  viewport(point, width, height, step) {
    const { x, y } = this.xy(point);
    return { left: x - Math.floor(width / 2) * step, top: y + Math.floor(height / 2) * step, width, height, step };
  }

  visible({ left, top, width, height, step }) {
    const right = left + (width - 1) * step, bottom = top - (height - 1) * step;
    return [...this.tiles.values()].filter(tile => left < tile.x + tile.width && right >= tile.x &&
      bottom < tile.y + tile.height && top >= tile.y);
  }

  createFrame({ left, top, width, height, step }) {
    return {
      grid: { width, height, step, dataset: this.ref, west: left * nano / this.invX, north: top * nano / this.invY,
              east: step * nano / this.invX, south: step * nano / this.invY },
      codes: new Uint32Array(width * height), known: new Uint8Array(width * height),
    };
  }

  codeAt(point) {
    if (!this.invX) return null;
    const { x, y } = this.xy(point);
    for (const tile of this.decoded.values()) {
      if (inTile(tile, x, y)) return tile.codes[(y - tile.y) * tile.width + x - tile.x];
    }
    return null;
  }
}
