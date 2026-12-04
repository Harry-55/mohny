// 共用小工具:DOM 建構、API、格式化、提示

export function h(tag, attrs = {}, ...children) {
  const el = document.createElement(tag);
  setAttrs(el, attrs);
  append(el, children);
  return el;
}

const SVG_NS = 'http://www.w3.org/2000/svg';
export function s(tag, attrs = {}, ...children) {
  const el = document.createElementNS(SVG_NS, tag);
  setAttrs(el, attrs);
  append(el, children);
  return el;
}

function setAttrs(el, attrs) {
  for (const [k, v] of Object.entries(attrs || {})) {
    if (v === undefined || v === null || v === false) continue;
    if (k.startsWith('on') && typeof v === 'function') el.addEventListener(k.slice(2).toLowerCase(), v);
    else if (k === 'class') el.setAttribute('class', v);
    else if (k === 'style' && typeof v === 'object') Object.assign(el.style, v);
    else if (k === 'html') el.innerHTML = v;
    else if (k in el && !(el instanceof SVGElement) && typeof v !== 'string') el[k] = v;
    else el.setAttribute(k, v === true ? '' : v);
  }
}

// 原生 Element.append 不會攤平陣列;用這個
export function add(el, ...children) {
  append(el, children);
  return el;
}

function append(el, children) {
  for (const c of children.flat(Infinity)) {
    if (c === null || c === undefined || c === false) continue;
    el.append(c instanceof Node ? c : document.createTextNode(String(c)));
  }
}

export function clear(el) {
  while (el.firstChild) el.firstChild.remove();
  return el;
}

export async function api(method, path, body) {
  const opts = { method, headers: {} };
  if (body !== undefined) {
    opts.headers['Content-Type'] = 'application/json';
    opts.body = JSON.stringify(body);
  }
  const res = await fetch(path, opts);
  const text = await res.text();
  let data;
  try { data = text ? JSON.parse(text) : null; } catch { data = text; }
  if (!res.ok) throw new Error((data && data.error) || `HTTP ${res.status}`);
  return data;
}

export function toast(msg, kind = 'info') {
  const el = h('div', { class: `toast ${kind}` }, msg);
  document.getElementById('toasts').append(el);
  setTimeout(() => el.remove(), kind === 'error' ? 7000 : 3500);
}

export async function guard(fn) {
  try { return await fn(); } catch (e) { toast(e.message, 'error'); throw e; }
}

// ---- 提示框
const tip = () => document.getElementById('tooltip');
export function showTip(evt, text) {
  const t = tip();
  t.textContent = text;
  t.hidden = false;
  const pad = 14;
  let x = evt.clientX + pad, y = evt.clientY + pad;
  const r = t.getBoundingClientRect();
  if (x + r.width > window.innerWidth - 8) x = evt.clientX - r.width - pad;
  if (y + r.height > window.innerHeight - 8) y = evt.clientY - r.height - pad;
  t.style.left = `${x}px`;
  t.style.top = `${y}px`;
}
export function hideTip() { tip().hidden = true; }
export function tipOn(el, textFn) {
  el.addEventListener('mousemove', (e) => showTip(e, typeof textFn === 'function' ? textFn(e) : textFn));
  el.addEventListener('mouseleave', hideTip);
  return el;
}

// ---- 格式
export const pct = (v, d = 0) => (v === null || v === undefined || Number.isNaN(v) ? '—' : `${(v * 100).toFixed(d)}%`);
export const num = (v, d = 2) => (v === null || v === undefined ? '—' : Number(v).toFixed(d).replace(/\.?0+$/, (m) => (d ? '' : m)));
export const fixed = (v, d = 2) => (v === null || v === undefined ? '—' : Number(v).toFixed(d));
export function when(ts) {
  if (!ts) return '—';
  const d = new Date(ts * 1000);
  return d.toLocaleString('zh-TW', { hour12: false, month: '2-digit', day: '2-digit', hour: '2-digit', minute: '2-digit', second: '2-digit' });
}
export function duration(sec) {
  if (sec === undefined || sec === null) return '—';
  if (sec < 60) return `${sec.toFixed(1)} 秒`;
  return `${Math.floor(sec / 60)} 分 ${Math.round(sec % 60)} 秒`;
}

