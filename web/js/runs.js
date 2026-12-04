// 演化實驗:建立執行、列表、結果檢視(heat cube、elite、行為規則、重播)
import {
  h, add, clear, api, guard, toast, pct, num, fixed, when, duration, STAT_LABELS, statKeys, descLabel,
  STATUS_NAMES, allocBars, allocText, statsLine, behaviorTable, pointValueItems, pointValueVerdict, applyBalanceRules,
  tagBadges,
} from './util.js';
import { lineChart, barChart, pointValueChart } from './charts.js';

// ------------------------------------------------------------------ 列表 + 建立

export async function runsPage(root, ctx) {
  const [info, bots] = await Promise.all([ctx.info(), api('GET', '/api/bots')]);
  const listBox = h('div');
  const formCard = buildRunForm(info, bots);
  clear(root).append(h('div', { class: 'cols-2' }, formCard, h('div', { class: 'card' }, h('h2', {}, '執行紀錄'), listBox)));

  async function refresh() {
    const runs = await api('GET', '/api/runs');
    renderList(listBox, runs);
    return runs.some((r) => r.status === 'running' || r.status === 'queued');
  }
  await refresh();
  const timer = setInterval(async () => { try { await refresh(); } catch { /* 忽略暫時錯誤 */ } }, 1500);
  ctx.onLeave(() => clearInterval(timer));
}

function renderList(box, runs) {
  clear(box);
  if (!runs.length) { box.append(h('div', { class: 'empty-state' }, '尚無執行紀錄。從左側設定並開始一次演化。')); return; }
  box.append(h('table', {},
    h('thead', {}, h('tr', {}, h('th', {}, '名稱'), h('th', {}, '類型'), h('th', {}, '狀態'), h('th', {}, '進度'),
      h('th', { class: 'num' }, '覆蓋率'), h('th', { class: 'num' }, '最高勝率'), h('th', {}, '建立時間'))),
    h('tbody', {}, runs.map((r) => {
      const p = r.progress || {};
      const frac = p.total ? p.done / p.total : (r.status === 'done' ? 1 : 0);
      const m = r.summary && r.summary.metrics;
      return h('tr', { class: 'clickable', onclick: () => { location.hash = `#/runs/${r.id}`; } },
        h('td', {}, r.name, h('div', { class: 'muted small mono' }, r.id)),
        h('td', {}, r.kind === 'balance' ? '階段一平衡' : `演化 · 階段${(r.config.phase || 1) === 2 ? '二' : '一'}`),
        h('td', {}, h('span', { class: `badge ${r.status}`, title: r.error || '' }, STATUS_NAMES[r.status] || r.status)),
        h('td', { style: { minWidth: '110px' } }, h('div', { class: 'progress' }, h('div', { style: { width: `${frac * 100}%` } })),
          h('div', { class: 'muted small num' }, p.total ? `${p.done}/${p.total}` : '')),
        h('td', { class: 'num' }, m ? pct(m.coverage, 1) : '—'),
        h('td', { class: 'num' }, m ? pct(m.max_win_rate, 1) : '—'),
        h('td', { class: 'small' }, when(r.created_at)));
    }))));
}

const PARAM_LABELS = {
  range: '攻擊距離/點', hp: '血量/點', atk: '攻擊力/點', agi: '敏捷/點', def: '防禦力/點',
  base_range: '基礎攻擊距離', base_hp: '基礎血量', base_atk: '基礎攻擊力', base_agi: '基礎敏捷', base_def: '基礎防禦力',
  defend_multiplier: '防禦傷害倍率', min_damage: '傷害下限',
};

