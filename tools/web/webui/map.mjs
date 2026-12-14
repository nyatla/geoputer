const colors = [
  [166, 209, 184], [209, 204, 163], [165, 199, 219], [212, 180, 188],
  [190, 182, 213], [230, 194, 156], [164, 206, 202], [196, 205, 155],
];
const unknownColor = [25, 35, 37], boundaryColor = [75, 91, 92];
const outsideColor = [43, 68, 75], selectedColor = [255, 218, 116];
const steps = [1, 2, 4];
const limit = (value, min, max) => Math.max(min, Math.min(max, value));
const resolution = 1e7;

export class BoundaryMap {
  constructor(canvas) {
    this.canvas = canvas;
    this.context = canvas.getContext("2d");
    this.raster = document.createElement("canvas");
    this.rasterContext = this.raster.getContext("2d");
    this.revision = 0;
    this.clear();
  }

  get step() { return steps[this.zoom]; }

  get displaySize() {
    const width = this.canvas.parentElement.clientWidth;
    return { width, height: Math.round(width * 2 / 3) };
  }

  get viewSize() {
    const display = this.displaySize;
    const maxWidth = this.rectangleLimit / this.step;
    if (display.width <= maxWidth) return display;
    const width = Math.floor(maxWidth);
    return { width, height: Math.round(width * 2 / 3) };
  }

  clear() {
    ++this.revision;
    this.grid = this.image = this.codes = this.known = null;
    this.point = this.center = this.dragCenter = null;
    this.follow = true;
    this.zoom = this.retryAt = 0;
    this.rectangleLimit = Infinity;
    this.dirty = false;
    this.selected = null;
    this.track = [];
    this.canvas.hidden = true;
    this.raster.width = this.raster.height = 0;
  }

  replace({ grid, codes, known }) {
    if (!this.image || this.image.width !== grid.width || this.image.height !== grid.height) {
      this.raster.width = grid.width;
      this.raster.height = grid.height;
      this.image = this.rasterContext.createImageData(grid.width, grid.height);
    }
    this.grid = grid;
    this.codes = codes;
    this.known = known;
    this.canvas.hidden = false;
    this.paint();
  }

  paintRow(y) {
    const { width } = this.grid;
    const data = this.image.data;
    for (let x = 0, index = y * width; x < width; ++x, ++index) {
      const code = this.codes[index];
      const unknown = this.known && !this.known[index];
      const boundary = !unknown &&
        ((x && (!this.known || this.known[index - 1]) && code !== this.codes[index - 1]) ||
         (y && (!this.known || this.known[index - width]) && code !== this.codes[index - width]));
      const rgb = unknown ? unknownColor : boundary ? boundaryColor : code === 0 ? outsideColor :
        code === this.selected ? selectedColor : colors[(Math.imul(code, 0x9e3779b1) >>> 25) % colors.length];
      const offset = index * 4;
      data[offset] = rgb[0];
      data[offset + 1] = rgb[1];
      data[offset + 2] = rgb[2];
      data[offset + 3] = 255;
    }
  }

  paint() {
    for (let y = 0; y < this.grid.height; ++y) this.paintRow(y);
    this.rasterContext.putImageData(this.image, 0, 0);
    this.scheduleDraw();
  }

  highlight(code) {
    if (this.selected === code) return;
    this.selected = code;
    if (this.image) this.paint();
  }

  locate(point) {
    const moved = this.point?.lat !== point?.lat || this.point?.lon !== point?.lon;
    this.point = point;
    if (moved) this.scheduleDraw();
  }

  projection(center = this.dragCenter ?? this.center) {
    if (!this.grid || !center) return null;
    const { width, height } = this.displaySize;
    if (!width || !height) return null;
    const cells = this.viewSize;
    const step = this.step / (this.grid.step ?? 1);
    const east = this.grid.east * step * cells.width / width;
    const south = this.grid.south * step * cells.height / height;
    return { width, height, east, south,
      left: center.lon * 100 - width * east / 2, top: center.lat * 100 + height * south / 2 };
  }

  position(point = this.point, clip = true, view = this.projection()) {
    if (!view || !Number.isInteger(point?.lat) || !Number.isInteger(point?.lon)) return null;
    const x = (point.lon * 100 - view.left) / view.east;
    const y = (view.top - point.lat * 100) / view.south;
    return !clip || (x >= 0 && x < view.width && y >= 0 && y < view.height) ? { x, y } : null;
  }

  codeAtPoint(point) {
    if (!this.grid || !point) return null;
    const { west, north, east, south, width, height } = this.grid;
    const x = Math.round((point.lon * 100 - west) / east);
    const y = Math.round((north - point.lat * 100) / south);
    if (x < 0 || x >= width || y < 0 || y >= height) return null;
    const index = y * width + x;
    return !this.known || this.known[index] ? this.codes[index] : null;
  }

  codeAt(event) {
    const view = this.projection();
    if (!view) return null;
    const bounds = this.canvas.getBoundingClientRect();
    const x = (event.clientX - bounds.left) * view.width / bounds.width;
    const y = (event.clientY - bounds.top) * view.height / bounds.height;
    if (x < 0 || x >= view.width || y < 0 || y >= view.height) return null;
    return this.codeAtPoint({ lon: (view.left + x * view.east) / 100, lat: (view.top - y * view.south) / 100 });
  }

