// Bot 設計:配點 + 規則式行為(與 C++ 核心同一套 DSL)
import {
  h, add, clear, api, guard, toast, num, pct, STAT_KEYS, STAT_LABELS, allocArray, allocObject, statsLine, previewStats,
  divColor, inkOn, tipOn,
} from './util.js';
import { behaviorEditor } from './behavior.js';

// 規則書 v0.2 §3 的預期克制(待模擬驗證):[剋制方, 被剋方]
const EXPECTED_COUNTERS = [['assassin', 'glass_cannon'], ['warrior', 'glass_cannon'], ['archer', 'warrior'], ['archer', 'tank'], ['tank', 'assassin']];

const OPS = ['<', '<=', '>', '>=', '==', '!='];

export async function botsPage(root, ctx, botId) {
  const [info, bots] = await Promise.all([ctx.info(), api('GET', '/api/bots')]);
  const rules = info.rules;
  const varNames = info.variables.map((v) => v.name);
  const listBox = h('div');
  const editBox = h('div');
  clear(root).append(h('div', { class: 'cols-2', style: { gridTemplateColumns: '260px 1fr' } },
    h('div', { class: 'card' }, h('h2', {}, 'Bot'), h('button', { class: 'primary', style: { width: '100%', justifyContent: 'center', marginBottom: '10px' }, onclick: () => { location.hash = '#/bots/new'; } }, '＋ 新增 bot'), listBox),
    editBox));

  add(clear(listBox),
    h('div', { class: 'muted small', style: { margin: '4px 0' } }, '內建(唯讀,可另存)'),
    bots.filter((b) => b.builtin).map((b) => item(b)),
    h('div', { class: 'muted small', style: { margin: '12px 0 4px' } }, '自訂'),
    bots.some((b) => !b.builtin) ? bots.filter((b) => !b.builtin).map((b) => item(b)) : h('div', { class: 'muted small' }, '尚無'));
  function item(b) {
    return h('div', { class: `list-item${b.id === botId ? ' active' : ''}`, onclick: () => { location.hash = `#/bots/${b.id}`; } },
      h('div', {}, b.name), h('div', { class: 'muted small' }, allocArray(b.allocation).join(' / ')));
  }

  let bot;
  if (!botId || botId === 'new') {
    bot = { name: '新 bot', description: '', allocation: { range: 10, hp: 10, atk: 10, agi: 10 },
      rules: [{ if: [{ var: 'in_my_range', op: '==', value: 1 }], do: 'attack' }, { do: 'approach' }], builtin: false };
  } else {
    bot = structuredClone(bots.find((b) => b.id === botId) || await api('GET', `/api/bots/${botId}`));
  }
  renderEditor(editBox, bot, { info, rules, varNames });
}

