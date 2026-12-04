// 試玩:玩家親自操作,敵人由 C++ 核心依行為規則決策
import {
  h, clear, api, guard, toast, num, STAT_LABELS, statKeys, statsLine, previewStats, describeEvent, SIDE_NAMES, WINNER_NAMES,
  allocText, behaviorText, behaviorTable, geneRuleText,
} from './util.js';
import { behaviorEditor } from './behavior.js';
import { createBoard } from './board.js';

export async function playSetupPage(root, ctx) {
  const info = await ctx.info();
  const p = ctx.params;
  const st = {
    enemy: { range: 10, hp: 10, atk: 10, agi: 10 },
    behavior: { rules: [] },
    fromElite: false,
    rules: null,
    player: { range: 6, hp: 14, atk: 10, agi: 10 },
    seed: '',
    title: '',
    source: '',
  };
  // 從演化結果帶入敵人(含該次執行的規則與敵人行為)
  if (p.run && p.elite) {
    try {
      const archive = await api('GET', `/api/runs/${p.run}/archive${p.version ? `?version=${p.version}` : ''}`);
      const e = archive.elites.find((x) => String(x.id) === p.elite);
      if (e) {
        st.rules = archive.config.rules;
        st.enemy = Object.fromEntries(statKeys(st.rules).map((k) => [k, e.allocation[k] ?? 0]));
        st.behavior = structuredClone(e.behavior);
        st.fromElite = true;
        if (st.rules.defense_stat) st.player = { range: 6, hp: 14, atk: 10, agi: 10, def: st.rules.total_points - 40 };
        st.title = `試玩 Elite #${e.id}`;
        st.source = `來自執行 ${p.run} 的 Elite #${e.id}(勝率 ${(e.win_rate * 100).toFixed(0)}%)`;
      }
    } catch (err) { toast(err.message, 'error'); }
  }
  const rules = st.rules || info.rules;
  const keys = statKeys(rules);
  const total = (a) => keys.reduce((s, k) => s + (Number(a[k]) || 0), 0);
  const sumBox = { player: h('div', { class: 'small' }), enemy: h('div', { class: 'small' }) };
  const refreshSums = () => {
    for (const side of ['player', 'enemy']) {
      const a = st[side];
      const t = total(a);
      const stats = previewStats(a, rules);
      clear(sumBox[side]).append(h('div', { style: { color: t === rules.total_points ? 'var(--ink-2)' : 'var(--critical)' } }, `總點數 ${t} / ${rules.total_points}`),
        h('div', { class: 'muted' }, statsLine(stats)));
    }
  };
  const allocInputs = (side, editable = true) => h('div', { class: 'fields', style: { gridTemplateColumns: `repeat(${keys.length}, 1fr)` } },
    keys.map((k) => h('div', { class: 'field' }, h('label', {}, STAT_LABELS[k]),
      h('input', { type: 'number', value: st[side][k], disabled: !editable, oninput: (e) => { st[side][k] = Number(e.target.value); refreshSums(); } }))));

  async function start() {
    const res = await guard(() => api('POST', '/api/play', {
      enemy: { allocation: st.enemy, behavior: st.behavior }, player_allocation: st.player, rules: st.rules,
      seed: st.seed || undefined, title: st.title || undefined, player_name: '玩家',
    }));
    location.hash = `#/play/${res.id}`;
  }

  clear(root).append(h('div', { class: 'cols-2', style: { gridTemplateColumns: '1fr 1fr' } },
    h('div', { class: 'card stack' }, h('h2', {}, '你的角色(玩家)'), allocInputs('player'), sumBox.player,
      h('p', { class: 'muted small' }, '操作:點選藍色格子移動;按「攻擊」或 A、「防禦」或 D、「原地不動」或 S。雙方同時決策,敏捷高者先結算。')),
    h('div', { class: 'card stack' }, h('h2', {}, '敵人'),
      st.source ? h('div', { class: 'small muted' }, st.source) : '',
      allocInputs('enemy'), sumBox.enemy,
      h('label', {}, '敵人行為模式'),
      st.fromElite ? behaviorTable(st.behavior) : behaviorEditor(st.behavior, info),
      h('div', { class: 'field' }, h('label', {}, '亂數種子(空白 = 隨機)'), h('input', { value: st.seed, oninput: (e) => { st.seed = e.target.value; } })),
      st.rules ? h('div', { class: 'muted small' }, `使用該次執行的規則參數(每點換算:距離 ${rules.per_point.range}、血量 ${rules.per_point.hp}、攻擊 ${rules.per_point.atk}、敏捷 ${rules.per_point.agi}${rules.defense_stat ? `、防禦 ${rules.per_point.def}` : ''};總點數 ${rules.total_points})`) : ''),
    h('div', {}, h('button', { class: 'primary', onclick: start }, '開始對戰'))));
  refreshSums();
}

