// 小型 SVG 圖表:折線圖(含十字線與提示)、長條圖
import { s, h, clear, showTip, hideTip, num } from './util.js';

function niceTicks(min, max, count = 5) {
  if (max === min) max = min + 1;
  const span = max - min;
  const step0 = span / count;
  const mag = 10 ** Math.floor(Math.log10(step0));
  const step = [1, 2, 2.5, 5, 10].map((m) => m * mag).find((st) => span / st <= count) || mag * 10;
  const ticks = [];
  const top = Math.ceil(max / step - 1e-9) * step;
  for (let v = Math.ceil(min / step) * step; v <= top + 1e-9; v += step) ticks.push(+v.toFixed(10));
  return ticks;
}

/**
 * lineChart(container, {series:[{name,color,points:[[x,y],...]}], xLabel, yLabel, yMin, yMax, height,
 *   marker: x (垂直標記), onHoverX, formatY, formatX})
 */
export function lineChart(container, opt) {
  // 容器尚未放進頁面時量不到寬度:等下一個畫格再畫
  if (!container.isConnected) {
    let handle = null;
    requestAnimationFrame(() => { handle = lineChart(container, opt); });
    return { setMarker: (x) => handle?.setMarker(x) };
  }
  clear(container);
  const W = Math.max(320, Math.min(container.clientWidth || 560, 1100)), H = opt.height || 200, L = 44, R = opt.series.length > 1 ? 70 : 16, T = 12, B = 36;
  const all = opt.series.flatMap((se) => se.points);
  if (!all.length) { container.append(h('div', { class: 'empty-state small' }, '尚無資料')); return; }
  const xs = all.map((p) => p[0]), ys = all.map((p) => p[1]);
  const xMin = opt.xMin ?? Math.min(...xs), xMax = opt.xMax ?? Math.max(...xs);
  const yMin = opt.yMin ?? Math.min(0, ...ys);
  const yTicks = niceTicks(yMin, opt.yMax ?? Math.max(...ys), 4);
  const yMax = opt.yMax ?? yTicks[yTicks.length - 1];
  const X = (v) => L + ((v - xMin) / (xMax - xMin || 1)) * (W - L - R);
  const Y = (v) => T + (1 - (v - yMin) / (yMax - yMin || 1)) * (H - T - B);
  const fy = opt.formatY || ((v) => num(v, 2));
  const fx = opt.formatX || ((v) => num(v, 0));
  const svg = s('svg', { viewBox: `0 0 ${W} ${H}`, role: 'img', 'aria-label': opt.title || '' });
  for (const t of yTicks.filter((v) => v <= yMax + 1e-9)) {
    svg.append(s('line', { x1: L, x2: W - R, y1: Y(t), y2: Y(t), stroke: 'var(--grid)', 'stroke-width': 1 }));
    svg.append(s('text', { x: L - 6, y: Y(t) + 3, 'text-anchor': 'end', 'font-size': 10, fill: 'var(--ink-2)' }, fy(t)));
  }
  // 只畫資料範圍內的刻度(niceTicks 會延伸到整數刻度,超出會溢出到圖外)
  for (const t of niceTicks(xMin, xMax, 6).filter((v) => v >= xMin - 1e-9 && v <= xMax + 1e-9)) {
    svg.append(s('text', { x: X(t), y: H - B + 14, 'text-anchor': 'middle', 'font-size': 10, fill: 'var(--ink-2)' }, fx(t)));
  }
  svg.append(s('line', { x1: L, x2: W - R, y1: H - B, y2: H - B, stroke: 'var(--axis)' }));
  if (opt.xLabel) svg.append(s('text', { x: (L + W - R) / 2, y: H - 4, 'text-anchor': 'middle', 'font-size': 11, fill: 'var(--ink-2)' }, opt.xLabel));
  if (opt.yLabel) svg.append(s('text', { x: 4, y: T - 2, 'font-size': 11, fill: 'var(--ink-2)' }, ''));
  const markerLine = s('line', { y1: T, y2: H - B, stroke: 'var(--ink-2)', 'stroke-width': 1, 'stroke-dasharray': '3 3', visibility: 'hidden' });
  svg.append(markerLine);
  for (const se of opt.series) {
    const d = se.points.map((p, i) => `${i ? 'L' : 'M'}${X(p[0]).toFixed(1)},${Y(p[1]).toFixed(1)}`).join('');
    svg.append(s('path', { d, fill: 'none', stroke: se.color, 'stroke-width': 2, 'stroke-linejoin': 'round', 'stroke-linecap': 'round' }));
    // 直接標籤(多序列時)
    if (opt.series.length > 1) {
      const last = se.points[se.points.length - 1];
      svg.append(s('text', { x: X(last[0]) + 6, y: Y(last[1]) + 4, 'font-size': 11, fill: 'var(--ink)' }, se.name));
    }
  }
  const hoverDots = opt.series.map((se) => {
    const c = s('circle', { r: 4, fill: se.color, stroke: 'var(--surface)', 'stroke-width': 2, visibility: 'hidden' });
    svg.append(c);
    return c;
  });
  const setMarker = (x) => {
    if (x === null || x === undefined) { markerLine.setAttribute('visibility', 'hidden'); return; }
    markerLine.setAttribute('x1', X(x)); markerLine.setAttribute('x2', X(x));
    markerLine.setAttribute('visibility', 'visible');
  };
  setMarker(opt.marker);
  // 互動層
  const hit = s('rect', { x: L, y: T, width: W - L - R, height: H - T - B, fill: 'transparent' });
  svg.append(hit);
  const nearest = (se, x) => se.points.reduce((b, p) => (Math.abs(p[0] - x) < Math.abs(b[0] - x) ? p : b), se.points[0]);
  hit.addEventListener('mousemove', (e) => {
    const r = svg.getBoundingClientRect();
    const px = ((e.clientX - r.left) / r.width) * W;
    const x = xMin + ((px - L) / (W - L - R)) * (xMax - xMin);
    const lines = [];
    let snapX = x;
    opt.series.forEach((se, i) => {
      const p = nearest(se, x);
      snapX = p[0];
      hoverDots[i].setAttribute('cx', X(p[0])); hoverDots[i].setAttribute('cy', Y(p[1]));
      hoverDots[i].setAttribute('visibility', 'visible');
      lines.push(`${se.name}:${fy(p[1])}`);
    });
    markerLine.setAttribute('x1', X(snapX)); markerLine.setAttribute('x2', X(snapX)); markerLine.setAttribute('visibility', 'visible');
    showTip(e, `${opt.xLabel || 'x'} ${fx(snapX)}\n${lines.join('\n')}`);
  });
  hit.addEventListener('mouseleave', () => {
    hideTip();
    hoverDots.forEach((d) => d.setAttribute('visibility', 'hidden'));
    setMarker(opt.marker);
  });
  if (opt.onClickX) {
    hit.style.cursor = 'pointer';
    hit.addEventListener('click', (e) => {
      const r = svg.getBoundingClientRect();
      const px = ((e.clientX - r.left) / r.width) * W;
      opt.onClickX(xMin + ((px - L) / (W - L - R)) * (xMax - xMin));
    });
  }
  const wrap = h('div', { class: 'chart' });
  if (opt.series.length > 1) {
    wrap.append(h('div', {}, opt.series.map((se) => h('span', { class: 'key' }, h('i', { style: { background: se.color } }), se.name))));
  }
  wrap.append(svg);
  container.append(wrap);
  return { setMarker };
}