export const STAT_KEYS = ['range', 'hp', 'atk', 'agi'];
export const STAT_LABELS = { range: '攻擊距離', hp: '血量', atk: '攻擊力', agi: '敏捷', def: '防禦力' };
// 防禦力是否為第五項配點由規則決定(rules.defense_stat)
export const statKeys = (rules) => (rules && rules.defense_stat ? [...STAT_KEYS, 'def'] : STAT_KEYS);
export const DESC_LABELS = {
  turns: '遊戲時間(回合)', avg_distance: '平均雙方距離', max_turn_damage: '最大單回合傷害',
  attack_ratio: '攻擊行動比例', move_ratio: '移動行動比例', defend_ratio: '防禦行動比例',
};
export const descLabel = (name) => DESC_LABELS[name] || name;
export const SIDE_NAMES = ['玩家', '敵人'];
export const WINNER_NAMES = { player: '玩家勝', enemy: '敵人勝', draw: '平手' };
export const STATUS_NAMES = { queued: '排隊中', running: '執行中', done: '完成', failed: '失敗', cancelled: '已取消' };

function keysOf(a) {
  if (Array.isArray(a)) return a.length > 4 ? [...STAT_KEYS, 'def'] : STAT_KEYS;
  return a && a.def !== undefined ? [...STAT_KEYS, 'def'] : STAT_KEYS;
}
export function allocArray(a) {
  return Array.isArray(a) ? a : keysOf(a).map((k) => a[k]);
}
export function allocText(a) {
  const arr = allocArray(a);
  return keysOf(a).map((k, i) => `${STAT_LABELS[k]} ${arr[i]}`).join(' / ');
}
// 陣列或物件 → 物件(含/不含防禦依規則)
export function allocObject(a, rules) {
  const keys = statKeys(rules);
  const arr = Array.isArray(a) ? a : null;
  return Object.fromEntries(keys.map((k, i) => [k, Number(arr ? arr[i] : a[k]) || 0]));
}

// 即時預覽用:基礎值 + 點數 × 每點換算(實際數值以 C++ 核心計算為準)
export function previewStats(alloc, rules) {
  const v = (k) => (rules.base?.[k] || 0) + (Number(alloc[k]) || 0) * rules.per_point[k];
  return { range: v('range'), max_hp: v('hp'), atk: v('atk'), agi: v('agi'), def: rules.defense_stat ? v('def') : (rules.base?.def || 0) };
}

// 配點條(數值 / 總點數)
export function allocBars(alloc, total = 40, color = 'var(--enemy)', stats = null) {
  const arr = allocArray(alloc);
  const statText = stats ? { range: `${num(stats.range)} 格`, hp: `${num(stats.max_hp)} HP`, atk: `${num(stats.atk)}`, agi: `${num(stats.agi)} 格`, def: `${num(stats.def)}` } : null;
  return h('div', { class: 'alloc' },
    keysOf(alloc).map((k, i) => [
      h('span', {}, STAT_LABELS[k]),
      h('div', { class: 'bar' }, h('div', { style: { width: `${(arr[i] / total) * 100}%`, background: color } })),
      h('span', { class: 'num', title: statText ? statText[k] : '' }, `${arr[i]}`),
    ]));
}