function buildRunForm(info, bots) {
  const d = info.default_evolve;
  const r0 = d.rules;
  const st = {
    kind: 'evolve', name: '', phase: 1,
    evolve_behavior: false, max_rules: info.gene.max_rules,
    bots: Object.fromEntries(bots.map((b) => [b.id, b.builtin])),
    init_size: 200, iterations: 3000, matches: 10, mutation_k: 3, batch_size: 32, seed: 42, bins: 6,
    desc: [...d.descriptors.names], calibrate: false,
    band_target: 0.5, band_lo: 0.4, band_hi: 0.6,
    coevo: false, every_k: 500, trials: 4,
    board_size: r0.board_size, max_turns: r0.max_turns, total_points: r0.total_points, defense_stat: r0.defense_stat,
    pp: { ...r0.per_point }, base: { ...r0.base }, min_damage: r0.min_damage, defend_multiplier: r0.defend_multiplier,
    outer_iterations: 20, method: 'equalize', sigma: 0.25, step: 0.5, threshold: 0.8, penalty_weight: 1, coverage_weight: 0,
    save_ratio: 0.9, target_variance: 0, patience: 6, value_samples: 300, value_weight: 10, value_tolerance: 0.003,
    // 攻擊力預設不調:血量與攻擊力只有比例有意義,固定攻擊力當單位
    tune: { range: [0.25, 1.5], hp: [1, 10], atk: [0.5, 3], agi: [0.25, 1.5], def: [0.1, 2] },
    tune_on: { range: true, hp: true, atk: false, agi: true, def: true },
  };
  const jsonBox = h('textarea', { rows: 14, spellcheck: false });
  const kindBox = h('div');
  const descBox = h('div');

  const numField = (label, key, step = 1, obj = st, title = '') => h('div', { class: 'field' },
    h('label', { title }, label),
    h('input', { type: 'number', step, value: obj[key], oninput: (e) => { obj[key] = e.target.value === '' ? '' : Number(e.target.value); sync(); } }));

  function buildConfig() {
    const evolve = {
      phase: st.phase,
      genes: st.evolve_behavior ? ['allocation', 'behavior'] : ['allocation'],
      max_rules: st.max_rules,
      bots: Object.entries(st.bots).filter(([, v]) => v).map(([k]) => k),
      init_size: st.init_size, iterations: st.iterations, matches: st.matches, mutation_k: st.mutation_k,
      batch_size: st.batch_size, threads: 0, seed: st.seed,
      band: { target: st.band_target, lo: st.band_lo, hi: st.band_hi },
      descriptors: { bins: st.bins, names: [...st.desc], calibrate: st.calibrate },
      coevolution: { enabled: st.coevo, every_k: st.every_k, trials: st.trials },
      rules: {
        board_size: st.board_size, max_turns: st.max_turns, total_points: st.total_points, defense_stat: st.defense_stat,
        per_point: { ...st.pp }, base: { ...st.base }, min_damage: st.min_damage, defend_multiplier: st.defend_multiplier,
      },
      history_every: Math.max(1, Math.round((st.init_size + st.iterations) / 60)),
    };
    if (st.kind === 'evolve') return evolve;
    evolve.phase = 1;
    const tune = Object.fromEntries(statKeys({ defense_stat: st.defense_stat }).filter((k) => st.tune_on[k]).map((k) => [k, st.tune[k]]));
    return {
      evolve, outer_iterations: st.outer_iterations, method: st.method, sigma: st.sigma, step: st.step, tune,
      value_samples: st.value_samples, value_weight: st.value_weight, value_tolerance: st.value_tolerance,
      win_rate_threshold: st.threshold, penalty_weight: st.penalty_weight, coverage_weight: st.coverage_weight,
      save_ratio: st.save_ratio, target_variance: st.target_variance, patience: st.patience,
    };
  }
  function sync() { jsonBox.value = JSON.stringify(buildConfig(), null, 2); }

  function renderDesc() {
    const opts = info.descriptors;
    clear(descBox).append(
      h('div', { class: 'fields', style: { gridTemplateColumns: 'repeat(3, 1fr)' } },
        [0, 1, 2].map((i) => h('div', { class: 'field' }, h('label', {}, `第 ${i + 1} 維`),
          h('select', { onchange: (e) => {
            const v = e.target.value;
            const j = st.desc.indexOf(v);
            if (j >= 0 && j !== i) st.desc[j] = st.desc[i];  // 與其他維度互換,避免重複
            st.desc[i] = v; renderDesc(); sync();
          } }, opts.map((o) => h('option', { value: o.name, selected: o.name === st.desc[i] }, o.label)))))),
      h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: st.calibrate, onchange: (e) => { st.calibrate = e.target.checked; sync(); } }),
        '依初始族群的實測分布決定分格範圍(第 2~98 百分位)'),
      h('p', { class: 'muted small', style: { margin: 0 } }, '未校準時的預設範圍:回合 1~回合上限、平均距離 1~8(規則書實測)、行動比例 0~1。技能出現前「最大單回合傷害」幾乎只有兩種值,建議改用行動比例。'));
  }

  function renderKind() {
    clear(kindBox);
    if (st.kind === 'evolve') {
      kindBox.append(
        h('div', { class: 'field' }, h('label', {}, '階段'),
          h('select', { onchange: (e) => { st.phase = Number(e.target.value); sync(); } },
            h('option', { value: 1, selected: st.phase === 1 }, '階段一:fitness = 勝率(找出過強/過弱組合)'),
            h('option', { value: 2, selected: st.phase === 2 }, '階段二:fitness = −|勝率 − 目標|(找行為)'))),
        h('div', { class: 'fields' },
          numField('目標勝率', 'band_target', 0.05), numField('區間下限', 'band_lo', 0.05), numField('區間上限', 'band_hi', 0.05)),
        h('h3', {}, '協同演化'),
        h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: st.coevo, onchange: (e) => { st.coevo = e.target.checked; sync(); } }),
          '啟用:每 K 次評估更新玩家 bot 群配點,並重新評估 archive(階段一建議關閉)'),
        h('div', { class: 'fields' }, numField('K', 'every_k'), numField('每 bot 嘗試數', 'trials')));
    } else {
      const tuneRows = statKeys({ defense_stat: st.defense_stat }).map((k) => h('div', { class: 'fields', style: { gridTemplateColumns: '110px 1fr 1fr' } },
        h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: st.tune_on[k], onchange: (e) => { st.tune_on[k] = e.target.checked; sync(); } }), STAT_LABELS[k]),
        h('input', { type: 'number', step: 0.05, value: st.tune[k][0], oninput: (e) => { st.tune[k][0] = Number(e.target.value); sync(); } }),
        h('input', { type: 'number', step: 0.05, value: st.tune[k][1], oninput: (e) => { st.tune[k][1] = Number(e.target.value); sync(); } })));
      add(kindBox,
        h('p', { class: 'muted small' }, '外層迴圈:調整換算比例 → 整套 MAP-Elites 重跑(fitness = 勝率、協同演化關閉)→ 評分(勝率變異數、最高勝率超標、每點價值落差);變異數降到上一版的「保存比例」以下就存一份版本 v1→v2→…。「每點拉平」依量測到的每點價值直接調整換算(建議);爬山法/隨機取樣可另在設定 JSON 的 tune 中加入基礎值、傷害下限等參數(如 "base_agi": [0, 3])。也可以到上方「換算平衡」頁操作。'),
        h('div', { class: 'fields' },
          numField('外層迭代數', 'outer_iterations'),
          h('div', { class: 'field' }, h('label', {}, '方法'), h('select', { onchange: (e) => { st.method = e.target.value; sync(); } },
            h('option', { value: 'equalize', selected: st.method === 'equalize' }, '每點拉平'),
            h('option', { value: 'hill_climb', selected: st.method === 'hill_climb' }, '爬山法'),
            h('option', { value: 'random', selected: st.method === 'random' }, '隨機取樣'))),
          numField('拉平步長', 'step', 0.05, st, '每點拉平:單次調整的最大幅度(對數尺度)'), numField('擾動 σ', 'sigma', 0.05, st, '爬山法的對數尺度擾動'),
          numField('價值抽樣數', 'value_samples', 50, st, '量測每點價值的抽樣配點數(0 = 不量測;每點拉平需要)'),
          numField('落差權重', 'value_weight', 1), numField('落差容忍值', 'value_tolerance', 0.001),
          numField('最高勝率門檻', 'threshold', 0.05), numField('超標懲罰權重', 'penalty_weight', 0.1),
          numField('覆蓋率權重', 'coverage_weight', 0.1), numField('保存比例', 'save_ratio', 0.05), numField('目標變異數', 'target_variance', 0.005),
          numField('耐心(次)', 'patience')),
        h('label', {}, '調整項目與每點換算的範圍(下限 / 上限);攻擊力預設不調,當作單位'), tuneRows);
    }
  }

  const form = h('div', { class: 'card stack' },
    h('h2', {}, '新增執行'),
    h('div', { class: 'fields', style: { gridTemplateColumns: '1fr 1fr' } },
      h('div', { class: 'field' }, h('label', {}, '類型'),
        h('select', { onchange: (e) => { st.kind = e.target.value; renderKind(); sync(); } },
          h('option', { value: 'evolve' }, 'MAP-Elites 演化'), h('option', { value: 'balance' }, '階段一平衡(外層迴圈)'))),
      h('div', { class: 'field' }, h('label', {}, '名稱'), h('input', { placeholder: '例如:基準 v1', oninput: (e) => { st.name = e.target.value; } }))),
    h('div', {},
      h('h3', {}, 'MAP-Elites'),
      h('div', { class: 'fields' },
        numField('N 初始數', 'init_size', 1, st, '隨機生成的初始敵人數'), numField('T 迭代', 'iterations', 1, st, '突變產生的子代數'),
        numField('M 場數', 'matches', 1, st, '對每種 bot 策略各打幾場'), numField('k 突變點數', 'mutation_k'),
        numField('亂數種子', 'seed'), numField('每維格數', 'bins'), numField('平行批次', 'batch_size', 1, st, '每批平行評估的子代數;不影響結果可重現性')),
      h('h3', {}, '演化範圍(規則書 §6:先只演化配點,最後才演化行為)'),
      h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: true, disabled: true }), '配點(總點數不變,移動 1~k 點)'),
      h('label', { class: 'check', title: '技能庫尚未設計(規則書 §9)' }, h('input', { type: 'checkbox', disabled: true }), h('span', { class: 'muted' }, '技能組(尚未設計)')),
      h('div', { class: 'row center' },
        h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: st.evolve_behavior, onchange: (e) => { st.evolve_behavior = e.target.checked; sync(); } }),
          '行為模式(未勾選時固定為「靠近並攻擊」)'),
        h('span', { class: 'small' }, '規則數上限'), h('input', { type: 'number', min: 0, max: info.gene.max_rules, value: st.max_rules, style: { width: '64px' },
          oninput: (e) => { st.max_rules = Number(e.target.value); sync(); } })),
      h('h3', {}, '行為描述子(archive 的三個維度,皆以敵人觀點計算)'), descBox,
      h('label', {}, '玩家 bot 群'),
      h('div', { class: 'row', style: { gap: '4px 14px' } }, bots.map((b) => h('label', { class: 'check' },
        h('input', { type: 'checkbox', checked: st.bots[b.id], onchange: (e) => { st.bots[b.id] = e.target.checked; sync(); } }),
        b.name, b.builtin ? '' : h('span', { class: 'muted small' }, '(自訂)')))),
    ),
    h('details', {},
      h('summary', {}, '規則參數(棋盤、每點換算、基礎值、防禦)'),
      h('p', { class: 'muted small' }, '預設值為「換算平衡」頁目前套用的換算;在這裡修改只影響這一次執行。'),
      h('div', { class: 'fields' },
        numField('棋盤邊長', 'board_size'), numField('回合上限', 'max_turns'), numField('總點數 P', 'total_points'),
        numField('攻擊距離/點', 'range', 0.05, st.pp), numField('血量/點', 'hp', 0.5, st.pp),
        numField('攻擊力/點', 'atk', 0.1, st.pp), numField('敏捷/點', 'agi', 0.05, st.pp),
        numField('基礎攻擊距離', 'range', 0.5, st.base, '射程 = 基礎值 + 點數 × 每點換算'), numField('基礎敏捷', 'agi', 0.5, st.base),
        numField('傷害下限', 'min_damage', 0.5, st, '單次傷害 = max(下限, 攻擊力 − 防禦力)【待定】'),
        numField('防禦傷害倍率', 'defend_multiplier', 0.05)),
      h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: st.defense_stat, onchange: (e) => { st.defense_stat = e.target.checked; if (st.kind === 'balance') renderKind(); sync(); } }),
        '防禦力成為第五項配點【規則書 §9 待定】(建議同時把 P 提高,例如 50)'),
      h('div', { class: 'fields' }, numField('防禦力/點', 'def', 0.05, st.pp), numField('基礎防禦力', 'def', 0.5, st.base, '未啟用防禦配點時,雙方共用此固定防禦力'))),
    h('div', {}, h('h3', {}, '演化設定'), kindBox),
    h('details', {}, h('summary', {}, '設定 JSON(送出時以此為準,可直接修改)'), jsonBox),
    h('div', { class: 'btns' }, h('button', { class: 'primary', onclick: submit }, '開始執行')));

  async function submit() {
    let config;
    try { config = JSON.parse(jsonBox.value); } catch (e) { toast(`設定 JSON 格式錯誤:${e.message}`, 'error'); return; }
    const run = await guard(() => api('POST', '/api/runs', { kind: st.kind, name: st.name, config }));
    toast('已加入佇列');
    location.hash = `#/runs/${run.id}`;
  }
  renderDesc();
  renderKind();
  sync();
  return form;
}

