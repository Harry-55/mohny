// 換算平衡:目前套用的每點換算、每點價值量測、自動平衡(equalize)與套用結果
import {
  h, add, clear, api, guard, toast, pct, num, when, STAT_LABELS, statKeys, previewStats, STATUS_NAMES,
  pointValueItems, pointValueVerdict, applyBalanceRules,
} from './util.js';
import { pointValueChart } from './charts.js';

export async function balancePage(root, ctx) {
  const [info, state, bots] = await Promise.all([ctx.info(), api('GET', '/api/rules'), api('GET', '/api/bots')]);
  // 編輯中的換算(未儲存前也可直接量測或拿去自動平衡)
  const rules = structuredClone(state.rules);
  const rulesCard = h('div', { class: 'card stack' });
  const valueCard = h('div', { class: 'card stack' });
  const autoCard = h('div', { class: 'card stack' });
  const runsCard = h('div', { class: 'card' });
  clear(root).append(
    h('div', { class: 'card' },
      h('h1', {}, '換算平衡'),
      h('p', { class: 'muted', style: { margin: 0 } },
        '「每點換算」決定 1 點配點換到多少數值(例如 1 點血量 = 5 HP)。這一頁用模擬量測每一點實際換到多少勝率,並可交給演算法自動調整,讓各項配點每點等值;結果套用後,演化實驗、Bot 設計、試玩都會改用新的換算。')),
    h('div', { class: 'cols-2', style: { gridTemplateColumns: 'minmax(360px, 460px) 1fr' } },
      h('div', { class: 'stack' }, rulesCard, autoCard),
      h('div', { class: 'stack' }, valueCard, runsCard)));

  // ---------------------------------------------------------------- 目前換算
  function renderRules() {
    const keys = statKeys(rules);
    const preview = previewStats(Object.fromEntries(keys.map((k) => [k, 10])), rules);
    const shown = { range: `${num(preview.range)} 格`, hp: `${num(preview.max_hp)} HP`, atk: num(preview.atk), agi: `${num(preview.agi)} 格`, def: num(preview.def) };
    const src = state.custom
      ? `目前套用:${state.source?.label || '自訂'}${state.updated_at ? `(${when(state.updated_at)})` : ''}`
      : '目前使用預設換算';
    const input = (obj, k, step) => h('input', { type: 'number', step, value: obj[k], style: { width: '90px' },
      oninput: (e) => { obj[k] = Number(e.target.value); renderPreview(); } });
    const previewBox = h('tbody');
    function renderPreview() {
      const p = previewStats(Object.fromEntries(keys.map((k) => [k, 10])), rules);
      const txt = { range: `${num(p.range)} 格`, hp: `${num(p.max_hp)} HP`, atk: num(p.atk), agi: `${num(p.agi)} 格`, def: num(p.def) };
      previewBox.querySelectorAll('[data-preview]').forEach((td) => { td.textContent = txt[td.dataset.preview]; });
    }
    add(previewBox, keys.map((k) => h('tr', {},
      h('td', {}, STAT_LABELS[k]),
      h('td', {}, input(rules.per_point, k, k === 'hp' ? 0.5 : 0.05)),
      h('td', {}, input(rules.base, k, 0.5)),
      h('td', { class: 'num muted', 'data-preview': k }, shown[k]))));
    clear(rulesCard).append(
      h('div', { class: 'row center' }, h('h2', { class: 'grow', style: { margin: 0 } }, '目前換算'),
        h('span', { class: `badge${state.custom ? ' done' : ''}` }, state.custom ? '已套用自訂' : '預設')),
      h('div', { class: 'muted small' }, src),
      h('table', {}, h('thead', {}, h('tr', {}, h('th', {}, '項目'), h('th', {}, '每點換算'), h('th', {}, '基礎值'), h('th', { class: 'num' }, '10 點時'))), previewBox),
      h('div', { class: 'fields', style: { gridTemplateColumns: '1fr 1fr' } },
        h('div', { class: 'field' }, h('label', {}, '傷害下限'), input(rules, 'min_damage', 0.5)),
        h('div', { class: 'field' }, h('label', {}, '防禦傷害倍率'), input(rules, 'defend_multiplier', 0.05))),
      h('p', { class: 'muted small', style: { margin: 0 } },
        '數值 = 基礎值 + 點數 × 每點換算。血量與攻擊力同時等比例放大時勝負不變(只有兩者的比例有意義),所以自動平衡預設固定攻擊力當單位,只調其他項目。'),
      h('div', { class: 'btns' },
        h('button', { class: 'primary', onclick: save }, '儲存為目前換算'),
        h('button', { onclick: () => measure() }, '量測每點價值'),
        state.custom ? h('button', { class: 'danger', onclick: reset }, '還原預設') : ''));
  }
  async function save() {
    const res = await guard(() => api('PUT', '/api/rules', { rules, source: { label: '手動設定' } }));
    Object.assign(state, res);
    ctx.refreshInfo();
    toast('已儲存;之後的演化、Bot 設計與試玩都會使用這組換算');
    renderRules();
  }
  async function reset() {
    if (!confirm('還原成預設換算?')) return;
    const res = await guard(() => api('DELETE', '/api/rules'));
    Object.assign(state, res);
    Object.assign(rules, structuredClone(res.rules));
    ctx.refreshInfo();
    toast('已還原預設換算');
    renderRules();
  }

  // ---------------------------------------------------------------- 每點價值
  const vs = { samples: 300, matches: 6, seed: 42, bots: Object.fromEntries(bots.map((b) => [b.id, b.builtin])) };
  const valueBox = h('div');
  const numIn = (k, step = 1) => h('input', { type: 'number', step, value: vs[k], oninput: (e) => { vs[k] = Number(e.target.value); } });
  add(valueCard,
    h('div', { class: 'row center' }, h('h2', { class: 'grow', style: { margin: 0 } }, '每點價值'),
      h('button', { class: 'primary', onclick: () => measure() }, '量測')),
    h('p', { class: 'muted small', style: { margin: 0 } },
      '在合法配點中均勻抽樣,讓行為固定為「靠近並攻擊」的敵人對 bot 群各打 M 場,再用線性迴歸估計「每多 1 點,勝率平均變化多少」。各項每點價值越接近,配點越沒有明顯的最佳解。使用左側編輯中的換算(不必先儲存)。'),
    h('div', { class: 'fields', style: { gridTemplateColumns: 'repeat(3, 1fr)' } },
      h('div', { class: 'field' }, h('label', { title: '抽樣的配點數;越多越準(300 個時每項標準誤約 ±0.15%)' }, '抽樣配點數'), numIn('samples', 50)),
      h('div', { class: 'field' }, h('label', {}, '每 bot 場數 M'), numIn('matches')),
      h('div', { class: 'field' }, h('label', {}, '亂數種子'), numIn('seed'))),
    h('div', { class: 'row', style: { gap: '4px 14px' } }, bots.map((b) => h('label', { class: 'check' },
      h('input', { type: 'checkbox', checked: vs.bots[b.id], onchange: (e) => { vs.bots[b.id] = e.target.checked; } }),
      b.name, b.builtin ? '' : h('span', { class: 'muted small' }, '(自訂)')))),
    valueBox);
  async function measure() {
    clear(valueBox).append(h('div', { class: 'muted' }, '模擬中…'));
    const sel = Object.entries(vs.bots).filter(([, v]) => v).map(([k]) => k);
    try {
      const pv = await api('POST', '/api/point-values', { rules, samples: vs.samples, matches: vs.matches, seed: vs.seed, bots: sel });
      const chart = h('div');
      clear(valueBox).append(chart, pointValueVerdict(pv, pv.rules, 0.003));
      pointValueChart(chart, { items: pointValueItems(pv, pv.rules), mean: pv.mean_value, tolerance: 0.003 });
    } catch (e) {
      clear(valueBox).append(h('div', { style: { color: 'var(--critical)' } }, e.message));
    }
  }

  // ---------------------------------------------------------------- 自動平衡
  const as = {
    outer_iterations: 20, init_size: 100, iterations: 900, matches: 6, seed: 42, value_samples: 300, value_tolerance: 0.003,
    tune: { range: [true, 0.25, 1.5], hp: [true, 1, 10], atk: [false, 0.25, 3], agi: [true, 0.25, 1.5], def: [true, 0.1, 2] },
  };
  function renderAuto() {
    const keys = statKeys(rules);
    const field = (label, k, step = 1, title = '') => h('div', { class: 'field' }, h('label', { title }, label),
      h('input', { type: 'number', step, value: as[k], oninput: (e) => { as[k] = Number(e.target.value); } }));
    add(clear(autoCard),
      h('h2', {}, '自動平衡'),
      h('p', { class: 'muted small', style: { margin: 0 } },
        '外層迴圈(規則書 §6 階段一):每次迭代量測每點價值,把偏強項目的換算調低、偏弱項目調高,再整套重跑 MAP-Elites 檢查覆蓋率、最高勝率與勝率變異數。換算已到範圍上下限仍拉不平的項目,會列為「需改規則」。'),
      h('label', {}, '調整項目與範圍(每點換算的下限 / 上限)'),
      keys.map((k) => h('div', { class: 'fields', style: { gridTemplateColumns: '110px 1fr 1fr' } },
        h('label', { class: 'check' }, h('input', { type: 'checkbox', checked: as.tune[k][0], onchange: (e) => { as.tune[k][0] = e.target.checked; } }), STAT_LABELS[k]),
        h('input', { type: 'number', step: 0.05, value: as.tune[k][1], oninput: (e) => { as.tune[k][1] = Number(e.target.value); } }),
        h('input', { type: 'number', step: 0.05, value: as.tune[k][2], oninput: (e) => { as.tune[k][2] = Number(e.target.value); } }))),
      h('div', { class: 'fields' },
        field('外層迭代數', 'outer_iterations'), field('抽樣配點數', 'value_samples', 50),
        field('落差容忍值', 'value_tolerance', 0.001, '每點價值最高與最低的差距(勝率)低於此值即停止'),
        field('N 初始數', 'init_size'), field('T 迭代', 'iterations'), field('M 場數', 'matches'), field('亂數種子', 'seed')),
      h('p', { class: 'muted small', style: { margin: 0 } }, '從左上方「目前換算」(含未儲存的修改)出發;bot 群使用右側「每點價值」勾選的 bot。'),
      h('div', { class: 'btns' }, h('button', { class: 'primary', onclick: startAuto }, '開始自動平衡')));
  }
  async function startAuto() {
    const tune = Object.fromEntries(statKeys(rules).filter((k) => as.tune[k][0]).map((k) => [k, [as.tune[k][1], as.tune[k][2]]]));
    if (!Object.keys(tune).length) { toast('至少要勾選一個調整項目', 'error'); return; }
    const d = info.default_evolve;
    const config = {
      evolve: {
        phase: 1, genes: ['allocation'],
        bots: Object.entries(vs.bots).filter(([, v]) => v).map(([k]) => k),
        init_size: as.init_size, iterations: as.iterations, matches: as.matches, mutation_k: 3, batch_size: 32, threads: 0, seed: as.seed,
        descriptors: { bins: d.descriptors.bins, names: [...d.descriptors.names], calibrate: false },
        rules: structuredClone(rules),
        history_every: Math.max(1, Math.round((as.init_size + as.iterations) / 60)),
      },
      outer_iterations: as.outer_iterations, method: 'equalize', step: 0.5,
      value_samples: as.value_samples, value_weight: 10, value_tolerance: as.value_tolerance, tune,
      win_rate_threshold: 0.8, penalty_weight: 1, coverage_weight: 0, save_ratio: 0.9, target_variance: 0, patience: 6,
    };
    const run = await guard(() => api('POST', '/api/runs', { kind: 'balance', name: '自動平衡', config }));
    toast('已加入佇列');
    location.hash = `#/runs/${run.id}`;
  }

  // ---------------------------------------------------------------- 平衡紀錄
  async function renderRuns() {
    const runs = (await api('GET', '/api/runs')).filter((r) => r.kind === 'balance');
    clear(runsCard).append(h('h2', {}, '平衡紀錄'));
    if (!runs.length) { runsCard.append(h('div', { class: 'empty-state' }, '尚無平衡執行。')); return false; }
    runsCard.append(h('table', {},
      h('thead', {}, h('tr', {}, h('th', {}, '名稱'), h('th', {}, '狀態'), h('th', { class: 'num' }, '最佳落差'), h('th', {}, '結果'), h('th', {}))),
      h('tbody', {}, runs.map((r) => {
        const b = r.balance || {};
        return h('tr', {},
          h('td', {}, h('a', { href: `#/runs/${r.id}` }, r.name), h('div', { class: 'muted small' }, when(r.created_at))),
          h('td', {}, h('span', { class: `badge ${r.status}` }, STATUS_NAMES[r.status] || r.status)),
          h('td', { class: 'num' }, b.best_gap !== undefined && b.best_gap !== null ? pct(b.best_gap, 2) : '—'),
          h('td', { class: 'small' }, b.stop_reason || '',
            (b.unfixable || []).some((u) => u.reason.includes('需改規則'))
              ? h('div', { class: 'muted' }, `換算到邊界仍不平衡(需改規則):${b.unfixable.filter((u) => u.reason.includes('需改規則')).map((u) => u.label).join('、')}`) : ''),
          h('td', {}, r.status === 'done' && b.best_rules
            ? h('button', { class: 'small', onclick: async () => {
              const res = await applyBalanceRules(r, b.best_rules, ctx);
              if (!res) return;
              Object.assign(state, res);
              Object.assign(rules, structuredClone(res.rules));
              renderRules();
            } }, '套用')
            : ''));
      }))));
    return runs.some((r) => r.status === 'running' || r.status === 'queued');
  }

  renderRules();
  renderAuto();
  let busy = await renderRuns();
  const timer = setInterval(async () => { if (busy) { try { busy = await renderRuns(); } catch { /* 略過 */ } } }, 2000);
  ctx.onLeave(() => clearInterval(timer));
}