// ---- 敵人行為模式(規則書 v0.2 §3)
export const GENE_VAR_LABELS = { dist_ratio: '距離÷我的射程', my_hp_pct: '我的血量比', opp_hp_pct: '對手血量比', in_opp_range: '在對手射程內' };
export const GENE_ACTION_LABELS = { approach: '靠近', retreat: '遠離', attack: '普攻', defend: '防禦', approach_attack: '靠近並攻擊' };
export function geneRuleText(g) {
  return `${GENE_VAR_LABELS[g.var] || g.var} ${g.greater ? '>' : '<'} ${Number(g.thr).toFixed(2)} → ${GENE_ACTION_LABELS[g.do] || g.do}`;
}
export function behaviorText(b) {
  const rules = (b && b.rules) || [];
  return rules.length ? `${rules.map(geneRuleText).join(';')};否則 靠近並攻擊` : '一律靠近並攻擊(預設)';
}
// 規則表:每條規則的條件、動作與觸發次數;從未觸發的規則標為死規則。fires 最後一格為預設動作。
export function behaviorTable(b, fires = null) {
  const rules = (b && b.rules) || [];
  const total = fires ? fires.reduce((x, y) => x + y, 0) : 0;
  const row = (idx, cond, act, f) => {
    const dead = fires && f === 0 && idx !== '預設';
    return h('tr', { class: dead ? 'dead-rule' : '' },
      h('td', { class: 'num' }, idx), h('td', {}, cond), h('td', {}, act),
      fires ? h('td', { class: 'num' }, `${f}`, h('span', { class: 'muted small' }, total ? ` (${pct(f / total)})` : '')) : null,
      fires ? h('td', {}, h('div', { class: 'bar', style: { width: '80px' } }, h('div', { style: { width: `${total ? (f / total) * 100 : 0}%`, background: dead ? 'transparent' : 'var(--enemy)' } })),
        dead ? h('span', { class: 'small', style: { color: 'var(--critical)' } }, ' 死規則') : null) : null);
  };
  return h('table', { class: 'behavior-table' },
    h('thead', {}, h('tr', {}, h('th', { class: 'num' }, '#'), h('th', {}, '條件'), h('th', {}, '動作'),
      fires ? h('th', { class: 'num' }, '觸發') : null, fires ? h('th', {}) : null)),
    h('tbody', {},
      rules.map((g, i) => row(i + 1, `${GENE_VAR_LABELS[g.var] || g.var} ${g.greater ? '>' : '<'} ${Number(g.thr).toFixed(2)}`, GENE_ACTION_LABELS[g.do] || g.do, fires ? fires[i] : 0)),
      row('預設', '其他情況', '靠近並攻擊', fires ? fires[rules.length] ?? 0 : 0)));
}

export function statsLine(stats) {
  return `攻擊距離 ${num(stats.range)} 格 · 血量 ${num(stats.max_hp)} · 攻擊力 ${num(stats.atk)} · 敏捷 ${num(stats.agi)} 格${stats.def ? ` · 防禦 ${num(stats.def)}` : ''}`;
}

export function describeEvent(ev) {
  const who = SIDE_NAMES[ev.actor];
  const at = (c) => `(${c[0]},${c[1]})`;
  switch (ev.kind) {
    case 'move': return ev.from[0] === ev.to[0] && ev.from[1] === ev.to[1] ? `${who}原地不動` : `${who}移動 ${at(ev.from)} → ${at(ev.to)}`;
    case 'blocked': return `${who}想移動到 ${at(ev.to)},但無法到達(超出敏捷、棋盤外或被佔)`;
    case 'attack': return `${who}攻擊,造成 ${num(ev.damage)} 傷害${ev.target_defending ? '(對手防禦,減半)' : ''},對手剩 ${num(Math.max(0, ev.target_hp))} HP`;
    case 'miss': return `${who}攻擊落空(結算時距離 ${num(ev.dist)} 超出攻擊距離)`;
    case 'defend': return `${who}防禦(本回合受到傷害減半)`;
    case 'skip': return `${who}已倒下,無法行動`;
    default: return `${who} ${ev.kind}`;
  }
}

