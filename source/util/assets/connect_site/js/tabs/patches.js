// Game Patches: ApexHEN's XML patch manager — patch files per game, enable switches, launch plan preview and apply status.
// Route: #/patches[/<title_id>]
import { h, icon, clear, row, switchEl, setSwitch, skeletonRows, errorState, empty } from '../ui/dom.js';
import { t } from '../i18n.js';
import { get, post, upload, enc } from '../api.js';
import { go } from '../router.js';
import { toast, toastErr } from '../ui/toast.js';
import { withApproval } from '../ui/approve.js';
import { pageHead, sectionLabel } from '../ui/kit.js';

const DIR = '/data/apex/patches';
const hex = (n) => '0x' + Math.max(0, Math.trunc(Number(n) || 0)).toString(16).toUpperCase().padStart(8, '0');
const firstTid = (e) => (e.title_ids && e.title_ids[0]) || '';

let root, input, state = null, status = null, plans = new Map(), timer = 0, shown = false, seq = 0;
const busy = new Set();
let open = '';

function head() {
  const reload = h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('patches.reload'), title: t('patches.reload'), onclick: () => load(false) }, icon('refresh'));
  const add = h('button', { class: 'btn primary', type: 'button', onclick: () => input && input.click() }, icon('upload'), t('patches.upload'));
  return pageHead({ title: t('tab.patches'), sub: t('patches.sub'), acts: h('span', { class: 'chips' }, reload, add) });
}

async function load(quiet) {
  const my = ++seq;
  if (!quiet) clear(root, head(), skeletonRows(5));
  try {
    const all = await get('/apex/patches');
    const ids = [...new Set((all.patches || []).flatMap((p) => (p.title_ids && p.title_ids.length ? p.title_ids : [firstTid(p)])).filter(Boolean))];
    const views = await Promise.all(ids.map((id) => get('/apex/patches/game/' + enc(id)).catch(() => ({ title_id: id, installed_version: '', patches: [] }))));
    if (my !== seq) return;
    state = { files: all.files || 0, issues: all.issues || [], games: views.filter((v) => v.patches && v.patches.length) };
    render();
  } catch (e) {
    if (my === seq) clear(root, head(), errorState(e, () => load(false)));
  }
}

async function loadStatus() {
  try {
    status = await get('/apex/patches/status');
    if (shown && root && root.classList.contains('on')) paintStatus();
  } catch { /* the API can restart with the util process; the next tick retries */ }
}

function paintStatus() {
  const slot = root && root.querySelector('#pt-status');
  if (!slot) return;
  clear(slot, statusBlock());
}

function statusBlock() {
  const s = status;
  const out = [sectionLabel(t('patches.status.title'))];
  const list = h('div', { class: 'list' });
  if (!s) { list.append(skeletonRows(1, false)); out.push(list); return out; }
  if (!s.running) {
    list.append(row({ ic: 'info', t: t('patches.status.off') }));
  } else {
    list.append(row({ ic: 'activity', t: t('patches.status.stage'), s: [s.stage || 'idle', s.message].filter(Boolean).join(' · ') }));
    if (s.has_session) {
      list.append(row({ ic: 'play', t: t('patches.status.game'), s: [s.title_id, s.app_ver, s.pid ? 'pid ' + s.pid : ''].filter(Boolean).join(' · ') }));
    } else {
      list.append(row({ ic: 'clock', t: t('patches.status.idle'), s: t('patches.status.waiting') }));
    }
    for (const r of s.results || []) {
      list.append(row({ ic: r.status === 'applied' ? 'check' : 'alert', t: t('patches.line') + ' ' + ((Number(r.line) || 0) + 1) + ' · ' + r.kind, s: r.status + ' · ' + hex(r.site) }));
    }
    if ((s.failed || []).length) list.append(row({ ic: 'alert', t: t('patches.status.failed'), s: s.failed.join(', ') }));
  }
  out.push(list);
  return out;
}

