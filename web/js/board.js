// 9×9 棋盤 SVG:單位、攻擊/移動距離、移動軌跡、攻擊效果。重播與試玩共用。
import { s, clear, tipOn, num } from './util.js';

const CELL = 56;
const PAD = 22;
const COLORS = ['var(--player)', 'var(--enemy)'];
const RAW = ['#257de0', '#f47230'];

export function createBoard({ size = 9, onCellClick } = {}) {
  const W = PAD + size * CELL + 8;
  const svg = s('svg', { class: 'board', viewBox: `0 0 ${W} ${W}` });
  const defs = s('defs');
  RAW.forEach((c, i) => {
    defs.append(s('marker', { id: `arrow${i}`, viewBox: '0 0 10 10', refX: 8, refY: 5, markerWidth: 6, markerHeight: 6, orient: 'auto-start-reverse' },
      s('path', { d: 'M0,0 L10,5 L0,10 z', fill: c })));
  });
  defs.append(s('clipPath', { id: 'board-clip' }, s('rect', { x: PAD, y: PAD, width: size * CELL, height: size * CELL })));
  svg.append(defs);
  const cx = (x) => PAD + x * CELL + CELL / 2;
  const cy = (y) => PAD + y * CELL + CELL / 2;

  const cells = [];
  const gridLayer = s('g');
  for (let y = 0; y < size; y++) {
    for (let x = 0; x < size; x++) {
      const r = s('rect', { class: 'cell', x: PAD + x * CELL, y: PAD + y * CELL, width: CELL, height: CELL });
      r.addEventListener('click', () => { if (r.classList.contains('reach') && onCellClick) onCellClick([x, y]); });
      tipOn(r, () => `(${x},${y})`);
      cells.push(r);
      gridLayer.append(r);
    }
  }
  for (let i = 0; i < size; i++) {
    gridLayer.append(s('text', { x: cx(i), y: PAD - 7, 'text-anchor': 'middle', 'font-size': 10, fill: 'var(--ink-2)' }, i));
    gridLayer.append(s('text', { x: PAD - 7, y: cy(i) + 3, 'text-anchor': 'end', 'font-size': 10, fill: 'var(--ink-2)' }, i));
  }
  svg.append(gridLayer);
  const rangeLayer = s('g', { 'clip-path': 'url(#board-clip)', 'pointer-events': 'none' });
  // 疊加層不攔截滑鼠,點擊一律落在下方格子上
  const fxLayer = s('g', { 'pointer-events': 'none' });
  const unitLayer = s('g', { 'pointer-events': 'none' });
  const textLayer = s('g', { 'pointer-events': 'none' });
  svg.append(rangeLayer, fxLayer, unitLayer, textLayer);

  const units = [0, 1].map((i) => {
    const g = s('g', { class: 'unit' });
    const shield = s('circle', { r: 25, fill: 'none', stroke: RAW[i], 'stroke-width': 3, opacity: 0.55, visibility: 'hidden' });
    const body = s('circle', { r: 19, fill: COLORS[i], stroke: 'var(--surface)', 'stroke-width': 2 });
    const label = s('text', { y: 5, 'text-anchor': 'middle', 'font-size': 14, 'font-weight': 700, fill: '#fff' }, i === 0 ? 'P' : 'E');
    const hpBg = s('rect', { x: -20, y: -30, width: 40, height: 5, rx: 2, fill: 'var(--grid)' });
    const hpFg = s('rect', { x: -20, y: -30, width: 40, height: 5, rx: 2, fill: COLORS[i] });
    g.append(shield, body, label, hpBg, hpFg);
    unitLayer.append(g);
    return { g, shield, hpFg, body };
  });

  function update(view) {
    const reach = new Set((view.reachable || []).map((c) => `${c[0]},${c[1]}`));
    cells.forEach((r, idx) => {
      const x = idx % size, y = Math.floor(idx / size);
      r.classList.toggle('reach', reach.has(`${x},${y}`));
    });
    clear(rangeLayer); clear(fxLayer); clear(textLayer);
    view.units.forEach((u, i) => {
      const U = units[i];
      U.g.setAttribute('transform', `translate(${cx(u.pos[0])},${cy(u.pos[1])})`);
      U.g.style.transform = `translate(${cx(u.pos[0])}px,${cy(u.pos[1])}px)`;
      const frac = Math.max(0, u.hp) / (u.maxHp || 1);
      U.hpFg.setAttribute('width', 40 * frac);
      U.body.setAttribute('opacity', u.hp <= 0 ? 0.3 : 1);
      U.shield.setAttribute('visibility', u.defending ? 'visible' : 'hidden');
      if (view.showRanges) {
        rangeLayer.append(s('circle', { class: 'range', cx: cx(u.pos[0]), cy: cy(u.pos[1]), r: u.range * CELL, stroke: RAW[i], opacity: 0.8 }));
        if (view.showAgi) rangeLayer.append(s('circle', { cx: cx(u.pos[0]), cy: cy(u.pos[1]), r: u.agi * CELL, fill: RAW[i], opacity: 0.06 }));
      }
    });
    // 移動軌跡
    for (const ev of view.events || []) {
      if (ev.kind === 'move' && (ev.from[0] !== ev.to[0] || ev.from[1] !== ev.to[1])) {
        fxLayer.append(s('line', {
          x1: cx(ev.from[0]), y1: cy(ev.from[1]), x2: cx(ev.to[0]), y2: cy(ev.to[1]),
          stroke: RAW[ev.actor], 'stroke-width': 2, opacity: 0.6, 'marker-end': `url(#arrow${ev.actor})`,
        }));
        fxLayer.append(s('circle', { cx: cx(ev.from[0]), cy: cy(ev.from[1]), r: 6, fill: RAW[ev.actor], opacity: 0.25 }));
      }
      if (ev.kind === 'blocked') {
        fxLayer.append(s('text', { x: cx(ev.to[0]), y: cy(ev.to[1]) + 5, 'text-anchor': 'middle', 'font-size': 16, fill: RAW[ev.actor], opacity: 0.7 }, '✕'));
      }
    }
    // 攻擊效果
    for (const ev of view.events || []) {
      if (ev.kind === 'attack' || ev.kind === 'miss') {
        const hitEv = ev.kind === 'attack';
        fxLayer.append(s('line', {
          x1: cx(ev.from[0]), y1: cy(ev.from[1]), x2: cx(ev.to[0]), y2: cy(ev.to[1]),
          stroke: hitEv ? RAW[ev.actor] : 'var(--ink-2)', 'stroke-width': hitEv ? 3 : 1.5,
          'stroke-dasharray': hitEv ? '' : '5 4', opacity: 0.9, 'marker-end': hitEv ? `url(#arrow${ev.actor})` : '',
        }));
        const tx = cx(ev.to[0]) + 22, ty = cy(ev.to[1]) - 22;
        textLayer.append(s('text', {
          x: tx, y: ty, 'font-size': 14, 'font-weight': 700, fill: hitEv ? 'var(--critical)' : 'var(--ink-2)',
          stroke: 'var(--surface)', 'stroke-width': 3, 'paint-order': 'stroke',
        }, hitEv ? `−${num(ev.damage, 1)}${ev.target_defending ? ' 🛡' : ''}` : '落空'));
      }
    }
  }

  return { el: svg, update };
}

// 由 battle JSON 取得第 t 回合後的畫面(t = 0 為開局)
export function battleView(battle, t, showRanges = true) {
  const init = battle.initial;
  const units = init.units.map((u) => ({
    pos: u.pos, hp: u.hp, maxHp: u.stats.max_hp, range: u.stats.range, agi: u.stats.agi, defending: false,
  }));
  let events = [];
  if (t > 0) {
    const turn = battle.turns[t - 1];
    units.forEach((u, i) => {
      u.pos = turn.pos[i];
      u.hp = turn.hp[i];
      u.defending = turn.actions[i].type === 'defend';
    });
    events = turn.events;
  }
  return { units, events, showRanges };
}