export function parseHash() {
  const raw = location.hash.replace(/^#\/?/, '');
  const [path, query = ''] = raw.split('?');
  const parts = path.split('/').filter(Boolean);
  const params = Object.fromEntries(new URLSearchParams(query));
  return { parts, params };
}

export function seqColor(t) {
  // 單色藍循序色階(淺 → 深)
  const ramp = ['#cce3fd', '#b6d5f8', '#9dc8f7', '#84b9f3', '#6aabf1', '#519ced', '#338ced', '#257de0', '#2370cd', '#1b64be', '#1757ac', '#0f4a96', '#0e3d7e'];
  return interp(ramp, t);
}
export function divColor(t) {
  // 發散色階:藍(玩家佔優,勝率低)↔ 灰(0.5)↔ 紅(敵人佔優,勝率高)
  const ramp = ['#1757ac', '#338ced', '#9dc8f7', '#efefef', '#f4a5a5', '#ec4647', '#b42a2b'];
  return interp(ramp, t);
}
function interp(ramp, t) {
  t = Math.max(0, Math.min(1, t)) * (ramp.length - 1);
  const i = Math.min(Math.floor(t), ramp.length - 2);
  const f = t - i;
  const a = hex(ramp[i]), b = hex(ramp[i + 1]);
  return `rgb(${a.map((x, k) => Math.round(x + (b[k] - x) * f)).join(',')})`;
}
function hex(c) { const v = parseInt(c.slice(1), 16); return [(v >> 16) & 255, (v >> 8) & 255, v & 255]; }
export function inkOn(rgb) {
  const m = rgb.match(/\d+/g).map(Number);
  const l = (0.299 * m[0] + 0.587 * m[1] + 0.114 * m[2]) / 255;
  return l < 0.55 ? '#ffffff' : '#191919';
}

// ---- 每點價值(C++ point-values / 平衡結果的 point_values)
export function pointValueItems(pv, rules) {
  return statKeys(rules).filter((k) => pv.values[k] !== undefined)
    .map((k) => ({ label: STAT_LABELS[k], value: pv.values[k], se: pv.stderr ? pv.stderr[k] : 0 }));
}
export function pointValueVerdict(pv, rules, tolerance) {
  const items = statKeys(rules).filter((k) => pv.values[k] !== undefined).map((k) => [k, pv.values[k]]);
  const hi = items.reduce((a, b) => (b[1] > a[1] ? b : a));
  const lo = items.reduce((a, b) => (b[1] < a[1] ? b : a));
  const ok = pv.gap <= tolerance;
  return h('div', { class: 'small stack', style: { gap: '4px' } },
    h('div', {}, ok
      ? h('strong', { style: { color: '#006c10' } }, `✓ 各項每點價值相近(落差 ${(pv.gap * 100).toFixed(2)}%,容忍 ${(tolerance * 100).toFixed(1)}%)`)
      : h('strong', { style: { color: 'var(--critical)' } }, `✕ 尚未平衡:落差 ${(pv.gap * 100).toFixed(2)}%(容忍 ${(tolerance * 100).toFixed(1)}%)`)),
    ok ? '' : h('div', {}, `把 1 點從「${STAT_LABELS[lo[0]]}」移到「${STAT_LABELS[hi[0]]}」,勝率平均 +${(pv.gap * 100).toFixed(2)}%;所以演化會偏好堆${STAT_LABELS[hi[0]]}、避開${STAT_LABELS[lo[0]]}。`),
    h('div', { class: 'muted' }, `抽樣 ${pv.samples} 個配點,平均勝率 ${pct(pv.mean_win_rate, 1)};線性模型解釋了 ${pct(pv.r2)} 的勝率差異,其餘來自項目間的交互作用(例如血量 × 攻擊力)與隨機性。`));
}

// 把平衡結果的換算套用為目前換算(之後的演化、Bot 設計、試玩都會使用);取消時回傳 null
export async function applyBalanceRules(run, rules, ctx, label = '') {
  if (!confirm('把這組換算套用為目前換算?之後的演化、Bot 設計與試玩都會改用它。')) return null;
  const res = await guard(() => api('PUT', '/api/rules', { rules, source: { run: run.id, label: label || `平衡「${run.name}」的最佳結果` } }));
  ctx.refreshInfo();
  toast('已套用為目前換算');
  return res;
}

// 標籤徽章
export function tagBadges(tags) {
  return h('span', { class: 'tags' }, (tags || []).map((t) => h('span', { class: 'tag' }, t)));
}
