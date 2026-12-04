// 戰鬥紀錄列表與重播檢視
import {
  h, add, clear, api, guard, when, num, pct, describeEvent, SIDE_NAMES, WINNER_NAMES, statsLine, allocText,
  geneRuleText, behaviorTable, descLabel,
} from './util.js';
import { createBoard, battleView } from './board.js';
import { lineChart } from './charts.js';

const SOURCE_NAMES = { replay: '演化重播', play: '試玩', test: 'Bot 測試' };

export async function battlesPage(root) {
  const list = await api('GET', '/api/battles');
  const box = h('div', { class: 'card' }, h('h2', {}, '戰鬥紀錄'));
  if (!list.length) box.append(h('div', { class: 'empty-state' }, '尚無戰鬥紀錄。可從演化結果的 elite 重播、在 Bot 設計中測試,或進行試玩。'));
  else {
    box.append(h('table', {},
      h('thead', {}, h('tr', {}, h('th', {}, '標題'), h('th', {}, '來源'), h('th', {}, '結果'), h('th', { class: 'num' }, '回合'),
        h('th', {}, '敵人配點'), h('th', {}, '時間'), h('th', {}))),
      h('tbody', {}, list.map((b) => {
        const tr = h('tr', { class: 'clickable', onclick: () => { location.hash = `#/replay/${b.id}`; } },
          h('td', {}, b.title), h('td', {}, SOURCE_NAMES[b.source] || b.source), h('td', {}, WINNER_NAMES[b.summary.winner]),
          h('td', { class: 'num' }, b.summary.turns), h('td', { class: 'small' }, allocText(b.summary.enemy_allocation)),
          h('td', { class: 'small' }, when(b.created_at)),
          h('td', {}, h('button', { class: 'small danger', onclick: async (e) => {
            e.stopPropagation();
            if (!confirm('刪除這筆戰鬥紀錄?')) return;
            await guard(() => api('DELETE', `/api/battles/${b.id}`));
            tr.remove();
          } }, '刪除')));
        return tr;
      }))));
  }
  clear(root).append(box);
}

