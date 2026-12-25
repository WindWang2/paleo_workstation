// P0 spike：从 prototype/workspace-first/geo.js 生成 QGIS 演示图层 GeoJSON。
// 用法：node spikes/ui-shell/data/gen_geojson.mjs
// 输出写进本目录：facies / patches / wells / contours / survey / grains。
// 坐标：world x = 462000 + px*18，y = 2468000 - py*18（px 为原型像素坐标，EPSG:32650）。
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, '..', '..', '..');
const src = readFileSync(join(root, 'prototype/workspace-first/geo.js'), 'utf8');

// geo.js 是绘制原型：Path2D/document/canvas 只是画布胶水。几何真源是 ids 栅格
// （CELL=2 的分类网格）与 horizon()。这里在 IIFE 末尾缝合一个导出，原逻辑逐字跑。
const anchor = 'window.GeoWorkspace = {';
if (!src.includes(anchor)) throw new Error('geo.js export anchor not found');
const instrumented = src.replace(
  anchor,
  `Object.assign(window, { __ids: ids, __patches: patches, __wells: wells, ` +
    `__facies: facies, __clusters: clusters, __survey: survey, __horizon: horizon, ` +
    `__inside: inside, __grains: grains, __COLS: COLS, __ROWS: ROWS, __CELL: CELL, ` +
    `__east0: east0, __north0: north0, __metres: metres, __W: W, __H: H }); ${anchor}`
);

// Path2D 只需要是被调用的记号——导出在 Path2D 建立前就缝合？不：instrumented
// 代码在 IIFE 内、Path2D 对象建立之后执行导出；但 IIFE 顶层需要 Path2D 可构造。
class Path2D {
  moveTo() {}
  lineTo() {}
  quadraticCurveTo() {}
  bezierCurveTo() {}
  closePath() {}
}
const window = { devicePixelRatio: 1 };
const document = { createElement: () => ({ getContext: () => ({ createImageData: () => ({ data: [] }) }) }) };
eval(instrumented);

const { __ids: ids, __patches: patches, __wells: wells, __facies: facies,
        __clusters: clusters, __survey: survey, __horizon: horizon,
        __inside: inside, __grains: grains,
        __COLS: COLS, __ROWS: ROWS, __CELL: CELL,
        __east0: east0, __north0: north0 } = window;

const W2E = (x) => east0 + x * 18;
const P2N = (y) => north0 - y * 18;
// 顶点坐标为栅格角点（像素坐标），转世界坐标。栅格步长 36m、Chaikin 后最小
// 9m——坐标一律取整米；等值线是插值结果，保 1 位小数。
const pt = (x, y) => [Math.round(W2E(x)), Math.round(P2N(y))];
const pt1 = (x, y) => [Math.round(W2E(x) * 10) / 10, Math.round(P2N(y) * 10) / 10];