export async function playSessionPage(root, ctx, sessionId) {
  let session = await api('GET', `/api/play/${sessionId}`);
  let busy = false;
  let showRanges = true;
  const board = createBoard({ size: session.setup.rules.board_size, onCellClick: (c) => act({ type: 'move', to: c }) });
  const unitsBox = h('div', { class: 'stack' });
  const lastBox = h('div');
  const logBox = h('div', { class: 'log' });
  const banner = h('div');
  const btnAttack = h('button', { class: 'primary', onclick: () => act({ type: 'attack' }) }, '⚔ 攻擊 ', h('kbd', {}, 'A'));
  const btnDefend = h('button', { onclick: () => act({ type: 'defend' }) }, '🛡 防禦 ', h('kbd', {}, 'D'));
  const btnStay = h('button', { onclick: () => act({ type: 'move', to: session.state.units[0].pos }) }, '原地不動 ', h('kbd', {}, 'S'));

  clear(root).append(h('div', { class: 'stack' },
    h('div', { class: 'card' }, h('a', { href: '#/play', class: 'small' }, '← 新對局'),
      h('h1', {}, session.setup.title || '試玩'),
      h('div', { class: 'muted small' }, `敵人 ${allocText(session.setup.enemy.allocation)} · 種子 ${session.setup.seed}`),
      h('div', { class: 'muted small' }, `敵人行為:${behaviorText(session.setup.enemy.behavior)}`)),
    h('div', { class: 'cols-2', style: { gridTemplateColumns: 'minmax(360px, 560px) 1fr' } },
      h('div', { class: 'card stack' }, board.el,
        h('div', { class: 'row center' }, btnAttack, btnDefend, btnStay,
          h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: true, onchange: (e) => { showRanges = e.target.checked; render(); } }), '攻擊距離')),
        h('div', { class: 'muted small' }, '藍色格子 = 本回合可移動到的位置(敏捷範圍內)。虛線圓 = 攻擊距離。')),
      h('div', { class: 'stack' }, banner, unitsBox, h('div', { class: 'card' }, h('h2', {}, '上一回合'), lastBox),
        h('div', { class: 'card' }, h('h2', {}, '紀錄'), logBox)))));

  function enemyRuleNote(tt) {
    const rules = session.setup.enemy.behavior?.rules || [];
    const k = tt.rule ? tt.rule[1] : -1;
    return k >= 0 && k < rules.length ? `敵人採用規則 ${k + 1}:${geneRuleText(rules[k])}` : '敵人採用預設動作:靠近並攻擊';
  }

  function unitCard(i) {
    const u = session.state.units[i];
    return h('div', { class: `unit-card${i ? ' enemy' : ''}` },
      h('div', { class: 'name' }, h('span', {}, `${i ? 'E · 敵人' : 'P · 你'}`), h('span', { class: 'num' }, `${num(Math.max(0, u.hp), 1)} / ${num(u.stats.max_hp, 1)} HP`)),
      h('div', { class: 'hpbar', style: { margin: '6px 0' } }, h('div', { style: { width: `${(Math.max(0, u.hp) / u.stats.max_hp) * 100}%`, background: i ? 'var(--enemy)' : 'var(--player)' } })),
      h('div', { class: 'muted small' }, statsLine(u.stats)));
  }

  function render() {
    const st = session.state;
    const last = session.turns[session.turns.length - 1];
    const inRange = st.distance <= st.units[0].stats.range + 1e-9;
    board.update({
      units: st.units.map((u, i) => ({ pos: u.pos, hp: u.hp, maxHp: u.stats.max_hp, range: u.stats.range, agi: u.stats.agi, defending: last ? last.actions[i].type === 'defend' : false })),
      reachable: session.over ? [] : session.reachable,
      events: last ? last.events : [],
      showRanges,
    });
    clear(unitsBox).append(unitCard(0), unitCard(1));
    [btnAttack, btnDefend, btnStay].forEach((b) => { b.disabled = session.over || busy; });
    btnAttack.title = inRange ? '' : '對手目前不在攻擊距離內(除非對手移近,否則會落空)';
    clear(lastBox).append(last
      ? h('div', {}, h('div', { class: 'small muted' }, `第 ${last.turn} 回合 · 先手 ${SIDE_NAMES[last.order[0]]}${last.order_tiebreak ? '(同敏捷,隨機)' : ''}`),
        h('div', { class: 'turn-rule' }, enemyRuleNote(last)),
        last.events.map((ev) => h('div', { class: 'small' }, h('span', { class: `who-${ev.actor}` }, '● '), describeEvent(ev))))
      : h('div', { class: 'muted small' }, `第 1 回合。距離 ${num(st.distance, 2)};${inRange ? '對手在你的攻擊距離內。' : '對手不在攻擊距離內,先移動接近。'}`));
    clear(banner);
    if (session.over) {
      const w = st.winner === 0 ? 'player' : st.winner === 1 ? 'enemy' : 'draw';
      banner.append(h('div', { class: 'result-banner' }, `對戰結束:${WINNER_NAMES[w]}(${st.turn} 回合) `,
        session.battle_id ? h('a', { href: `#/replay/${session.battle_id}` }, '觀看重播') : '', ' · ', h('a', { href: '#/play' }, '再來一局')));
    } else {
      banner.append(h('div', { class: 'result-banner', style: { fontWeight: 400, fontSize: '14px' } },
        `第 ${st.turn + 1} 回合 · 距離 ${num(st.distance, 2)} · ${inRange ? '對手在攻擊距離內' : '對手不在攻擊距離內'} · 回合上限 ${session.setup.rules.max_turns}`));
    }
    clear(logBox);
    [...session.turns].reverse().forEach((tt) => logBox.append(h('div', { class: 'turn' },
      h('div', { class: 'small muted' }, `第 ${tt.turn} 回合`), tt.events.map((ev) => h('div', { class: 'ev small' }, h('span', { class: `who-${ev.actor}` }, '● '), describeEvent(ev))))));
  }

  async function act(action) {
    if (busy || session.over) return;
    busy = true;
    render();
    try {
      session = await guard(() => api('POST', `/api/play/${sessionId}/action`, { action }));
    } finally {
      busy = false;
      render();
    }
  }
  const onKey = (e) => {
    if (e.target.matches('input, textarea, select')) return;
    const k = e.key.toLowerCase();
    if (k === 'a') act({ type: 'attack' });
    else if (k === 'd') act({ type: 'defend' });
    else if (k === 's') act({ type: 'move', to: session.state.units[0].pos });
  };
  window.addEventListener('keydown', onKey);
  ctx.onLeave(() => window.removeEventListener('keydown', onKey));
  render();
}