export async function replayPage(root, ctx, battleId) {
  const rec = await api('GET', `/api/battles/${battleId}`);
  const battle = rec.battle;
  const n = battle.turns.length;
  let t = 0;
  let playing = null;
  let showRanges = true;
  const board = createBoard({ size: battle.rules.board_size });
  const slider = h('input', { type: 'range', min: 0, max: n, value: 0, oninput: (e) => go(+e.target.value) });
  const turnLabel = h('span', { class: 'num' });
  const playBtn = h('button', { class: 'primary', onclick: toggle }, '▶ 播放');
  const speed = h('select', { style: { width: 'auto' } }, [['900', '慢'], ['500', '中'], ['220', '快']].map(([v, l]) => h('option', { value: v, selected: v === '500' }, l)));
  const evBox = h('div');
  const unitBox = h('div', { class: 'stack' });
  const logBox = h('div', { class: 'log' });
  const hpBox = h('div');
  let hpChart = null;

  const r = battle.result;
  const setup = battle.setup;
  const p0 = battle.initial.units[0], p1 = battle.initial.units[1];
  const meta = battle.meta || {};
  const enemyRules = setup.enemy?.behavior?.rules;  // 敵人行為模式(基因)
  const playerRules = setup.player?.rules;          // 玩家 bot 的 DSL 規則
  // 第 i 方在這回合觸發的規則說明
  function ruleNote(tt, i) {
    const k = tt.rule ? tt.rule[i] : undefined;
    if (k === undefined || (i === 0 && setup.player?.human)) return '';
    if (i === 1 && enemyRules) return k >= 0 && k < enemyRules.length ? `敵人規則 ${k + 1}:${geneRuleText(enemyRules[k])}` : '敵人:預設 → 靠近並攻擊';
    if (i === 0 && playerRules?.length) return k >= 0 ? `玩家規則 ${k + 1}:${playerRules[k].do}` : '玩家:沒有規則成立,原地不動';
    return '';
  }
  const ruleLines = (tt) => [0, 1].map((i) => ruleNote(tt, i)).filter(Boolean).map((txt) => h('div', { class: 'turn-rule' }, txt));
  clear(root).append(h('div', { class: 'stack' },
    h('div', { class: 'card' },
      h('a', { href: '#/battles', class: 'small' }, '← 戰鬥紀錄'),
      h('h1', {}, rec.title),
      h('div', { class: 'muted small' }, `${SOURCE_NAMES[rec.source] || rec.source} · 種子 ${setup.seed} · ${when(rec.created_at)}`,
        meta.run ? h('span', {}, ' · ', h('a', { href: `#/runs/${meta.run}` }, '回到演化結果')) : '')),
    h('div', { class: 'cols-2', style: { gridTemplateColumns: 'minmax(360px, 560px) 1fr' } },
      h('div', { class: 'card stack' },
        board.el,
        h('div', { class: 'row center' },
          h('button', { onclick: () => go(0), title: '開局' }, '⏮'),
          h('button', { onclick: () => go(t - 1), title: '上一回合(←)' }, '◀'),
          playBtn,
          h('button', { onclick: () => go(t + 1), title: '下一回合(→)' }, '▶'),
          h('button', { onclick: () => go(n), title: '結束' }, '⏭'),
          speed,
          h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: true, onchange: (e) => { showRanges = e.target.checked; render(); } }), '攻擊距離')),
        h('div', { class: 'row center' }, slider, turnLabel),
        evBox),
      h('div', { class: 'stack' },
        h('div', { class: 'result-banner' }, `結果:${WINNER_NAMES[r.winner_name]} · ${r.turns} 回合 · 平均距離 ${num(r.avg_distance, 2)} · 最大單回合傷害 玩家 ${num(r.max_turn_damage[0], 1)} / 敵人 ${num(r.max_turn_damage[1], 1)}`),
        unitBox,
        h('div', { class: 'card' }, h('h2', {}, '血量變化'), hpBox),
        enemyRules ? h('div', { class: 'card' }, h('h2', {}, '敵人行為模式'),
          h('p', { class: 'muted small', style: { marginTop: 0 } }, `本場各規則觸發次數 · 描述子:${Object.entries(r.descriptors || {}).map(([k, v]) => `${descLabel(k)} ${k.endsWith('_ratio') ? pct(v) : num(v, 2)}`).join(' · ')}`),
          behaviorTable(setup.enemy.behavior, r.rule_fires?.[1] || null)) : '',
        h('div', { class: 'card' }, h('h2', {}, '逐回合紀錄'), logBox)))));

  hpChart = lineChart(hpBox, {
    series: [0, 1].map((i) => ({
      name: SIDE_NAMES[i], color: i ? '#f47230' : '#257de0',
      points: [[0, battle.initial.units[i].hp], ...battle.turns.map((tt) => [tt.turn, Math.max(0, tt.hp[i])])],
    })),
    xLabel: '回合', yMin: 0, formatY: (v) => num(v, 1), height: 180, marker: 0, onClickX: (x) => go(Math.round(x)),
  });

  // 逐回合紀錄
  battle.turns.forEach((tt) => {
    logBox.append(h('div', { class: 'turn', 'data-turn': tt.turn, onclick: () => go(tt.turn) },
      h('div', { class: 'small muted' }, `第 ${tt.turn} 回合 · 先手 ${SIDE_NAMES[tt.order[0]]}${tt.order_tiebreak ? '(同敏捷,隨機)' : ''} · 距離 ${num(tt.distance, 2)}`),
      ruleLines(tt),
      tt.events.map((ev) => h('div', { class: 'ev' }, h('span', { class: `who-${ev.actor}` }, '●'), ' ', describeEvent(ev)))));
  });

  function unitCard(i, hp) {
    const u = battle.initial.units[i];
    const name = i === 0 ? (setup.player?.name || '玩家') : '敵人';
    return h('div', { class: `unit-card${i ? ' enemy' : ''}` },
      h('div', { class: 'name' }, h('span', {}, `${i ? 'E' : 'P'} · ${name}`), h('span', { class: 'num' }, `${num(Math.max(0, hp), 1)} / ${num(u.stats.max_hp, 1)} HP`)),
      h('div', { class: 'hpbar', style: { margin: '6px 0' } }, h('div', { style: { width: `${(Math.max(0, hp) / u.stats.max_hp) * 100}%`, background: i ? 'var(--enemy)' : 'var(--player)' } })),
      h('div', { class: 'muted small' }, statsLine(u.stats)),
      i === 1 && setup.enemy ? h('div', { class: 'muted small' }, `行為:${enemyRules?.length ? `${enemyRules.length} 條規則 + 預設「靠近並攻擊」` : '一律靠近並攻擊(預設)'}`) : '',
      i === 0 && setup.player?.description ? h('div', { class: 'muted small' }, setup.player.description) : '');
  }

  function render() {
    board.update(battleView(battle, t, showRanges));
    slider.value = t;
    turnLabel.textContent = t === 0 ? `開局 / ${n}` : `第 ${t} / ${n} 回合`;
    const hp = t === 0 ? [p0.hp, p1.hp] : battle.turns[t - 1].hp;
    clear(unitBox).append(unitCard(0, hp[0]), unitCard(1, hp[1]));
    clear(evBox);
    if (t > 0) {
      const tt = battle.turns[t - 1];
      add(evBox, h('div', { class: 'small muted' }, `先手:${SIDE_NAMES[tt.order[0]]}${tt.order_tiebreak ? '(同敏捷,隨機決定)' : '(敏捷較高)'}`), ruleLines(tt),
        tt.events.map((ev) => h('div', { class: 'small' }, h('span', { class: `who-${ev.actor}` }, '● '), describeEvent(ev))));
    } else {
      add(evBox, h('div', { class: 'small muted' }, '開局。按 ▶ 播放或用 ← → 逐回合檢視。'));
    }
    if (t === n) evBox.append(h('div', { class: 'small', style: { fontWeight: 600, marginTop: '4px' } }, `戰鬥結束:${WINNER_NAMES[r.winner_name]}`));
    logBox.querySelectorAll('.turn').forEach((el) => el.classList.toggle('current', +el.dataset.turn === t));
    const cur = logBox.querySelector('.turn.current');
    if (cur) cur.scrollIntoView({ block: 'nearest' });
    hpChart?.setMarker(t);
  }

  function go(x) {
    t = Math.max(0, Math.min(n, x));
    render();
    if (t === n) stop();
  }
  function stop() { if (playing) { clearInterval(playing); playing = null; playBtn.textContent = '▶ 播放'; } }
  function toggle() {
    if (playing) { stop(); return; }
    if (t === n) t = 0;
    playBtn.textContent = '⏸ 暫停';
    const tick = () => go(t + 1);
    tick();
    playing = setInterval(tick, +speed.value);
  }
  const onKey = (e) => {
    if (e.target.matches('input, textarea, select')) return;
    if (e.key === 'ArrowRight') go(t + 1);
    else if (e.key === 'ArrowLeft') go(t - 1);
    else if (e.key === ' ') { e.preventDefault(); toggle(); }
  };
  window.addEventListener('keydown', onKey);
  ctx.onLeave(() => { stop(); window.removeEventListener('keydown', onKey); });
  render();
}