// ------------------------------------------------------------------ 詳細

export async function runDetailPage(root, ctx, runId) {
  const header = h('div', { class: 'card' });
  const body = h('div', { class: 'stack' });
  clear(root).append(h('div', { class: 'stack' }, header, body));
  let loadedKey = null;
  let version = ctx.params.version || '';

  async function refresh() {
    const run = await api('GET', `/api/runs/${runId}`);
    renderHeader(header, run);
    const key = `${run.status}|${version}`;
    if (run.status === 'done' && loadedKey !== key) {
      loadedKey = key;
      await renderResults(body, run, version, (v) => { version = v; loadedKey = null; refresh(); }, ctx);
    } else if (run.status !== 'done' && loadedKey !== key) {
      loadedKey = key;
      clear(body).append(h('div', { class: 'card empty-state' },
        run.status === 'failed' ? `執行失敗:${run.error || ''}` : run.status === 'cancelled' ? '已取消' : '執行中,完成後顯示結果…'));
    }
    return run.status === 'running' || run.status === 'queued';
  }
  await refresh();
  const timer = setInterval(async () => {
    try { if (!(await refresh())) clearInterval(timer); } catch { /* 略過 */ }
  }, 1000);
  ctx.onLeave(() => clearInterval(timer));
}

function renderHeader(box, run) {
  const p = run.progress || {};
  const frac = p.total ? p.done / p.total : run.status === 'done' ? 1 : 0;
  clear(box).append(
    h('div', { class: 'row center' },
      h('div', { class: 'grow' },
        h('a', { href: '#/runs', class: 'small' }, '← 執行紀錄'),
        h('h1', {}, run.name, ' ', h('span', { class: `badge ${run.status}` }, STATUS_NAMES[run.status])),
        h('div', { class: 'muted small' },
          `${run.kind === 'balance' ? '階段一平衡' : `MAP-Elites 演化 · 階段${(run.config.phase || 1) === 2 ? '二' : '一'}`} · ${run.id} · 建立 ${when(run.created_at)}`,
          p.elapsed_sec !== undefined ? ` · 耗時 ${duration(p.elapsed_sec)}` : '',
          p.kind === 'balance' && run.status === 'running' ? ` · 外層 ${p.outer_done + 1}/${p.outer_total}` : '')),
      h('div', { class: 'btns' },
        (run.status === 'running' || run.status === 'queued')
          ? h('button', { class: 'danger', onclick: () => del(run, '取消並刪除此執行?') }, '取消')
          : h('button', { class: 'danger', onclick: () => del(run, '刪除此執行與所有輸出?') }, '刪除'))),
    run.status !== 'done' ? h('div', { style: { marginTop: '10px' } },
      h('div', { class: 'progress' }, h('div', { style: { width: `${frac * 100}%` } })),
      h('div', { class: 'muted small num' }, p.total ? `評估 ${p.done}/${p.total}${p.filled !== undefined ? ` · 已填 ${p.filled} 格` : ''}` : '')) : '',
    run.error ? h('p', { style: { color: 'var(--critical)' } }, `錯誤:${run.error}`) : '');
}