function renderEditor(box, bot, env) {
  const { info, rules, varNames } = env;
  const isNew = !bot.id;
  const statusBox = h('div', { class: 'small' });
  const allocBox = h('div');
  const rulesBox = h('div');
  const jsonBox = h('textarea', { rows: 12, spellcheck: false });
  const testResult = h('div', { class: 'small' });
  const datalist = h('datalist', { id: 'dsl-vars' }, varNames.map((v) => h('option', { value: v })));
  let validateTimer = null;

  const spec = () => ({ name: bot.name, description: bot.description, allocation: bot.allocation, rules: bot.rules });

  function changed() {
    jsonBox.value = JSON.stringify(spec(), null, 2);
    clearTimeout(validateTimer);
    validateTimer = setTimeout(validate, 250);
  }
  async function validate() {
    try {
      const res = await api('POST', '/api/bots/validate', { bot: spec() });
      clear(statusBox).append(res.ok ? h('span', { style: { color: '#006c10' } }, '✓ 規則與配點合法') : h('span', { style: { color: 'var(--critical)' } }, `✕ ${res.error}`));
    } catch (e) { clear(statusBox).append(h('span', { style: { color: 'var(--critical)' } }, e.message)); }
  }

  function renderAlloc() {
    const arr = allocArray(bot.allocation);
    const total = arr.reduce((a, b) => a + (Number(b) || 0), 0);
    const left = rules.total_points - total;
    const stats = previewStats(bot.allocation, rules);
    clear(allocBox).append(
      h('div', { class: 'fields', style: { gridTemplateColumns: 'repeat(4, 1fr)' } }, STAT_KEYS.map((k) => h('div', { class: 'field' },
        h('label', {}, STAT_LABELS[k]),
        h('input', { type: 'number', min: rules.min_points, value: bot.allocation[k], oninput: (e) => { bot.allocation[k] = Number(e.target.value); renderAlloc(); changed(); } })))),
      h('div', { class: 'small', style: { color: left === 0 ? 'var(--ink-2)' : 'var(--critical)' } },
        left === 0 ? `總點數 ${total} / ${rules.total_points}` : `總點數 ${total} / ${rules.total_points}(${left > 0 ? `還剩 ${left} 點` : `超出 ${-left} 點`})`),
      h('div', { class: 'muted small' }, statsLine(stats)));
  }

  function condRow(rule, ci) {
    const c = rule.if[ci];
    const varSel = h('select', { onchange: (e) => { c.var = e.target.value; changed(); } },
      info.variables.map((v) => h('option', { value: v.name, title: v.description, selected: v.name === c.var }, `${v.name}`)));
    const opSel = h('select', { onchange: (e) => { c.op = e.target.value; changed(); } }, OPS.map((o) => h('option', { value: o, selected: o === c.op }, o)));
    const valInput = h('input', { list: 'dsl-vars', value: c.value, title: '數字,或另一個變數名稱',
      oninput: (e) => { const v = e.target.value.trim(); c.value = v !== '' && !Number.isNaN(Number(v)) ? Number(v) : v; changed(); } });
    const desc = info.variables.find((v) => v.name === c.var)?.description || '';
    return h('div', {}, h('div', { class: 'cond' }, varSel, opSel, valInput,
      h('button', { class: 'icon-btn', title: '刪除條件', onclick: () => { rule.if.splice(ci, 1); if (!rule.if.length) delete rule.if; renderRules(); changed(); } }, '✕')),
    h('div', { class: 'muted small', style: { margin: '-4px 0 6px' } }, desc));
  }

  function renderRules() {
    clear(rulesBox);
    bot.rules.forEach((rule, ri) => {
      const actDesc = info.actions.find((a) => a.name === rule.do)?.description || '';
      rulesBox.append(h('div', { class: 'rule' },
        h('div', { class: 'rule-head' }, h('span', {}, `規則 ${ri + 1}${rule.if?.length ? '' : '(無條件,永遠成立)'}`),
          h('span', { class: 'btns' },
            h('button', { class: 'icon-btn', disabled: ri === 0, onclick: () => { [bot.rules[ri - 1], bot.rules[ri]] = [bot.rules[ri], bot.rules[ri - 1]]; renderRules(); changed(); } }, '↑'),
            h('button', { class: 'icon-btn', disabled: ri === bot.rules.length - 1, onclick: () => { [bot.rules[ri + 1], bot.rules[ri]] = [bot.rules[ri], bot.rules[ri + 1]]; renderRules(); changed(); } }, '↓'),
            h('button', { class: 'icon-btn danger', onclick: () => { bot.rules.splice(ri, 1); renderRules(); changed(); } }, '刪除'))),
        (rule.if || []).length ? h('div', { class: 'small muted', style: { marginBottom: '4px' } }, '若以下條件全部成立:') : '',
        (rule.if || []).map((_, ci) => condRow(rule, ci)),
        h('div', { class: 'rule-do' },
          h('span', { class: 'small' }, '則'),
          h('select', { onchange: (e) => { rule.do = e.target.value; if (rule.do === 'keep_distance' && rule.param === undefined) rule.param = 3; renderRules(); changed(); } },
            info.actions.map((a) => h('option', { value: a.name, title: a.description, selected: a.name === rule.do }, a.name))),
          rule.do === 'keep_distance'
            ? h('input', { type: 'number', step: 0.5, value: rule.param ?? 3, title: '目標距離', oninput: (e) => { rule.param = Number(e.target.value); changed(); } })
            : h('button', { class: 'small', onclick: () => { (rule.if ||= []).push({ var: 'distance', op: '<=', value: 'my_range' }); renderRules(); changed(); } }, '＋ 條件')),
        h('div', { class: 'muted small', style: { marginTop: '4px' } }, actDesc),
        rule.do === 'keep_distance' ? h('button', { class: 'small', style: { marginTop: '6px' }, onclick: () => { (rule.if ||= []).push({ var: 'distance', op: '<=', value: 'my_range' }); renderRules(); changed(); } }, '＋ 條件') : ''));
    });
    rulesBox.append(h('button', { style: { marginTop: '8px' }, onclick: () => { bot.rules.push({ do: 'stay' }); renderRules(); changed(); } }, '＋ 規則'));
  }

  async function save(asNew) {
    const body = spec();
    const saved = await guard(() => (asNew || isNew || bot.builtin
      ? api('POST', '/api/bots', body)
      : api('PUT', `/api/bots/${bot.id}`, body)));
    toast('已儲存');
    location.hash = `#/bots/${saved.id}`;
    if (!(asNew || isNew || bot.builtin)) window.dispatchEvent(new HashChangeEvent('hashchange'));
  }
  async function remove() {
    if (!confirm(`刪除 bot「${bot.name}」?`)) return;
    await guard(() => api('DELETE', `/api/bots/${bot.id}`));
    location.hash = '#/bots';
  }

  // 測試對手
  const enemy = { allocation: { range: 10, hp: 10, atk: 10, agi: 10 }, behavior: { rules: [] }, seed: 1, matches: 20 };
  const enemySpec = () => ({ allocation: enemy.allocation, behavior: enemy.behavior });
  async function testBattle() {
    const res = await guard(() => api('POST', '/api/battles', { enemy: enemySpec(), player: spec(), seed: String(enemy.seed), source: 'test', title: `Bot 測試:${bot.name}` }));
    location.hash = `#/replay/${res.id}`;
  }
  async function testEval() {
    clear(testResult).append('評估中…');
    const res = await guard(() => api('POST', '/api/evaluate', { enemy: enemySpec(), bots: [spec()], matches: enemy.matches, seed: enemy.seed }));
    const d = res.descriptors;
    clear(testResult).append(`對此敵人 ${res.games} 場:bot 勝率 ${pct(1 - res.win_rate, 1)}(敵人 勝 ${res.wins} / 平 ${res.draws} / 敗 ${res.losses});平均 ${num(d.turns, 1)} 回合、平均距離 ${num(d.avg_distance, 2)};敵人行動 攻擊 ${pct(d.attack_ratio)} / 移動 ${pct(d.move_ratio)} / 防禦 ${pct(d.defend_ratio)}`);
  }

  // 克制矩陣:內建 bot + 目前編輯中的 bot
  const matrixBox = h('div', { class: 'small' });
  async function runMatrix() {
    clear(matrixBox).append('模擬中…');
    const others = info.bots.filter((b) => b.id !== bot.id);
    const list = [...others.map((b) => b.id), { ...spec(), id: bot.builtin ? bot.id : (bot.id || 'current') }];
    const res = await guard(() => api('POST', '/api/matchups', { bots: list, matches: 20 }));
    const n = res.ids.length;
    const grid = h('table', { class: 'matrix' },
      h('thead', {}, h('tr', {}, h('th', {}, '列 vs 欄'), res.names.map((nm) => h('th', { style: { textAlign: 'center' } }, nm)))),
      h('tbody', {}, res.names.map((nm, a) => h('tr', {}, h('th', {}, nm), Array.from({ length: n }, (_, b) => {
        const v = res.matrix[a][b];
        const bg = divColor(1 - v);  // 列方勝率高 → 藍(玩家色)
        return tipOn(h('td', { class: 'cell', style: a === b ? { color: 'var(--ink-2)' } : { background: bg, color: inkOn(bg) } }, a === b ? '—' : pct(v)),
          `${nm} 對 ${res.names[b]}:勝率 ${pct(v, 1)}(兩邊各當一次玩家方,各 ${res.matches} 場)`);
      })))));
    const idx = Object.fromEntries(res.ids.map((id, i) => [id, i]));
    const checks = EXPECTED_COUNTERS.filter(([x, y]) => idx[x] !== undefined && idx[y] !== undefined).map(([x, y]) => {
      const v = res.matrix[idx[x]][idx[y]];
      return h('li', {}, `${res.names[idx[x]]} 剋 ${res.names[idx[y]]}:${pct(v)} `, v > 0.5 ? h('span', { style: { color: '#006c10' } }, '✓ 成立') : h('span', { style: { color: 'var(--critical)' } }, '✕ 不成立'));
    });
    clear(matrixBox).append(h('div', { style: { overflowX: 'auto' } }, grid),
      h('p', { class: 'muted' }, '格內為「列」對「欄」的勝率(平手計 0.5)。藍 = 列方佔優,紅 = 欄方佔優。'),
      checks.length ? h('div', {}, h('strong', {}, '規則書預期的克制(待模擬驗證)'), h('ul', { style: { margin: '4px 0' } }, checks)) : '');
  }

  jsonBox.value = JSON.stringify(spec(), null, 2);
  clear(box).append(datalist, h('div', { class: 'stack' },
    h('div', { class: 'card stack' },
      h('div', { class: 'row center' },
        h('h2', { class: 'grow', style: { margin: 0 } }, bot.builtin ? `內建 bot:${bot.name}` : isNew ? '新增 bot' : `編輯:${bot.name}`),
        h('div', { class: 'btns' },
          bot.builtin ? '' : h('button', { class: 'primary', onclick: () => save(false) }, isNew ? '儲存' : '儲存變更'),
          isNew ? '' : h('button', { onclick: () => save(true) }, '另存新 bot'),
          !isNew && !bot.builtin ? h('button', { class: 'danger', onclick: remove }, '刪除') : '')),
      statusBox,
      h('div', { class: 'fields', style: { gridTemplateColumns: '1fr 2fr' } },
        h('div', { class: 'field' }, h('label', {}, '名稱'), h('input', { value: bot.name, oninput: (e) => { bot.name = e.target.value; changed(); } })),
        h('div', { class: 'field' }, h('label', {}, '說明'), h('input', { value: bot.description || '', oninput: (e) => { bot.description = e.target.value; changed(); } }))),
      h('h3', {}, `配點(總和需為 ${rules.total_points},每項至少 ${rules.min_points})`), allocBox,
      h('h3', {}, '行為規則(由上往下,執行第一條條件成立的規則;都不成立則原地不動)'),
      h('p', { class: 'muted small', style: { margin: 0 } }, '每回合雙方同時決策,再依敏捷先後結算。條件的值可填數字,或另一個變數(例如 opp_range)。'),
      rulesBox,
      h('details', {}, h('summary', {}, 'JSON(可直接編輯後套用)'), jsonBox,
        h('button', { class: 'small', style: { marginTop: '6px' }, onclick: () => {
          try {
            const v = JSON.parse(jsonBox.value);
            Object.assign(bot, { name: v.name ?? bot.name, description: v.description ?? '', allocation: allocObject(v.allocation, rules), rules: v.rules || [] });
            renderEditor(box, bot, env);
          } catch (e) { toast(`JSON 錯誤:${e.message}`, 'error'); }
        } }, '套用 JSON'))),
    h('div', { class: 'card stack' },
      h('h2', {}, '測試'),
      h('div', { class: 'fields', style: { gridTemplateColumns: 'repeat(4, 1fr) 1fr 1fr' } },
        STAT_KEYS.map((k) => h('div', { class: 'field' }, h('label', {}, `敵人${STAT_LABELS[k]}`),
          h('input', { type: 'number', value: enemy.allocation[k], oninput: (e) => { enemy.allocation[k] = Number(e.target.value); } }))),
        h('div', { class: 'field' }, h('label', {}, '種子'), h('input', { type: 'number', value: enemy.seed, oninput: (e) => { enemy.seed = Number(e.target.value); } })),
        h('div', { class: 'field' }, h('label', {}, '評估場數'), h('input', { type: 'number', value: enemy.matches, oninput: (e) => { enemy.matches = Number(e.target.value); } }))),
      h('label', {}, '敵人行為模式'),
      behaviorEditor(enemy.behavior, info),
      h('div', { class: 'btns' }, h('button', { class: 'primary', onclick: testBattle }, '對戰並重播'), h('button', { onclick: testEval }, '評估勝率')),
      testResult),
    h('div', { class: 'card stack' },
      h('div', { class: 'row center' }, h('h2', { class: 'grow', style: { margin: 0 } }, '克制矩陣'),
        h('button', { onclick: runMatrix }, '計算')),
      h('p', { class: 'muted small', style: { margin: 0 } }, '內建 bot 與目前這個 bot 兩兩對戰(出生點不對稱,所以兩邊各當一次玩家方再平均)。玩家群體應同時包含互相克制的類型,敵人才不會只針對單一玩家。'),
      matrixBox)));
  renderAlloc();
  renderRules();
  validate();
}
