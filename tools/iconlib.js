// Statky system icon library.
// Source: icon/svg/dark/*.svg (windows-ui icons10, single-path 512x512 icons).
// Rasterizes the icons the system UI uses into build/iconlib.bin: one alpha
// mask per icon per size, so any app can draw them in any colour.
// Also writes user/iconlib.h with an enum of the icon ids.
const fs = require('fs'), zlib = require('zlib'), path = require('path');

// name -> enum id. Order is the enum order in user/iconlib.h.
const ICONS = [
  'settings', 'monitor', 'desktop', 'window', 'hdd', 'info', 'gauge',
  'services', 'projector', 'database', 'folder', 'opened-folder', 'file',
  'document', 'file-explorer', 'arrow-left', 'arrow-right', 'arrow-up',
  'arrow-down', 'angle-left', 'angle-right', 'angle-up', 'refresh', 'search',
  'plus', 'trash', 'pencil', 'compose', 'create-new', 'copy', 'paste', 'save',
  'clock', 'calendar', 'picture', 'lock', 'shutdown', 'network', 'wifi',
  'network-tower', 'chart', 'pie-chart', 'area-chart', 'puzzle',
  'color-palette', 'sun', 'moon', 'tasks', 'list', 'home', 'explore',
  'terminal', 'filter', 'sort', 'download', 'upload', 'share', 'cross',
  'checkmark', 'minus', 'resize-diagonal', 'thermometer', 'stopwatch', 'usb',
  'printer', 'columns', 'grid', 'mouse'
];
const SIZES = [36, 24, 20];
const SS = 4; // supersampling factor

