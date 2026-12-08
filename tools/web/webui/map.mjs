export class BoundaryMap {
  constructor(canvas) {
    this.canvas = canvas;
    this.context = canvas.getContext("2d");
    this.grid = null;
    this.rows = 0;
    this.point = null;
  }

  begin(width, height) {
    this.canvas.width = width;
    this.canvas.height = height;
    this.grid = null;
    this.rows = 0;
    this.codes = new Uint32Array(width * height);
    this.image = this.context.createImageData(width, height);
    this.canvas.hidden = false;
  }

  clear() {
    this.grid = null;
    this.rows = 0;
    this.image = null;
    this.codes = null;
    this.canvas.hidden = true;
  }

  append(grid, y, codes) {
    const { width, height } = this.canvas;
    if (grid.width !== width || grid.height !== height || y !== this.rows || codes.length !== width)
      throw new Error("地図の行または寸法が一致しません");
    if (y === 0) this.grid = grid;

    let index = y * width;
    for (let x = 0; x < width; ++x, ++index) {
      const code = codes[x];
      this.codes[index] = code;
      const boundary = (x > 0 && code !== codes[x - 1]) ||
                       (y > 0 && code !== this.codes[index - width]);
      const offset = index * 4;
      this.image.data[offset] = boundary ? 147 : code ? 35 : 19;
      this.image.data[offset + 1] = boundary ? 200 : code ? 58 : 29;
      this.image.data[offset + 2] = boundary ? 192 : code ? 58 : 32;
      this.image.data[offset + 3] = 255;
    }
    ++this.rows;
    this.scheduleDraw();
  }

  locate(point) {
    this.point = point;
    this.scheduleDraw();
  }

  position() {
    if (!this.grid || !Number.isInteger(this.point?.lat) || !Number.isInteger(this.point?.lon)) return null;
    const { west, north, east, south, width, height } = this.grid;
    const x = Math.round((this.point.lon * 100 - west) / east);
    const y = Math.round((north - this.point.lat * 100) / south);
    return x >= 0 && x < width && y >= 0 && y < height ? { x, y } : null;
  }

  codeAt(event) {
    if (!this.grid || this.rows !== this.grid.height) return null;
    const bounds = this.canvas.getBoundingClientRect();
    const x = Math.floor((event.clientX - bounds.left) * this.grid.width / bounds.width);
    const y = Math.floor((event.clientY - bounds.top) * this.grid.height / bounds.height);
    if (x < 0 || x >= this.grid.width || y < 0 || y >= this.grid.height) return null;
    return this.codes[y * this.grid.width + x];
  }

  scheduleDraw() {
    if (this.scheduled || !this.image) return;
    this.scheduled = true;
    requestAnimationFrame(() => {
      this.scheduled = false;
      if (!this.image) return;
      this.context.putImageData(this.image, 0, 0);
      const cursor = this.position();
      if (!cursor || cursor.y >= this.rows) return;
      const { x, y } = cursor;
      this.context.fillStyle = "#142025";
      this.context.fillRect(x - 4, y - 4, 9, 9);
      this.context.fillStyle = "#63f0df";
      this.context.fillRect(x - 3, y, 7, 1);
      this.context.fillRect(x, y - 3, 1, 7);
    });
  }
}