/** barChart(container, {items:[{label, value, note}], color, max, format}) — 單一序列的水平長條 */
export function barChart(container, opt) {
  clear(container);
  const W = 420, rowH = 26, L = 70, R = 60;
  const H = opt.items.length * rowH + 8;
  const max = opt.max ?? Math.max(...opt.items.map((i) => i.value), 1e-9);
  const svg = s('svg', { viewBox: `0 0 ${W} ${H}` });
  const f = opt.format || ((v) => num(v, 2));
  opt.items.forEach((it, i) => {
    const y = 4 + i * rowH;
    const w = Math.max(0, (it.value / max) * (W - L - R));
    svg.append(s('text', { x: L - 8, y: y + 15, 'text-anchor': 'end', 'font-size': 12, fill: 'var(--ink)' }, it.label));
    svg.append(s('rect', { x: L, y: y + 5, width: W - L - R, height: 14, fill: 'var(--page)', rx: 4 }));
    const bar = s('rect', { x: L, y: y + 5, width: w, height: 14, fill: opt.color || 'var(--accent)', rx: 4 });
    svg.append(bar);
    svg.append(s('text', { x: L + w + 6, y: y + 16, 'font-size': 11, fill: 'var(--ink-2)' }, f(it.value)));
    const hit = s('rect', { x: 0, y, width: W, height: rowH, fill: 'transparent' });
    hit.addEventListener('mousemove', (e) => showTip(e, `${it.label}:${f(it.value)}${it.note ? `\n${it.note}` : ''}`));
    hit.addEventListener('mouseleave', hideTip);
    svg.append(hit);
  });
  container.append(h('div', { class: 'chart' }, svg));
}

