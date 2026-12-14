const dataset = { id: "sample-map", rev: 1 };
const origin = { lat: 350000000, lon: 1350000000 };
const step = 100; // 0.00001° in the API's point units.
const recordingTime = Date.UTC(2026, 0, 1, 0, 15);
const track = Array.from({ length: 48 }, (_, index) => ({
  lat: origin.lat + Math.round(1800 - index * 54 + 700 * Math.sin(index / 7)),
  lon: origin.lon - 2300 + index * 102,
  time: recordingTime + index * 1000,
  altitude: 15580 + index * 100,
  speed: 1400 + index * 20,
  heading: 9000 + index * 50,
  hdop: 82,
  satellites: 10,
}));
const capabilities = ["live", "logger", "geo_lookup", "geo_rect", "geo_names", "log_points", "settings_read"];
const version = "0000080000000000";
const file = { id: "20260101_091500_0.gps.dat", name: "20260101_091500_0.gps.dat",
               size: 512 + 32 * track.length, records: track.length,
               modified: recordingTime + track.length * 1000, version, readable: true };
const zones = [
  ["北地区", "North district"], ["東地区", "East district"],
  ["西地区", "West district"], ["南地区", "South district"],
];

function codeAt(lat, lon) {
  const x = (lon - origin.lon) / step, y = (lat - origin.lat) / step;
  const river = 0.38 * x + 9 * Math.sin(x / 16);
  if (Math.abs(y - river) < 2.5) return 0;
  if (y > river) return x < 18 + y * 0.22 ? 1 : 2;
  return x < -18 - y * 0.3 ? 3 : 4;
}

export class SampleDevice {
  constructor(notify, locale) {
    this.notify = notify;
    this.locale = locale;
    this.offset = 0;
    this.revision = 0;
    this.session = 0;
    this.state = "stopped";
    this.points = 0;
    this.elapsed = 0;
    this.started = null;
  }

  close() { clearInterval(this.timer); }

  dataset() {
    const wordbook = this.locale();
    return { ...dataset, title: wordbook === "en" ? "Sample map" : "サンプル地図", wordbook, wordbooks: ["ja", "en"] };
  }

  place(code) {
    if (code === 0) return { status: "out_of_coverage", code, names: [] };
    if (!zones[code - 1]) return { status: "not_found", code, names: [] };
    const { title, wordbook } = this.dataset();
    const names = [title, zones[code - 1][Number(wordbook === "en")]];
    return { status: "ok", code, names, lines: names, dataset, wordbook };
  }

  clock() { return recordingTime + this.offset * 1000; }

  logger() {
    return { state: this.state, session: this.session || null, saved: this.points, buffered: 0,
             capacity: 64, dropped: 0, fault: null, elapsed: this.elapsed,
             filename: this.session ? file.name : null, started: this.started,
             actions: this.state === "recording" ? ["pause", "stop"] :
                      this.state === "paused" ? ["resume", "stop"] : ["start"] };
  }

  snapshot(topics = ["gps", "system", "logger", "place"]) {
    const point = track[this.offset % track.length];
    const gps = { ...point, sequence: this.offset + 1, timestamp: this.clock(), age: 0, reception: "fix", fix: true };
    const system = { mode: "ble_remote", sd: "mounted", clock: this.clock(), timezone: 540, dataset, battery: 87, charging: false };
    const place = { ...this.place(codeAt(gps.lat, gps.lon)), sequence: gps.sequence };
    return Object.fromEntries(Object.entries({ gps, system, place, logger: this.logger() })
      .filter(([key]) => topics.includes(key)));
  }

  publish() {
    if (!this.topics) return;
    const state = this.snapshot(this.topics);
    for (const [topic, value] of Object.entries(state)) {
      this.notify({ event: topic === "gps" || topic === "place" ? "live." + topic : "live.state", subscription: 1,
                    data: { revision: ++this.revision, [topic]: value } });
    }
  }

  tick() {
    ++this.offset;
    if (this.state === "recording") {
      ++this.points;
      this.elapsed += 1000;
    }
    this.publish();
  }

  async exchange(line, options = {}) {
    const request = line === "/sys.info" ? { method: "sys.info" } : JSON.parse(line);
    const { method, params = {}, id = null } = request;
    const reply = result => ({ id, result });
    const error = reason => ({ id, error: { message: reason, data: { reason } } });
    switch (method) {
      case "sys.info": return reply({ major: 4, minor: 0, firmware: null, mode: "ble_remote", capabilities });
      case "live.sub":
        this.topics = params.topics;
        clearInterval(this.timer);
        this.timer = setInterval(() => this.tick(), 1000);
        return reply({ subscription: 1, interval: 1000, revision: ++this.revision, state: this.snapshot(this.topics) });
      case "live.get": return reply({ revision: ++this.revision, state: this.snapshot(params.topics) });
      case "log.set": {
        const { state, session } = params;
        if (this.state === "stopped" && state === "recording") {
          ++this.session;
          this.started = this.clock();
          this.points = this.elapsed = 0;
        } else if (session !== this.session) return error("stale_state");
        this.state = state;
        this.publish();
        return reply({ accepted: true, session: this.session });
      }
      case "cfg.get":
        return reply({ values: { logging: 1000, flush: 5000, sync: "gps", timezone: 540 } });
      case "geo.dataset": return reply(this.dataset());
      case "fs.list": return reply({ files: params.directory === "logs" ? [file] : [], continuation: null });
      case "log.point":
        if (params.file !== file.id || params.version !== version) return error("stale_state");
        return track[params.index] ? reply({ point: track[params.index] }) : error("not_found");
      case "geo.lookup": return reply({ place: this.place(codeAt(params.lat, params.lon)) });
      case "geo.names":
        if (params.dataset && (params.dataset.id !== dataset.id || params.dataset.rev !== dataset.rev)) return error("stale_state");
        for (const [index, code] of params.codes.entries()) {
          const { dataset: _, wordbook: __, ...place } = this.place(code);
          options.onIntermediate?.({ id, params: { index, place } });
        }
        return reply({ count: params.codes.length, wordbook: this.locale() });
      case "geo.rect": return reply(this.rectangle(params, options.onRectRow));
      default: return error("unsupported");
    }
  }

  mapBlock(point) {
    const square = 128, invX = 1e7 / step, invY = invX;
    const x = Math.floor(point.lon / step / square) * square;
    const y = Math.floor(point.lat / step / square) * square;
    const codes = new Uint32Array(square * square);
    for (let row = 0; row < square; ++row)
      for (let col = 0; col < square; ++col)
        codes[row * square + col] = codeAt((y + row) * step, (x + col) * step);
    return { key: x + ":" + y, x, y, width: square, height: square, invX, invY, square, codes };
  }

  rectangle({ width, height, lat, lon }, onRow) {
    const west = lon - Math.floor(width / 2) * step;
    const north = lat + Math.floor(height / 2) * step;
    const grid = { width, height, west: west * 100, north: north * 100, east: step * 100,
                   south: step * 100, dataset };
    const row = new Uint32Array(width);
    for (let y = 0; y < height; ++y) {
      for (let x = 0; x < width; ++x) row[x] = codeAt(north - y * step, west + x * step);
      onRow?.(grid, y, row);
    }
    return { cells: width * height };
  }
}