async function del(run, msg) {
  if (!confirm(msg)) return;
  await guard(() => api('DELETE', `/api/runs/${run.id}`));
  location.hash = '#/runs';
}

async function renderResults(box, run, version, setVersion, ctx) {
  const q = version ? `?version=${version}` : '';
  const archive = await api('GET', `/api/runs/${run.id}/archive${q}`);
  clear(box);
  if (run.kind === 'balance') box.append(await balancePanel(run, version, setVersion, ctx));
  const m = archive.metrics;
  const cfg = archive.config;
  const band = cfg.fitness === 'band';
  const evolvesBehavior = (cfg.genes || []).includes('behavior');
  box.append(h('div', { class: 'tiles' },
    tile('覆蓋率', pct(m.coverage, 1), `${m.filled} / ${cfg.descriptors.bins ** 3} 格`),
    tile('最高勝率', pct(m.max_win_rate, 1), m.max_win_rate > 0.8 ? '過強組合存在' : ''),
    tile('平均勝率', pct(m.mean_win_rate, 1), `最低 ${pct(m.min_win_rate, 1)}`),
    tile('勝率變異數', fixed(m.win_rate_variance, 4), '階段一平衡的主要指標'),
    tile(`勝率 ${pct(cfg.band.lo)}~${pct(cfg.band.hi)}`, `${m.in_band}`, `個 elite(共 ${m.filled})`),
    tile('最高 fitness', fixed(m.max_fitness, 3), band ? '−|勝率 − 目標|' : '= 勝率'),
    evolvesBehavior ? tile('死規則', `${m.dead_rules} / ${m.total_rules}`, `平均每個 elite ${num(m.mean_rules, 1)} 條規則`) : '',
  ));
  box.append(archiveExplorer(run, archive, version));
  const histBox = h('div'), fitBox = h('div'), statBox = h('div');
  box.append(h('div', { class: 'cols-3' },
    h('div', { class: 'card' }, h('h2', {}, '覆蓋率變化'), histBox),
    h('div', { class: 'card' }, h('h2', {}, 'Fitness 變化'), fitBox),
    h('div', { class: 'card' }, h('h2', {}, '各數值使用率'), h('p', { class: 'muted small' }, 'archive 內 elite 的平均配點'), statBox)));
  const hist = archive.history;
  lineChart(histBox, { series: [{ name: '覆蓋率', color: '#257de0', points: hist.map((r) => [r.evaluations, r.coverage]) }],
    xLabel: '評估次數', yMin: 0, formatY: (v) => pct(v), height: 180 });
  lineChart(fitBox, { series: [
    { name: '最高', color: '#257de0', points: hist.map((r) => [r.evaluations, r.max_fitness]) },
    { name: '平均', color: '#f47230', points: hist.map((r) => [r.evaluations, r.mean_fitness]) }],
  xLabel: '評估次數', formatY: (v) => num(v, 2), height: 180 });
  barChart(statBox, { items: statKeys(cfg.rules).map((k) => ({ label: STAT_LABELS[k], value: m.stat_mean[k], note: `佔總點數 ${pct(m.stat_share[k], 1)}` })),
    color: '#257de0', max: cfg.rules.total_points / 2, format: (v) => `${num(v, 1)} 點` });
  if (archive.coevolution && archive.coevolution.length) box.append(coevoPanel(archive));
  box.append(filesPanel(run, version));
}