function flattenPath(d) {
  const t = d.match(/[MmLlHhVvCcSsQqTtAaZz]|-?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?/g) || [];
  const polys = []; let poly = null, x = 0, y = 0, sx = 0, sy = 0, pcx = 0, pcy = 0, prev = '', i = 0, cmd = '';
  const num = () => Number(t[i++]);
  const line = (nx, ny) => { poly.push([nx, ny]); x = nx; y = ny; };
  const cubic = (x1, y1, x2, y2, nx, ny) => {
    const s = Math.max(4, Math.min(32, Math.ceil(Math.hypot(x1 - x, y1 - y) + Math.hypot(x2 - x1, y2 - y1) + Math.hypot(nx - x2, ny - y2))));
    for (let k = 1; k <= s; k++) {
      const u = k / s, v = 1 - u;
      poly.push([v * v * v * x + 3 * v * v * u * x1 + 3 * v * u * u * x2 + u * u * u * nx,
                 v * v * v * y + 3 * v * v * u * y1 + 3 * v * u * u * y2 + u * u * u * ny]);
    }
    x = nx; y = ny;
  };
  const arc = (rx, ry, rot, large, sweep, nx, ny) => {
    if (!rx || !ry) { line(nx, ny); return; }
    rx = Math.abs(rx); ry = Math.abs(ry); const ph = rot * Math.PI / 180, cs = Math.cos(ph), sn = Math.sin(ph);
    const dx = (x - nx) / 2, dy = (y - ny) / 2, xp = cs * dx + sn * dy, yp = -sn * dx + cs * dy;
    const lam = xp * xp / (rx * rx) + yp * yp / (ry * ry); if (lam > 1) { const q = Math.sqrt(lam); rx *= q; ry *= q; }
    const n = rx * rx * ry * ry - rx * rx * yp * yp - ry * ry * xp * xp, dn = rx * rx * yp * yp + ry * ry * xp * xp;
    const co = (large !== sweep ? 1 : -1) * Math.sqrt(Math.max(0, n / dn));
    const cxp = co * rx * yp / ry, cyp = -co * ry * xp / rx;
    const cx = cs * cxp - sn * cyp + (x + nx) / 2, cy = sn * cxp + cs * cyp + (y + ny) / 2;
    const ang = (ux, uy, vx, vy) => Math.atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    const a1 = ang(1, 0, (xp - cxp) / rx, (yp - cyp) / ry);
    let da = ang((xp - cxp) / rx, (yp - cyp) / ry, (-xp - cxp) / rx, (-yp - cyp) / ry);
    if (!sweep && da > 0) da -= 2 * Math.PI; if (sweep && da < 0) da += 2 * Math.PI;
    const s = Math.max(2, Math.ceil(Math.abs(da) / (Math.PI / 12)));
    for (let k = 1; k <= s; k++) { const a = a1 + da * k / s; poly.push([cx + cs * rx * Math.cos(a) - sn * ry * Math.sin(a), cy + sn * rx * Math.cos(a) + cs * ry * Math.sin(a)]); }
    x = nx; y = ny;
  };
  for (;;) {
    if (i >= t.length) break;
    if (/[A-Za-z]/.test(t[i])) cmd = t[i++];
    const rel = cmd === cmd.toLowerCase(), C = cmd.toUpperCase();
    if (C === 'Z') { if (poly) { poly.push([sx, sy]); x = sx; y = sy; } prev = 'Z'; continue; }
    if (C === 'M') { const nx = num(), ny = num(); if (rel) { x += nx; y += ny; } else { x = nx; y = ny; } sx = x; sy = y; poly = [[x, y]]; polys.push(poly); prev = 'M'; cmd = rel ? 'l' : 'L'; continue; }
    if (C === 'L') { const nx = num(), ny = num(); line(rel ? x + nx : nx, rel ? y + ny : ny); prev = 'L'; continue; }
    if (C === 'H') { const nx = num(); line(rel ? x + nx : nx, y); prev = 'H'; continue; }
    if (C === 'V') { const ny = num(); line(x, rel ? y + ny : ny); prev = 'V'; continue; }
    if (C === 'C') { const a = num(), b = num(), c = num(), e = num(), f = num(), g = num(); const x1 = rel ? x + a : a, y1 = rel ? y + b : b, x2 = rel ? x + c : c, y2 = rel ? y + e : e, nx = rel ? x + f : f, ny = rel ? y + g : g; cubic(x1, y1, x2, y2, nx, ny); pcx = x2; pcy = y2; prev = 'C'; continue; }
    if (C === 'S') { const c = num(), e = num(), f = num(), g = num(); const x1 = prev === 'C' || prev === 'S' ? 2 * x - pcx : x, y1 = prev === 'C' || prev === 'S' ? 2 * y - pcy : y; const x2 = rel ? x + c : c, y2 = rel ? y + e : e, nx = rel ? x + f : f, ny = rel ? y + g : g; cubic(x1, y1, x2, y2, nx, ny); pcx = x2; pcy = y2; prev = 'S'; continue; }
    if (C === 'Q') { const a = num(), b = num(), nx0 = num(), ny0 = num(); const qx = rel ? x + a : a, qy = rel ? y + b : b, nx = rel ? x + nx0 : nx0, ny = rel ? y + ny0 : ny0; cubic(x + 2 * (qx - x) / 3, y + 2 * (qy - y) / 3, nx + 2 * (qx - nx) / 3, ny + 2 * (qy - ny) / 3, nx, ny); pcx = qx; pcy = qy; prev = 'Q'; continue; }
    if (C === 'T') { const nx0 = num(), ny0 = num(); const qx = prev === 'Q' || prev === 'T' ? 2 * x - pcx : x, qy = prev === 'Q' || prev === 'T' ? 2 * y - pcy : y; const nx = rel ? x + nx0 : nx0, ny = rel ? y + ny0 : ny0; cubic(x + 2 * (qx - x) / 3, y + 2 * (qy - y) / 3, nx + 2 * (qx - nx) / 3, ny + 2 * (qy - ny) / 3, nx, ny); pcx = qx; pcy = qy; prev = 'T'; continue; }
    if (C === 'A') { const rx = num(), ry = num(), rot = num(), large = num(), sweep = num(), nx0 = num(), ny0 = num(); arc(rx, ry, rot, !!large, !!sweep, rel ? x + nx0 : nx0, rel ? y + ny0 : ny0); prev = 'A'; continue; }
    i++;
  }
  return polys;
}

// Nonzero-winding scanline coverage of one icon at `size` pixels, edges in
// the SVG's 512-unit view box, supersampled SSxSS per pixel.
function raster(polys, size) {
  const W = size * SS, S = W / 512;
  const edges = [];
  for (const p of polys) for (let k = 1; k < p.length; k++) {
    const a = p[k - 1], b = p[k];
    if (a[1] !== b[1]) edges.push([a[0] * S, a[1] * S, b[0] * S, b[1] * S]);
  }
  const cov = new Uint8Array(size * size);
  const xs = [];
  for (let py = 0; py < size; py++) {
    const row = [];
    for (let sy = 0; sy < SS; sy++) {
      const y = py * SS + sy + 0.5;
      xs.length = 0;
      for (const e of edges) {
        const [x0, y0, x1, y1] = e;
        if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y))
          xs.push([x0 + (y - y0) * (x1 - x0) / (y1 - y0), y1 > y0 ? 1 : -1]);
      }
      xs.sort((a, b) => a[0] - b[0]);
      row.push(xs.slice());
    }
    for (let px = 0; px < size; px++) {
      let n = 0;
      for (let sx = 0; sx < SS; sx++) {
        const x = px * SS + sx + 0.5;
        for (const r of row) {
          let w = 0;
          for (const [cx, d] of r) { if (cx <= x) w += d; else break; }
          if (w !== 0) n++;
        }
      }
      cov[py * size + px] = Math.round(255 * n / (SS * SS));
    }
  }
  return cov;
}

