// 路由:#/runs、#/runs/<id>、#/balance、#/battles、#/replay/<id>、#/bots[/<id>]、#/play[/<session>]
import { h, clear, api, parseHash, hideTip } from './util.js';
import { runsPage, runDetailPage } from './runs.js';
import { balancePage } from './balance.js';
import { battlesPage, replayPage } from './replay.js';
import { botsPage } from './bots.js';
import { playSetupPage, playSessionPage } from './play.js';

const root = document.getElementById('app');
let infoCache = null;
let leaveHooks = [];

const ctxBase = {
  info: async () => (infoCache ||= await api('GET', '/api/info')),
  // 套用新的換算後,預設設定(規則、bot 配點)要重新取得
  refreshInfo: () => { infoCache = null; },
};

async function route() {
  leaveHooks.forEach((fn) => fn());
  leaveHooks = [];
  hideTip();
  const { parts, params } = parseHash();
  const section = parts[0] || 'runs';
  document.querySelectorAll('#nav a').forEach((a) => a.classList.toggle('active',
    a.dataset.section === section || (section === 'replay' && a.dataset.section === 'battles')));
  const ctx = { ...ctxBase, params, onLeave: (fn) => leaveHooks.push(fn) };
  clear(root).append(h('div', { class: 'empty-state' }, '載入中…'));
  try {
    if (section === 'runs' && parts[1]) await runDetailPage(root, ctx, parts[1]);
    else if (section === 'runs') await runsPage(root, ctx);
    else if (section === 'balance') await balancePage(root, ctx);
    else if (section === 'battles') await battlesPage(root, ctx);
    else if (section === 'replay' && parts[1]) await replayPage(root, ctx, parts[1]);
    else if (section === 'bots') await botsPage(root, ctx, parts[1]);
    else if (section === 'play' && parts[1]) await playSessionPage(root, ctx, parts[1]);
    else if (section === 'play') await playSetupPage(root, ctx);
    else clear(root).append(h('div', { class: 'card empty-state' }, '找不到頁面'));
  } catch (e) {
    clear(root).append(h('div', { class: 'card empty-state' }, `載入失敗:${e.message}`));
    console.error(e);
  }
}

window.addEventListener('hashchange', route);
if (!location.hash) location.hash = '#/runs';
else route();