function tile(k, v, sub) {
  return h('div', { class: 'tile' }, h('div', { class: 'k' }, k), h('div', { class: 'v num' }, v), sub ? h('div', { class: 's' }, sub) : '');
}

const METHOD_NAMES = { equalize: '每點拉平', hill_climb: '爬山法', random: '隨機取樣' };
const STAT_COLORS = { range: '#257de0', hp: '#0aac23', atk: '#dc3c3d', agi: '#f47230', def: '#7d55c7' };

async function balancePanel(run, version, setVersion, ctx) {
  const bal = await api('GET', `/api/runs/${run.id}/balance`);
  const params = bal.steps.length ? Object.keys(bal.steps[0].params) : [];
  const best = bal.steps.find((x) => x.iteration === bal.best_iteration) || bal.steps.find((x) => x.score === bal.best_score);
  const hasValues = !!bal.point_values;
  const tol = bal.value_tolerance ?? 0.003;
  const chartBox = h('div'), valueBox = h('div'), gapBox = h('div'), linesBox = h('div');
  const unfixable = bal.unfixable || [];
  const card = h('div', { class: 'card stack' },
    h('div', { class: 'row center' },
      h('h2', { class: 'grow', style: { margin: 0 } }, '平衡外層迴圈', h('span', { class: 'muted small' }, ` · 方法:${METHOD_NAMES[bal.method] || bal.method || '爬山法'}`)),
      h('button', { class: 'primary', onclick: async () => { await applyBalanceRules(run, bal.best_rules, ctx); } }, '套用最佳換算為目前換算'),
      h('label', { style: { margin: 0 } }, '檢視版本'),
      h('select', { style: { width: 'auto' }, onchange: (e) => setVersion(e.target.value) },
        h('option', { value: '', selected: !version }, '最佳'),
        Array.from({ length: bal.versions }, (_, i) => h('option', { value: `v${i + 1}`, selected: version === `v${i + 1}` }, `v${i + 1}`)))),
    h('div', { class: 'muted small' }, `停止原因:${bal.stop_reason} · 最佳為第 ${best ? best.iteration : '?'} 次迭代(分數 ${fixed(bal.best_score, 4)})· 保存 ${bal.versions} 個版本`),
    h('div', { class: 'small' }, '最佳換算:', params.map((p) => `${PARAM_LABELS[p] || p} ${num(best?.params[p], 3)}`).join(' · ')),
    hasValues ? h('div', { class: 'cols-2', style: { gridTemplateColumns: '1fr 1fr' } },
      h('div', {}, h('h3', { style: { marginTop: 0 } }, '最佳換算的每點價值'), valueBox, pointValueVerdict(bal.point_values, bal.best_rules, tol)),
      h('div', {}, h('h3', { style: { marginTop: 0 } }, '換算無法修正的項目'),
        unfixable.length
          ? h('ul', { class: 'small', style: { margin: 0, paddingLeft: '18px' } }, unfixable.map((u) => h('li', {},
            h('strong', {}, u.label), `(每點比目標${u.deviation > 0 ? '高' : '低'} ${(Math.abs(u.deviation) * 100).toFixed(2)}%):${u.reason}`)))
          : h('p', { class: 'small', style: { margin: 0 } }, '沒有:各項每點價值都在容忍範圍內。'),
        h('p', { class: 'muted small' }, '「需改規則」表示即使把換算推到範圍邊界,這一項每點仍明顯比其他項目強或弱:問題出在規則本身(例如移動與先手的結算方式),要修改規則或放寬範圍才能改善。'))) : '',
    hasValues ? h('div', { class: 'cols-2', style: { gridTemplateColumns: '1fr 1fr' } },
      h('div', {}, h('h3', { style: { marginTop: 0 } }, '每點價值落差'), gapBox),
      h('div', {}, h('h3', { style: { marginTop: 0 } }, '各項每點價值'), linesBox)) : '',
    h('div', {}, h('h3', { style: { marginTop: 0 } }, '勝率變異數'), chartBox),
    h('div', { style: { overflowX: 'auto' } }, h('table', {},
      h('thead', {}, h('tr', {}, h('th', {}, '#'), params.map((p) => h('th', { class: 'num' }, PARAM_LABELS[p] || p)),
        hasValues ? h('th', { class: 'num' }, '價值落差') : '',
        h('th', { class: 'num' }, '覆蓋率'), h('th', { class: 'num' }, '最高勝率'), h('th', { class: 'num' }, '變異數'),
        h('th', { class: 'num' }, '分數'), h('th', {}, '結果'))),
      h('tbody', {}, bal.steps.map((st) => h('tr', { class: st.saved_version ? 'clickable' : '', onclick: st.saved_version ? () => setVersion(`v${st.saved_version}`) : null },
        h('td', {}, st.iteration), params.map((p) => h('td', { class: 'num' }, num(st.params[p], 3))),
        hasValues ? h('td', { class: 'num' }, pct(st.point_values.gap, 2)) : '',
        h('td', { class: 'num' }, pct(st.metrics.coverage, 1)), h('td', { class: 'num' }, pct(st.metrics.max_win_rate, 1)),
        h('td', { class: 'num' }, fixed(st.metrics.win_rate_variance, 4)), h('td', { class: 'num' }, fixed(st.score, 4)),
        h('td', {}, st.accepted ? '✓ 採用' : h('span', { class: 'muted' }, '捨棄'), st.over_threshold ? h('span', { class: 'muted small' }, ' · 超標') : '',
          st.saved_version ? h('strong', {}, ` · 存為 v${st.saved_version}`) : '')))))));
  lineChart(chartBox, { series: [{ name: '勝率變異數', color: '#257de0', points: bal.steps.map((s) => [s.iteration, s.metrics.win_rate_variance]) }],
    xLabel: '外層迭代', yMin: 0, formatY: (v) => fixed(v, 3), height: 160 });
  if (hasValues) {
    pointValueChart(valueBox, { items: pointValueItems(bal.point_values, bal.best_rules), mean: bal.point_values.mean_value, tolerance: tol });
    lineChart(gapBox, { series: [{ name: '落差', color: '#dc3c3d', points: bal.steps.map((s) => [s.iteration, s.point_values.gap]) }],
      xLabel: '外層迭代', yMin: 0, formatY: (v) => `${(v * 100).toFixed(1)}%`, height: 180 });
    lineChart(linesBox, { series: statKeys(bal.best_rules).map((k) => ({ name: STAT_LABELS[k], color: STAT_COLORS[k],
      points: bal.steps.map((s) => [s.iteration, s.point_values.values[k]]) })),
    xLabel: '外層迭代', formatY: (v) => `${(v * 100).toFixed(1)}%`, height: 180 });
  }
  return card;
}

