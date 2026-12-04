// 敵人行為模式編輯器(規則書 v0.2 §3):最多 6 條 (條件變數, 比較方向, 門檻, 動作),
// 由上到下第一條成立且可執行的規則被採用;都不成立則「靠近並攻擊」。驗證由 C++ 核心負責。
import { h, add, clear, api, GENE_VAR_LABELS, GENE_ACTION_LABELS } from './util.js';

export function behaviorEditor(behavior, info, onChange = () => {}) {
  const gene = info.gene;
  const box = h('div', { class: 'stack', style: { gap: '6px' } });
  const status = h('div', { class: 'small' });
  let timer = null;

  const changed = () => {
    onChange(behavior);
    clearTimeout(timer);
    timer = setTimeout(async () => {
      try {
        const res = await api('POST', '/api/behavior/validate', { behavior });
        clear(status).append(res.ok ? h('span', { class: 'muted' }, '✓ 行為模式合法') : h('span', { style: { color: 'var(--critical)' } }, `✕ ${res.error}`));
      } catch (e) { clear(status).append(h('span', { style: { color: 'var(--critical)' } }, e.message)); }
    }, 250);
  };

  function render() {
    clear(box);
    const rules = behavior.rules;
    rules.forEach((g, i) => {
      add(box, h('div', { class: 'gene-row' },
        h('span', { class: 'muted small num' }, `${i + 1}.`),
        h('select', { title: '條件變數', onchange: (e) => { g.var = e.target.value; changed(); } },
          gene.variables.map((v) => h('option', { value: v.name, title: v.description, selected: v.name === g.var }, GENE_VAR_LABELS[v.name] || v.name))),
        h('select', { title: '比較方向', onchange: (e) => { g.greater = e.target.value === '>'; changed(); } },
          h('option', { value: '>', selected: g.greater }, '>'), h('option', { value: '<', selected: !g.greater }, '<')),
        h('input', { type: 'number', min: 0, max: 1, step: 0.05, value: g.thr, title: '門檻(0~1)', oninput: (e) => { g.thr = Number(e.target.value); changed(); } }),
        h('span', { class: 'small' }, '→'),
        h('select', { title: '動作', onchange: (e) => { g.do = e.target.value; changed(); } },
          gene.actions.map((a) => h('option', { value: a.name, selected: a.name === g.do }, GENE_ACTION_LABELS[a.name] || a.name))),
        h('button', { class: 'icon-btn', disabled: i === 0, title: '上移', onclick: () => { [rules[i - 1], rules[i]] = [rules[i], rules[i - 1]]; render(); changed(); } }, '↑'),
        h('button', { class: 'icon-btn', disabled: i === rules.length - 1, title: '下移', onclick: () => { [rules[i + 1], rules[i]] = [rules[i], rules[i + 1]]; render(); changed(); } }, '↓'),
        h('button', { class: 'icon-btn danger', title: '刪除', onclick: () => { rules.splice(i, 1); render(); changed(); } }, '✕')));
    });
    add(box,
      h('div', { class: 'muted small' }, `${rules.length ? '否則' : '一律'}:靠近並攻擊(預設動作)`),
      h('div', { class: 'row center' },
        h('button', { class: 'small', disabled: rules.length >= gene.max_rules, onclick: () => { rules.push({ var: 'my_hp_pct', greater: false, thr: 0.3, do: 'retreat' }); render(); changed(); } },
          `＋ 規則(上限 ${gene.max_rules})`),
        status));
  }
  render();
  changed();
  return box;
}