const dir = path.join('icon', 'svg', 'dark');
const out = [];
const count = ICONS.length;
const hdrSize = 4 + count * 28;
let off = hdrSize;
const masks = [];
const have = new Set(fs.readdirSync(dir).filter(f => f.endsWith('.svg')).map(f => f.slice(8, -4)));
for (const name of ICONS) {
  if (!have.has(name)) throw new Error('icon missing from library: ' + name);
  const svg = fs.readFileSync(path.join(dir, 'icons10-' + name + '.svg'), 'utf8');
  const m = svg.match(/<path[^>]*\sd="([^"]+)"/);
  if (!m) throw new Error('no path in ' + name);
  const polys = flattenPath(m[1]);
  for (const size of SIZES) masks.push([name, size, raster(polys, size)]);
}

// File format: u32 count; count * (char name[24], u32 maskOffset);
// masks: for each icon, SIZES order (48, 36, 24, 20), size*size alpha bytes.
const buf = Buffer.alloc(off + masks.reduce((a, m) => a + m[2].length, 0));
buf.writeUInt32LE(count, 0);
ICONS.forEach((name, i) => {
  buf.write(name, 4 + i * 28, 24, 'ascii');
  buf.writeUInt32LE(off, 4 + i * 28 + 24);
  for (const s of SIZES) { const k = masks.find(m => m[0] === name && m[1] === s); k[2].forEach(v => buf[off++] = v); }
});
fs.writeFileSync('build/iconlib.bin', buf);

let h = '// Generated by tools/iconlib.js — icon ids of build/iconlib.bin.\n#pragma once\nenum {\n';
ICONS.forEach((name, i) => { h += '    IL_' + name.toUpperCase().replace(/[^A-Z0-9]/g, '_') + '=' + i + ',\n'; });
h += '    IL_COUNT=' + count + '\n};\n';
fs.writeFileSync('user/iconlib.h', h);

// Optional contact sheet for choosing icons: node tools/iconlib.js --preview
if (process.argv.includes('--preview')) {
  const cell = 64, cols = 10, rows = Math.ceil(count / cols);
  const W = cols * cell, H = rows * cell, img = Buffer.alloc(W * H * 3, 255);
  ICONS.forEach((name, i) => {
    const cov = masks.find(m => m[0] === name && m[1] === 36)[2];
    const ox = (i % cols) * cell + 8, oy = Math.floor(i / cols) * cell + 8;
    for (let y = 0; y < 36; y++) for (let x = 0; x < 36; x++) {
      const a = cov[y * 36 + x] / 255; if (!a) continue;
      const k = ((oy + y) * W + ox + x) * 3;
      img[k] = Math.round(255 * (1 - a) + 0x25 * a); img[k + 1] = Math.round(255 * (1 - a) + 0x63 * a); img[k + 2] = Math.round(255 * (1 - a) + 0xeb * a);
    }
  });
  const crc = b => { let c, t = []; for (let n = 0; n < 256; n++) { c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } let r = 0xffffffff; for (const v of b) r = t[(r ^ v) & 255] ^ (r >>> 8); return (r ^ 0xffffffff) >>> 0; };
  const chunk = (name, data) => { const b = Buffer.alloc(data.length + 12); b.writeUInt32BE(data.length); b.write(name, 4); data.copy(b, 8); b.writeUInt32BE(crc(b.subarray(4, -4)), b.length - 4); return b; };
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(W, 0); ihdr.writeUInt32BE(H, 4); ihdr[8] = 8; ihdr[9] = 2;
  const raw = Buffer.alloc((W * 3 + 1) * H);
  for (let y = 0; y < H; y++) img.copy(raw, y * (W * 3 + 1) + 1, y * W * 3, (y + 1) * W * 3);
  fs.writeFileSync('build/iconlib-preview.png', Buffer.concat([Buffer.from('89504e470d0a1a0a', 'hex'), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]));
}
console.log(count + ' icons, ' + buf.length + ' bytes -> build/iconlib.bin');