function coevoPanel(archive) {
  return h('div', { class: 'card' }, h('h2', {}, '協同演化紀錄'),
    h('table', {}, h('thead', {}, h('tr', {}, h('th', {}, '評估次數'), h('th', {}, 'bot'), h('th', {}, '配點變化'), h('th', { class: 'num' }, 'bot 勝率'))),
      h('tbody', {}, archive.coevolution.flatMap((ev) => ev.bots.map((b) => h('tr', {},
        h('td', { class: 'num' }, ev.evaluations), h('td', {}, b.bot),
        h('td', { class: 'small' }, allocText(b.before), ' → ', allocText(b.after)),
        h('td', { class: 'num' }, `${pct(b.win_rate_before, 1)} → ${pct(b.win_rate_after, 1)}`)))))));
}

function filesPanel(run, version) {
  const prefix = run.kind === 'balance' ? (version ? `versions/${version}/` : 'best/') : '';
  const names = ['report.md', 'heatcube.html', 'archive.json', 'archive.csv', 'history.csv', 'summary.json', 'config.json'];
  const extra = run.kind === 'balance' ? ['balance.json', 'balance_log.csv'] : [];
  const link = (f) => h('a', { class: 'btn small', href: `/api/runs/${run.id}/files/${f}`, target: '_blank' }, f.split('/').pop());
  return h('div', { class: 'card' }, h('h2', {}, '輸出檔案'),
    h('div', { class: 'btns' }, names.map((n) => link(prefix + n)), extra.map(link)));
}

// ------------------------------------------------------------------ Archive:heat cube + elite