// ---- 栅格多边形化：沿键值不同的边界发有向边（区域在行进方向右侧），
// 顶点处优先右转把边缝成闭合环；环按 shoelace 符号分外环/孔，孔就近挂外环。
function ringsFor(keyAt) {
  // edges: Map<"x,y", Array<[x,y]>> 起点→终点
  const out = new Map();
  const emit = (x1, y1, x2, y2) => {
    const k = `${x1},${y1}`;
    if (!out.has(k)) out.set(k, []);
    out.get(k).push([x2, y2]);
  };
  for (let cy = 0; cy < ROWS; cy++) {
    for (let cx = 0; cx < COLS; cx++) {
      const k = keyAt(cx, cy);
      if (k === null || k === undefined) continue;
      const x = cx * CELL, y = cy * CELL, x1 = x + CELL, y1 = y + CELL;
      if (keyAt(cx, cy - 1) !== k) emit(x, y, x1, y);            // 上缘 →东
      if (keyAt(cx + 1, cy) !== k) emit(x1, y, x1, y1);          // 右缘 →南
      if (keyAt(cx, cy + 1) !== k) emit(x1, y1, x, y1);          // 下缘 →西
      if (keyAt(cx - 1, cy) !== k) emit(x, y1, x, y);            // 左缘 →北
    }
  }
  const rings = [];
  const used = new Map(); // start -> Set<endIndex 用完后删>
  for (const [start, ends] of out) used.set(start, new Set(ends.map((_, i) => i)));
  const dir = (a, b) => [Math.sign(b[0] - a[0]), Math.sign(b[1] - a[1])];
  const turnScore = (din, dout) => {
    // 右转（屏坐 y 向下）：(dx,dy)→(-dy,dx)
    const r = [-din[1], din[0]];
    if (dout[0] === r[0] && dout[1] === r[1]) return 0;          // 右转
    if (dout[0] === din[0] && dout[1] === din[1]) return 1;      // 直行
    if (dout[0] === -r[0] && dout[1] === -r[1]) return 2;        // 左转
    return 3;                                                    // 回退
  };
  for (const [startKey, ends] of out) {
    const startList = used.get(startKey);
    for (let i0 = 0; i0 < ends.length; i0++) {
      if (!startList.has(i0)) continue;
      const ring = [];
      let cur = startKey.split(',').map(Number);
      let next = ends[i0];
      startList.delete(i0);
      ring.push(cur);
      let din = dir(cur, next);
      while (true) {
        ring.push(next);
        if (next[0] === ring[0][0] && next[1] === ring[0][1]) break;
        const key = `${next[0]},${next[1]}`;
        const candEnds = out.get(key) || [];
        const candUsed = used.get(key);
        let best = -1, bestScore = 4;
        for (let i = 0; i < candEnds.length; i++) {
          if (!candUsed.has(i)) continue;
          const d = turnScore(din, dir(next, candEnds[i]));
          if (d < bestScore) { bestScore = d; best = i; }
        }
        if (best < 0) throw new Error(`open ring at ${key}`);
        const dest = candEnds[best];
        candUsed.delete(best);
        din = dir(next, dest);
        cur = next;
        next = dest;
      }
      ring.pop(); // 闭合点与首点重复
      rings.push(ring);
    }
  }
  return rings;
}

function signedArea(ring) {
  let a = 0;
  for (let i = 0; i < ring.length; i++) {
    const [x1, y1] = ring[i], [x2, y2] = ring[(i + 1) % ring.length];
    a += x1 * y2 - x2 * y1;
  }
  return a / 2;
}

function pointInRing(p, ring) {
  let ok = false;
  for (let i = 0, j = ring.length - 1; i < ring.length; j = i++) {
    const [xi, yi] = ring[i], [xj, yj] = ring[j];
    if (yi > p[1] !== yj > p[1] && p[0] < ((xj - xi) * (p[1] - yi)) / (yj - yi) + xi) ok = !ok;
  }
  return ok;
}

// 组装：外环 + 就近内环 → GeoJSON Polygon 坐标（世界系，像素环入参）。
function polygonsFromRings(rings) {
  const ext = [], holes = [];
  for (const r of rings) (signedArea(r) > 0 ? ext : holes).push(r);
  return ext.map((e) => {
    const polys = [e.map(([x, y]) => pt(x, y))];
    for (const h of holes) {
      if (h[0] && pointInRing(h[0], e)) polys.push(h.map(([x, y]) => pt(x, y)));
    }
    return polys;
  });
}

// Chaikin 一轮：每个角点替换为相邻边的 1/4、3/4 点（轻平滑，不缩面积观感）。
function chaikin(ring) {
  const out = [];
  const n = ring.length;
  for (let i = 0; i < n; i++) {
    const [x1, y1] = ring[i], [x2, y2] = ring[(i + 1) % n];
    out.push([x1 * 0.75 + x2 * 0.25, y1 * 0.75 + y2 * 0.25]);
    out.push([x1 * 0.25 + x2 * 0.75, y1 * 0.25 + y2 * 0.75]);
  }
  return out;
}