function gameBlock(g) {
  const sec = h('div', { class: 'pt-game' });
  const planBtn = h('button', { class: 'btn outline', type: 'button', onclick: () => togglePlan(g.id) }, icon('list'), t('patches.game.plan'));
  const resetBtn = h('button', { class: 'btn outline', type: 'button', onclick: () => resetGame(g.id) }, icon('xcircle'), t('patches.game.reset'));
  sec.append(h('div', { class: 'pt-head' }, h('div', { class: 'tx' },
    h('p', { class: 'hdr', text: (g.patches[0].title || g.id) + ' · ' + g.id + (g.installed_version ? ' · ' + g.installed_version : '') }),
    h('p', { class: 'muted', style: { fontSize: '.8125rem' }, text: t('patches.game.count', { n: g.patches.length }) })),
    h('span', { class: 'chips' }, planBtn, resetBtn)));

  const list = h('div', { class: 'list' });
  for (const p of g.patches) {
    const sw = switchEl(!!p.enabled, (on, b) => toggle(p, on, b), p.name);
    if (busy.has(p.key) || !p.valid) sw.disabled = true;
    const bits = [p.author ? t('patches.by', { name: p.author }) : '', t('patches.lines', { n: p.lines }), p.compat && p.compat !== 'compatible' ? t('patches.compat.' + p.compat) : ''].filter(Boolean).join(' · ');
    const d = p.valid ? (p.note || '') : (p.problem || t('patches.invalid'));
    list.append(row({ ic: p.valid ? 'check' : 'alert', t: p.name, s: bits, d: d || null, end: sw }));
  }
  sec.append(list);

  const plan = plans.get(g.id);
  if (plan) {
    const box = h('div', { class: 'pt-plan' });
    if (plan.error) box.append(h('p', { class: 'muted', text: plan.error }));
    else {
      box.append(h('p', { class: 'muted', text: plan.ops.length ? t('patches.plan.ops', { n: plan.ops.length }) : t('patches.plan.none') }));
      for (const op of plan.ops) {
        box.append(h('p', { class: 'mono', style: { fontSize: '.8125rem' }, text: t('patches.line') + ' ' + (op.line + 1) + ' · ' + op.kind + ' · ' + hex(op.address) + ' · ' + (op.bytes || op.pattern.join(' ')) }));
      }
      for (const it of plan.issues || []) box.append(h('p', { class: 'e', text: t('patches.line') + ' ' + (it.line + 1) + ': ' + it.message }));
    }
    sec.append(box);
  }
  return sec;
}

function render() {
  const kids = [head(), h('div', { id: 'pt-status' }, statusBlock())];
  if (!state) { clear(root, ...kids); return; }
  if (state.issues.length) {
    const list = h('div', { class: 'list' });
    for (const it of state.issues) list.append(row({ ic: 'alert', t: it.source, s: it.message }));
    kids.push(sectionLabel(t('patches.issues')), list);
  }
  if (!state.games.length) {
    kids.push(empty('wrench', t('patches.empty'), t('patches.empty.text')));
  } else {
    kids.push(sectionLabel(t('patches.games')));
    for (const g of state.games) kids.push(gameBlock(g));
  }
  clear(root, ...kids);
}

async function toggle(p, on, sw) {
  if (busy.has(p.key)) return;
  busy.add(p.key);
  setSwitch(sw, on);
  sw.disabled = true;
  try {
    await withApproval(() => post('/apex/patches/' + enc(p.key), { enabled: !!on }), t('patches.reason'));
    toast(t(on ? 'patches.enabled' : 'patches.disabled', { name: p.name }), 'ok');
    plans.clear();
  } catch (e) { setSwitch(sw, !on); toastErr(e); }
  busy.delete(p.key);
  await load(true);
}

async function resetGame(tid) {
  try {
    const d = await withApproval(() => post('/apex/patches/reset/' + enc(tid), {}), t('patches.reason'));
    toast(t('patches.reset_done', { n: d.disabled || 0 }), 'ok');
    plans.clear();
    await load(true);
  } catch (e) { toastErr(e); }
}

async function togglePlan(tid) {
  if (plans.has(tid)) { plans.delete(tid); render(); return; }
  try {
    const p = await get('/apex/patches/game/' + enc(tid) + '/plan');
    plans.set(tid, p);
  } catch (e) { plans.set(tid, { error: e.message }); }
  render();
}

async function sendFiles(fileList) {
  const files = [...fileList].filter((f) => f && f.name);
  for (const f of files) {
    try {
      await withApproval(() => upload('/files/upload?dir=' + enc(DIR) + '&name=' + enc(f.name) + '&on_conflict=rename', f, null, () => {}), t('patches.upload.reason'));
      toast(t('patches.uploaded', { name: f.name }), 'ok');
    } catch (e) { toastErr(e); }
  }
  await load(true);
}

export default {
  id: 'patches', icon: 'wrench',
  mount(el) {
    root = el;
    if (input) input.remove();
    input = h('input', { type: 'file', accept: '.xml,text/xml,application/xml', multiple: true, hidden: true, onchange: () => { const fs = input.files; input.value = ''; sendFiles(fs); } });
    document.body.append(input);
    clearInterval(timer);
    timer = setInterval(() => {
      if (shown && root.classList.contains('on') && document.visibilityState === 'visible') loadStatus();
    }, 2500);
  },
  route(rest) {
    shown = true;
    open = rest[0] || '';
    load(false);
    loadStatus();
  },
  leave() { shown = false; },
};