  pannedCenter(dx, dy, start, view) {
    return {
      lon: limit(Math.round(start.lon - dx * view.east / 100), -180 * resolution, 180 * resolution),
      lat: limit(Math.round(start.lat + dy * view.south / 100), -90 * resolution, 90 * resolution),
    };
  }

  zoomBy(delta) {
    const zoom = limit(this.zoom + delta, 0, steps.length - 1);
    if (zoom === this.zoom) return false;
    this.zoom = zoom;
    return true;
  }

  scheduleDraw() {
    if (this.scheduled || !this.image) return;
    this.scheduled = true;
    requestAnimationFrame(() => {
      this.scheduled = false;
      this.draw();
    });
  }

  draw() {
    const view = this.projection();
    if (!view) return;
    const { width, height, left, top, east, south } = view;
    const ratio = window.devicePixelRatio || 1;
    const pixelWidth = Math.round(width * ratio), pixelHeight = Math.round(height * ratio);
    if (this.canvas.width !== pixelWidth) this.canvas.width = pixelWidth;
    if (this.canvas.height !== pixelHeight) this.canvas.height = pixelHeight;
    const ctx = this.context;
    ctx.setTransform(pixelWidth / width, 0, 0, pixelHeight / height, 0, 0);
    ctx.imageSmoothingEnabled = false;
    ctx.fillStyle = "#192325";
    ctx.fillRect(0, 0, width, height);

    const grid = this.grid;
    const x = (grid.west - grid.east / 2 - left) / east;
    const y = (top - grid.north - grid.south / 2) / south;
    ctx.drawImage(this.raster, x, y, grid.width * grid.east / east, grid.height * grid.south / south);

    this.drawTrack(view);
    const cursor = this.position(this.point, true, view);
    if (!cursor) return;
    const cx = Math.round(cursor.x), cy = Math.round(cursor.y);
    ctx.fillStyle = "#142025";
    ctx.fillRect(cx - 4, cy - 4, 9, 9);
    ctx.fillStyle = "#63f0df";
    ctx.fillRect(cx - 3, cy, 7, 1);
    ctx.fillRect(cx, cy - 3, 1, 7);
  }

  drawTrack(view) {
    if (this.track.length < 2) return;
    const ctx = this.context;
    ctx.beginPath();
    let first = true;
    for (const point of this.track) {
      const pixel = this.position(point, false, view);
      if (!pixel) continue;
      if (first) ctx.moveTo(pixel.x, pixel.y);
      else ctx.lineTo(pixel.x, pixel.y);
      first = false;
    }
    ctx.strokeStyle = "#154d9c";
    ctx.lineWidth = 2;
    ctx.stroke();
  }
}

export function bindMapControls(map, update, select) {
  const { canvas } = map;
  const pointers = new Map();
  let start, distance, moved = false;
  let previousWidth = 0;
  const resize = () => {
    const { width } = map.displaySize;
    if (width && width !== previousWidth && map.grid) update();
    if (width) previousWidth = width;
    map.scheduleDraw();
  };
  new ResizeObserver(resize).observe(canvas.parentElement);
  window.addEventListener("resize", resize);
  const span = () => {
    const [a, b] = pointers.values();
    return Math.hypot(a.x - b.x, a.y - b.y);
  };
  canvas.addEventListener("pointerdown", event => {
    const view = map.projection();
    if (!view || pointers.size === 2 || event.button !== 0) return;
    canvas.setPointerCapture?.(event.pointerId);
    pointers.set(event.pointerId, { x: event.clientX, y: event.clientY });
    if (pointers.size === 1) {
      start = { x: event.clientX, y: event.clientY, center: map.center, view };
      moved = false;
    } else {
      distance = span();
      moved = true;
      map.dragCenter = null;
      map.scheduleDraw();
    }
  });
  canvas.addEventListener("pointermove", event => {
    if (!pointers.has(event.pointerId)) return;
    pointers.set(event.pointerId, { x: event.clientX, y: event.clientY });
    if (pointers.size === 2) {
      const current = span();
      if (distance && Math.abs(current - distance) >= distance * .25) {
        if (map.zoomBy(current > distance ? -1 : 1)) update();
        distance = current;
      }
    } else if (!distance) {
      const dx = event.clientX - start.x, dy = event.clientY - start.y;
      if (moved || Math.hypot(dx, dy) >= 4) {
        moved = true;
        map.dragCenter = map.pannedCenter(dx, dy, start.center, start.view);
        map.scheduleDraw();
      }
    }
  });
  const end = event => {
    if (!pointers.has(event.pointerId)) return;
    const dx = event.clientX - start.x, dy = event.clientY - start.y;
    if (!distance && event.type === "pointerup" && (moved || Math.hypot(dx, dy) >= 4)) {
      moved = true;
      map.follow = false;
      map.center = map.pannedCenter(dx, dy, start.center, start.view);
      update();
    }
    pointers.delete(event.pointerId);
    if (!pointers.size) distance = 0;
    map.dragCenter = null;
    map.scheduleDraw();
  };
  for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) canvas.addEventListener(type, end);
  canvas.addEventListener("click", event => {
    if (!moved) select(event);
    moved = false;
  });
  canvas.addEventListener("wheel", event => {
    if (!map.grid) return;
    event.preventDefault();
    if (event.deltaY && map.zoomBy(event.deltaY > 0 ? 1 : -1)) update();
  }, { passive: false });
}