// 折线化简（环，像素坐标）：先去共线中点，再 Douglas-Peucker。
// 容差单位 px；1px = 18m。0.8px（14.4m）只压栅格锯齿，不动大走向。
function simplifyRing(ring, tolPx) {
  const pts = ring;
  const collinear = pts.filter((_, i) => {
    const a = pts[(i + pts.length - 1) % pts.length];
    const b = pts[i];
    const c = pts[(i + 1) % pts.length];
    const cross = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    return Math.abs(cross) > 1e-9;
  });
  const keep = new Array(collinear.length).fill(false);
  const rdp = (lo, hi) => {
    if (hi <= lo + 1) return;
    const [x1, y1] = collinear[lo], [x2, y2] = collinear[hi];
    const dx = x2 - x1, dy = y2 - y1;
    const len2 = dx * dx + dy * dy;
    let best = -1, bestD = tolPx;
    for (let i = lo + 1; i < hi; i++) {
      const [px, py] = collinear[i];
      const d = len2 ? Math.abs((py - y1) * dx - (px - x1) * dy) / Math.sqrt(len2)
                     : Math.hypot(px - x1, py - y1);
      if (d > bestD) { bestD = d; best = i; }
    }
    if (best > 0) { keep[best] = true; rdp(lo, best); rdp(best, hi); }
  };
  keep[0] = keep[collinear.length - 1] = true;
  rdp(0, collinear.length - 1);
  const out = collinear.filter((_, i) => keep[i]);
  return out.length >= 3 ? out : collinear;
}

function fc(features) {
  return { type: 'FeatureCollection', features };
}
function polygonFeature(coords, props) {
  return { type: 'Feature', properties: props, geometry: { type: 'Polygon', coordinates: coords } };
}
function multiPolygonFeature(coords, props) {
  return { type: 'Feature', properties: props, geometry: { type: 'MultiPolygon', coordinates: coords } };
}

const out = [];

// ---- facies：按相溶解（同一相连通域一个 Polygon，轻平滑），属性带相名/色/编码。
const patchFacies = patches.map((p) => p.facies);
const faciesAt = (cx, cy) => {
  if (cx < 0 || cy < 0 || cx >= COLS || cy >= ROWS) return null;
  const id = ids[cy * COLS + cx];
  return id ? patchFacies[id - 1] : null;
};
const faciesSymbols = Object.fromEntries(facies.map((f) => [f.key, f]));
const faciesGroups = new Map();
// 先把每个相的边界环收集齐，再按相名聚合 dissolve。
{
  const byFacies = new Map();
  for (let cy = 0; cy < ROWS; cy++)
    for (let cx = 0; cx < COLS; cx++) {
      const f = faciesAt(cx, cy);
      if (f) (byFacies.get(f) ?? byFacies.set(f, []).get(f)).push([cx, cy]);
    }
  // 逐相多边形化：单相栅格 key = 是否属于该相。
  for (const f of facies) {
    const cells = byFacies.get(f.key) || [];
    if (!cells.length) continue;
    const set = new Set(cells.map(([x, y]) => y * COLS + x));
    const rings = ringsFor((cx, cy) =>
      cx >= 0 && cy >= 0 && cx < COLS && cy < ROWS && set.has(cy * COLS + cx) ? f.key : null);
    const polys = polygonsFromRings(rings.map((r) => simplifyRing(chaikin(r), 0.8)));
    faciesGroups.set(f.key, polys);
  }
}
out.push(['facies.geojson', fc([...faciesGroups].map(([key, polys]) =>
  multiPolygonFeature(polys, {
    facies: key,
    name: faciesSymbols[key]?.name || key,
    color: faciesSymbols[key]?.color || '#D5D9D5',
  })))]);

// ---- patches：逐图斑多边形（带相属性），平滑同 facies。
const patchAt = (cx, cy) => {
  if (cx < 0 || cy < 0 || cx >= COLS || cy >= ROWS) return null;
  return ids[cy * COLS + cx] || null;
};
out.push(['patches.geojson', fc(patches.map((p, i) => {
  const id = i + 1;
  const rings = ringsFor((cx, cy) => {
    const k = patchAt(cx, cy);
    return k === id ? id : null;
  });
  const polys = polygonsFromRings(rings.map((r) => simplifyRing(chaikin(r), 0.8)));
  return multiPolygonFeature(polys, {
    patch: p.id,
    facies: p.facies,
    name: faciesSymbols[p.facies]?.name || p.facies,
    cluster: p.cluster,
    area_km2: p.areaKm2,
  });
}))]);