/**
 * pointValueChart(container, {items:[{label, value, se}], mean, tolerance})
 * 每點價值:每項配點每 1 點平均換到多少勝率。長條從 0 起算,細線為 ±1 標準誤,虛線為平均。
 * 與平均相差超過 tolerance/2 的項目標為「偏強」或「偏弱」。
 */
export function pointValueChart(container, opt) {
  clear(container);
  const W = 520, rowH = 30, L = 76, R = 120, T = 18, B = 22;
  const H = T + opt.items.length * rowH + B;
  const lo = Math.min(0, ...opt.items.map((i) => i.value - (i.se || 0)));
  const hi = Math.max(0, ...opt.items.map((i) => i.value + (i.se || 0)), 1e-9);
  const X = (v) => L + ((v - lo) / (hi - lo || 1)) * (W - L - R);
  const fmt = (v) => `${v >= 0 ? '+' : '−'}${Math.abs(v * 100).toFixed(2)}%`;
  const svg = s('svg', { viewBox: `0 0 ${W} ${H}`, role: 'img', 'aria-label': '每點價值' });
  for (const t of niceTicks(lo, hi, 4).filter((v) => v >= lo - 1e-12 && v <= hi + 1e-12)) {
    svg.append(s('line', { x1: X(t), x2: X(t), y1: T - 4, y2: H - B, stroke: t === 0 ? 'var(--axis)' : 'var(--grid)' }));
    svg.append(s('text', { x: X(t), y: H - 6, 'text-anchor': 'middle', 'font-size': 10, fill: 'var(--ink-2)' }, `${num(t * 100, 1)}%`));
  }
  const tol = (opt.tolerance ?? 0) / 2;
  opt.items.forEach((it, i) => {
    const y = T + i * rowH;
    const dev = it.value - opt.mean;
    const verdict = Math.abs(dev) <= tol ? '' : dev > 0 ? '偏強' : '偏弱';
    const color = verdict === '偏強' ? 'var(--critical)' : verdict === '偏弱' ? 'var(--player)' : 'var(--axis)';
    svg.append(s('text', { x: L - 8, y: y + 17, 'text-anchor': 'end', 'font-size': 12, fill: 'var(--ink)' }, it.label));
    const x0 = X(0), x1 = X(it.value);
    svg.append(s('rect', { x: Math.min(x0, x1), y: y + 7, width: Math.max(1, Math.abs(x1 - x0)), height: 14, rx: 3, fill: color }));
    if (it.se) {
      svg.append(s('line', { x1: X(it.value - it.se), x2: X(it.value + it.se), y1: y + 14, y2: y + 14, stroke: 'var(--ink)', 'stroke-width': 1.5 }));
    }
    svg.append(s('text', { x: W - R + 8, y: y + 18, 'font-size': 11, fill: 'var(--ink)' }, `${fmt(it.value)}/點`,
      verdict ? s('tspan', { fill: color, 'font-weight': 600 }, ` ${verdict}`) : ''));
    const hit = s('rect', { x: 0, y, width: W, height: rowH, fill: 'transparent' });
    hit.addEventListener('mousemove', (e) => showTip(e, `${it.label}:每多 1 點,勝率平均 ${fmt(it.value)}${it.se ? `(標準誤 ±${(it.se * 100).toFixed(2)}%)` : ''}\n與平均相差 ${fmt(dev)}`));
    hit.addEventListener('mouseleave', hideTip);
    svg.append(hit);
  });
  const xm = X(opt.mean);
  svg.append(s('line', { x1: xm, x2: xm, y1: T - 6, y2: H - B, stroke: 'var(--ink)', 'stroke-dasharray': '4 3' }));
  svg.append(s('text', { x: xm, y: T - 8, 'text-anchor': 'middle', 'font-size': 10, fill: 'var(--ink-2)' }, `平均 ${fmt(opt.mean)}`));
  container.append(h('div', { class: 'chart', style: { maxWidth: '620px' } }, svg));
}