function archiveExplorer(run, archive, version) {
  const cfg = archive.config;
  const names = cfg.descriptors.names;
  const prefix = run.kind === 'balance' ? (version ? `versions/${version}/` : 'best/') : '';
  const st = { elite: archive.metrics.best_elite_id, sort: 'fitness', school: 0 };
  const analysis = archive.analysis || { schools: [], overview: '' };
  const schoolName = (id) => analysis.schools.find((x) => x.id === id)?.name || '';
  const frame = h('iframe', { class: 'cube-frame', src: `/api/runs/${run.id}/files/${prefix}heatcube.html`, title: 'Heat cube' });
  const listBox = h('div');
  const eliteBox = h('div');
  const schoolBox = h('div', { class: 'card stack' });

  // heat cube 與頁面互相同步選取的 elite
  const onMsg = (ev) => {
    if (ev.source !== frame.contentWindow || !ev.data) return;
    if (ev.data.type === 'mohny-cube-height') frame.style.height = `${Math.ceil(ev.data.height) + 4}px`;
    if (ev.data.type === 'mohny-select-elite') { st.elite = ev.data.id; renderList(); renderElite(); }
  };
  window.addEventListener('message', onMsg);
  const focusCube = () => frame.contentWindow?.postMessage({ type: 'mohny-focus-elite', id: st.elite }, '*');

  const card = h('div', { class: 'stack' },
    analysis.schools.length ? schoolBox : '',
    h('div', { class: 'card stack' },
      h('div', { class: 'row center' },
        h('h2', { class: 'grow', style: { margin: 0 } }, `Archive(3 維 × 各 ${cfg.descriptors.bins} 格)`),
        h('a', { class: 'btn small', href: frame.src, target: '_blank' }, '在新分頁開啟 heat cube')),
      h('div', { class: 'muted small' }, `三軸:${cfg.descriptors.labels.join(' × ')}${cfg.descriptors.calibrated ? '(分格範圍由初始族群校準)' : ''}`),
      frame),
    h('div', { class: 'card' }, listBox),
    eliteBox);

  function sorted() {
    const key = { fitness: (e) => e.fitness, win_rate: (e) => e.win_rate, rules: (e) => e.behavior.rules.length, dead: (e) => e.dead_rules.length }[st.sort];
    return archive.elites.filter((e) => !st.school || e.school === st.school).sort((a, b) => key(b) - key(a) || a.id - b.id);
  }

  // 流派:自動分群的結果;點選流派會篩選列表並選取代表 elite
  function renderSchools() {
    clear(schoolBox).append(
      h('div', { class: 'row center' },
        h('h2', { class: 'grow', style: { margin: 0 } }, `流派分析(${analysis.schools.length})`),
        st.school ? h('button', { class: 'small', onclick: () => { st.school = 0; renderSchools(); renderList(); } }, '顯示全部 elite') : '',
        h('a', { class: 'btn small', href: `/api/runs/${run.id}/files/${prefix}report.md`, target: '_blank' }, '下載分析報告')),
      h('p', { class: 'small', style: { margin: 0 } }, analysis.overview),
      h('div', { class: 'school-grid' }, analysis.schools.map((sc) => h('div', {
        class: `school${st.school === sc.id ? ' active' : ''}`,
        onclick: () => {
          st.school = st.school === sc.id ? 0 : sc.id;
          if (st.school) st.elite = sc.representative;
          renderSchools(); renderList(); renderElite(); focusCube();
        },
      },
      h('h3', {}, `${sc.id}. ${sc.name}`),
      h('div', { class: 'muted small' }, `${sc.size} 個 elite · 平均勝率 ${pct(sc.mean_win_rate, 1)}(最高 ${pct(sc.max_win_rate, 1)})· 代表 #${sc.representative}`),
      sc.traits.length ? h('ul', { class: 'small' }, sc.traits.map((t) => h('li', {}, t))) : ''))),
      h('p', { class: 'muted small', style: { margin: 0 } }, '依配點比例、行為描述子與對各 bot 勝率自動分群(k-means,群數取輪廓係數最高者);特徵列出與整體相比最突出的幾項。點選流派可篩選下方列表。'));
  }

  function renderList() {
    const list = sorted();
    const shown = list.slice(0, 40);
    const sel = list.find((e) => e.id === st.elite);
    if (sel && !shown.includes(sel)) shown.push(sel);
    clear(listBox).append(
      h('div', { class: 'row center' },
        h('h2', { class: 'grow', style: { margin: 0 } }, `Elite 列表(${list.length})`, st.school ? h('span', { class: 'muted small' }, ` · 流派 ${st.school}:${schoolName(st.school)}`) : ''),
        analysis.schools.length ? h('select', { style: { width: 'auto' }, onchange: (e) => { st.school = Number(e.target.value); renderSchools(); renderList(); } },
          h('option', { value: 0, selected: !st.school }, '全部流派'),
          analysis.schools.map((sc) => h('option', { value: sc.id, selected: st.school === sc.id }, `${sc.id}. ${sc.name}`))) : '',
        h('span', { class: 'small' }, '排序'),
        h('select', { style: { width: 'auto' }, onchange: (e) => { st.sort = e.target.value; renderList(); } },
          [['fitness', 'fitness'], ['win_rate', '勝率'], ['rules', '規則數'], ['dead', '死規則數']].map(([v, t]) => h('option', { value: v, selected: st.sort === v }, t)))),
      h('div', { style: { maxHeight: '360px', overflowY: 'auto', marginTop: '8px' } },
        h('table', {}, h('thead', {}, h('tr', {}, h('th', {}, '#'), h('th', {}, '格子'), h('th', {}, '配點'),
          h('th', { class: 'num' }, '勝率'), h('th', { class: 'num' }, 'fitness'), names.map((n) => h('th', { class: 'num' }, descLabel(n))), h('th', {}, '行為'),
          analysis.schools.length ? h('th', {}, '流派 · 標籤') : '')),
        h('tbody', {}, shown.map((e) => h('tr', { class: `clickable${st.elite === e.id ? ' selected' : ''}`, onclick: () => { st.elite = e.id; renderList(); renderElite(); focusCube(); } },
          h('td', {}, e.id), h('td', { class: 'mono' }, `(${e.cell.join(',')})`),
          h('td', { class: 'mono small' }, statKeys(cfg.rules).map((k) => e.allocation[k] ?? 0).join('/')),
          h('td', { class: 'num' }, pct(e.win_rate, 1)), h('td', { class: 'num' }, fixed(e.fitness, 3)),
          names.map((n) => h('td', { class: 'num' }, num(e.descriptors[n], 2))),
          h('td', { class: 'small' }, e.behavior.rules.length ? `${e.behavior.rules.length} 條${e.dead_rules.length ? `(死 ${e.dead_rules.length})` : ''}` : h('span', { class: 'muted' }, '預設')),
          analysis.schools.length ? h('td', { class: 'small', title: schoolName(e.school) }, `${e.school} · `, (e.tags || []).slice(0, 2).join('、')) : ''))))));
  }

  function renderElite() {
    clear(eliteBox);
    const e = archive.elites.find((x) => x.id === st.elite);
    if (e) eliteBox.append(eliteCard(run, archive, e, version));
  }

  if (analysis.schools.length) renderSchools();
  renderList();
  renderElite();
  // 頁面離開(元素移除)時解除監聽
  const obs = new MutationObserver(() => { if (!card.isConnected) { window.removeEventListener('message', onMsg); obs.disconnect(); } });
  requestAnimationFrame(() => obs.observe(document.body, { childList: true, subtree: true }));
  return card;
}