// ---- wells：点 + 井名/相/图斑。
out.push(['wells.geojson', fc(wells.map((w) => ({
  type: 'Feature',
  properties: { name: w.name, facies: w.facies, patch: w.patchId, cluster: w.cluster },
  geometry: { type: 'Point', coordinates: pt(w.x, w.y) },
})))]);

// ---- contours：步长 9px 的 marching squares（与 geo.js 同参数），level 属性单位 m。
{
  const step = 9;
  const segs = new Map(); // level -> segments
  for (let y = 0; y < 704; y += step)
    for (let x = 0; x < 1000; x += step) {
      if (!inside(x + step / 2, y + step / 2)) continue;
      const pts = [[x, y], [x + step, y], [x + step, y + step], [x, y + step]];
      const v = pts.map(([u, w]) => horizon(u, w));
      const lo = Math.min(...v), hi = Math.max(...v);
      for (let level = Math.ceil(lo / 5) * 5; level <= hi; level += 5) {
        const hits = [];
        for (let i = 0; i < 4; i++) {
          const j = (i + 1) % 4;
          if ((v[i] < level) === (v[j] < level)) continue;
          const t = (level - v[i]) / (v[j] - v[i]);
          hits.push([pts[i][0] + (pts[j][0] - pts[i][0]) * t,
                     pts[i][1] + (pts[j][1] - pts[i][1]) * t]);
        }
        for (let i = 1; i < hits.length; i += 2)
          (segs.get(level) ?? segs.set(level, []).get(level)).push([hits[i - 1], hits[i]]);
      }
    }
  out.push(['contours.geojson', fc([...segs.entries()].map(([level, lines]) => ({
    type: 'Feature',
    properties: { level, major: level % 20 === 0 },
    geometry: { type: 'MultiLineString', coordinates: lines.map((s) => s.map(([x, y]) => pt1(x, y))) },
  })))]);
}

// ---- survey：工区外轮廓。
out.push(['survey.geojson', fc([polygonFeature(
  [[...survey, survey[0]].map(([x, y]) => pt(x, y))],
  { name: '工区边界' })])]);

// ---- grains：沉积韵律小刻度（与 geo.js 的 grainPath 同笔触）。
{
  const strokes = [];
  for (const g of grains) {
    const x = g.x, y = g.y;
    if (g.facies === 'bar') {
      strokes.push([[x - 2.7, y + 0.5], [x, y - 1.3], [x + 2.7, y + 0.5]]);
      strokes.push([[x - 1.6, y + 1.8], [x + 1.2, y + 1.8]]);
    } else if (g.facies === 'channel') {
      strokes.push([[x - 2.8, y + 1.2], [x + 1, y - 0.8]]);
      strokes.push([[x - 0.8, y + 1.6], [x + 2.2, y + 0.1]]);
    } else if (g.facies === 'sand') {
      strokes.push([[x - 2.4, y], [x - 0.9, y]]);
      strokes.push([[x + 0.5, y + 1.4], [x + 1.2, y + 1.4]]);
    } else if (g.facies === 'bay') {
      strokes.push([[x - 2.4, y], [x - 0.4, y - 1.4], [x + 0.3, y + 1.5], [x + 2.8, y]]);
    } else {
      strokes.push([[x - 1.4, y + 1.4], [x + 1.4, y - 1.4]]);
    }
  }
  out.push(['grains.geojson', fc([{
    type: 'Feature',
    properties: { kind: 'rhythm' },
    geometry: { type: 'MultiLineString', coordinates: strokes.map((s) => s.map(([x, y]) => pt(x, y))) },
  }])]);
}

let total = 0;
for (const [name, obj] of out) {
  const text = JSON.stringify(obj);
  writeFileSync(join(here, name), text);
  total += text.length;
  console.log(`${name}: ${(text.length / 1024).toFixed(1)} KiB`);
}
console.log(`total: ${(total / 1024 / 1024).toFixed(2)} MiB`);