function eliteCard(run, archive, e, version) {
  const cfg = archive.config;
  const matchSel = archive.bots.map(() => 0);
  const selected = new Set(cfg.descriptors.names);
  return h('div', { class: 'card stack' },
    h('div', { class: 'row center' },
      h('h2', { class: 'grow', style: { margin: 0 } }, `Elite #${e.id}`, h('span', { class: 'muted small' }, ` 格子 (${e.cell.join(', ')}) · 第 ${e.born} 次評估產生`)),
      h('a', { class: 'btn primary', href: `#/play?run=${run.id}&elite=${e.id}${version ? `&version=${version}` : ''}` }, '▶ 試玩此敵人')),
    e.description ? h('div', { class: 'stack', style: { gap: '6px' } },
      h('div', { class: 'row center', style: { gap: '8px' } }, tagBadges(e.tags),
        e.school > 0 ? h('span', { class: 'muted small' }, `流派 ${e.school}:${(archive.analysis?.schools || []).find((x) => x.id === e.school)?.name || ''}`) : ''),
      h('p', { class: 'elite-desc' }, e.description)) : '',
    h('div', { class: 'cols-3' },
      h('div', {}, h('h3', { style: { marginTop: 0 } }, '配點'), allocBars(e.allocation, cfg.rules.total_points, 'var(--enemy)', e.stats),
        h('p', { class: 'muted small' }, statsLine(e.stats))),
      h('div', {}, h('h3', { style: { marginTop: 0 } }, '行為描述子(平均)'),
        h('table', {}, h('tbody', {}, Object.entries(e.all_descriptors).map(([k, v]) => h('tr', {},
          h('td', {}, descLabel(k), selected.has(k) ? h('span', { class: 'muted small' }, ' · archive 維度') : ''),
          h('td', { class: 'num' }, k.endsWith('_ratio') ? pct(v, 1) : num(v, 2)))),
          h('tr', {}, h('td', {}, '戰績(勝/平/敗)'), h('td', { class: 'num' }, `${e.wins} / ${e.draws} / ${e.losses}`)),
          h('tr', {}, h('td', {}, 'fitness'), h('td', { class: 'num' }, fixed(e.fitness, 4)))))),
      h('div', {}, h('h3', { style: { marginTop: 0 } }, '對各 bot 勝率與重播'),
        h('table', {}, h('tbody', {}, e.per_bot.map((pb, b) => h('tr', {},
          h('td', {}, archive.bots[b]?.name || pb.bot),
          h('td', { class: 'num' }, pct(pb.win_rate)),
          h('td', {}, h('select', { style: { width: '74px', padding: '2px 4px' }, onchange: (ev) => { matchSel[b] = +ev.target.value; } },
            Array.from({ length: cfg.matches }, (_, m) => h('option', { value: m }, `第 ${m + 1} 場`)))),
          h('td', {}, h('button', { class: 'small', onclick: () => replay(run, archive, e, b, matchSel[b]) }, '重播')))))),
        h('p', { class: 'muted small' }, '重播使用評估時相同的種子,與演化中的戰鬥完全一致。'))),
    h('div', {},
      h('h3', { style: { marginTop: 0 } }, '行為模式', h('span', { class: 'muted small' }, `(由上到下,第一條成立且可執行的規則被採用;觸發次數為全部 ${e.games} 場評估的總和)`)),
      behaviorTable(e.behavior, e.rule_fires),
      e.dead_rules.length ? h('p', { class: 'muted small' }, `死規則 ${e.dead_rules.length} 條:在評估中從未觸發,通常是條件永遠不成立,或被前面的規則完全遮蔽。`) : ''));
}

async function replay(run, archive, e, b, m) {
  const cfg = archive.config;
  const bot = archive.bots[b];
  const res = await guard(() => api('POST', '/api/battles', {
    enemy: { allocation: e.allocation, behavior: e.behavior },
    player: bot,
    seed: archive.match_seeds[b][m],
    rules: cfg.rules,
    source: 'replay',
    title: `${run.name} · Elite #${e.id} vs ${bot.name} 第 ${m + 1} 場`,
    meta: { run: run.id, elite: e.id, bot: bot.id || bot.name, match: m },
  }));
  location.hash = `#/replay/${res.id}`;
}

