// The screen's dashboard (dash.conf, docs/wiki/Dashboard.md) edited as Home Assistant's dashboards are: its pages (the
// tabs swiped across on the Echo Show) and on each page a card of switches or tiles, a camera or a music player.
// GET /api/dash reads the file, POST /api/dash (web.c) checks it, keeps the old one as dash.conf.bak and writes it whole;
// the screen reads it again at once, on the page it was showing.  Every Echo Show has its own; "Copy to" sends this one
// to another (signed there as everything else, the other Echo letting this browser in as on the Compare page).
//
// The lines this page has no fields for (ha, skin, storm, saver, names, pages, start before the first page; word lines
// in a page) are kept as they were.  "Edit as text" shows the whole file.
//
// The entity fields offer what the file already names, and every entity of Home Assistant when the page is opened from
// Home Assistant's Echos panel (rinnegan_panel.js posts them: { type: 'hassmic-entities', entities: [[id, name], ...] }).

let dsh = null;             // { saved (the text the Echo has), head, views, sel, mode ('form' | 'text'), text, busy, err }
let dashBox = null;
const dashEnts = new Map();  // entity id -> name, for the pickers
const DASH_MAX_VIEWS = 12, DASH_MAX_ITEMS = 24;
const DASH_TYPES = [['controls', 'Switches'], ['tiles', 'Tiles'], ['camera', 'Camera'], ['media', 'Music player']];
const DASH_ITEM_KINDS = [['', 'Tile'], ['gauge', 'Gauge'], ['thermostat', 'Thermostat']];

window.addEventListener('message', (e) => {
  const m = e.data;
  if (!m || m.type !== 'hassmic-entities' || !Array.isArray(m.entities)) return;
  for (const x of m.entities) if (Array.isArray(x) && typeof x[0] === 'string') dashEnts.set(x[0], String(x[1] || ''));
  dashPickers();
});

// ---------------------------------------------------------------- the file

const dashClean = (s) => String(s == null ? '' : s).replace(/[\t\r\n]+/g, ' ').trim();

function dashParse(text) {
  const head = [], views = [];
  let v = null;
  for (const line of text.split(/\r?\n/)) {
    const f = line.split('\t');
    if (f[0] === 'view') {
      v = { path: f[1] || '', title: f[2] || '', icon: f[3] || '', type: 'tiles', cardTitle: '', opts: {}, items: [], entity: '', links: [], extra: [] };
      views.push(v);
      continue;
    }
    if (!v) { head.push(line); continue; }
    if (f[0] === 'card') {
      v.type = f[1] === 'controls' ? 'controls' : 'tiles'; v.cardTitle = f[2] || '';
      for (const x of f.slice(3)) { const k = x.indexOf('='); if (k > 0) v.opts[x.slice(0, k)] = x.slice(k + 1); }
    } else if (f[0] === 'item') {
      const it = { label: f[1] || '', entity: f[2] || '', prec: '', opts: {} };
      f.slice(3).forEach((x, i) => { const k = x.indexOf('='); if (k > 0) it.opts[x.slice(0, k)] = x.slice(k + 1); else if (i === 0 && x !== '') it.prec = x; });
      v.items.push(it);
    } else if (f[0] === 'camera') { v.type = 'camera'; v.entity = f[1] || ''; }
    else if (f[0] === 'media') { v.type = 'media'; v.entity = f[1] || ''; }
    else if (f[0] === 'link') v.links.push({ label: f[1] || '', icon: f[2] || '', url: f[3] || '' });
    else if (line.trim() !== '') v.extra.push(line);
  }
  while (head.length && head[head.length - 1].trim() === '') head.pop();
  return { head, views };
}

function dashText(m) {
  const out = [...m.head];
  for (const v of m.views) {
    out.push(['view', dashClean(v.path), dashClean(v.title), dashClean(v.icon)].join('\t'));
    if (v.type === 'camera') out.push(`camera\t${dashClean(v.entity)}`);
    else if (v.type === 'media') {
      out.push(`media\t${dashClean(v.entity)}`);
      for (const l of v.links) if (dashClean(l.url)) out.push(['link', dashClean(l.label), dashClean(l.icon), dashClean(l.url)].join('\t'));
    } else {
      const opts = Object.entries(v.opts).filter(([, x]) => dashClean(x) !== '').map(([k, x]) => `${k}=${dashClean(x)}`);
      out.push(['card', v.type, dashClean(v.cardTitle), ...opts].join('\t'));
      for (const it of v.items) {
        if (!dashClean(it.entity)) continue;
        const o = Object.entries(it.opts).filter(([, x]) => dashClean(x) !== '').map(([k, x]) => `${k}=${dashClean(x)}`);
        out.push(['item', dashClean(it.label), dashClean(it.entity), dashClean(it.prec), ...o].join('\t'));
      }
    }
    out.push(...v.extra);
  }
  return out.join('\n') + '\n';
}

const dashNow = () => dsh.mode === 'text' ? dsh.text : dashText(dsh);
const dashDirty = () => dsh && dashNow() !== dsh.saved;

function dashSlug(title, skip) {
  const base = dashClean(title).toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-+|-+$/g, '').slice(0, 20) || 'page';
  let p = base, k = 2;
  while (dsh.views.some((v) => v !== skip && v.path === p)) p = `${base.slice(0, 17)}-${k++}`;
  return p;
}

function dashLoadText(text) {
  const m = dashParse(text);
  Object.assign(dsh, { head: m.head, views: m.views });
  dsh.sel = Math.min(dsh.sel || 0, Math.max(0, m.views.length - 1));
  for (const v of m.views) { for (const it of v.items) if (it.entity && !dashEnts.has(it.entity)) dashEnts.set(it.entity, ''); if (v.entity && !dashEnts.has(v.entity)) dashEnts.set(v.entity, ''); }
}

async function dashRead() {
  dsh.busy = 'Reading…'; renderDash();
  try {
    const text = (await echo.call('GET', '/api/dash')).text();
    dsh.saved = text; dsh.err = null; dsh.mode = 'form';
    dashLoadText(text);
  } catch (e) { dsh.err = errText(e); }
  dsh.busy = null; renderDash();
}

async function dashSave() {
  const text = dashNow();
  if (dsh.mode === 'text') dashLoadText(text);
  dsh.busy = 'Saving…'; renderDash();
  try {
    await echo.call('POST', '/api/dash', text);
    dsh.saved = text; dsh.err = null;
    toast('Saved: the screen shows it now');
  } catch (e) { dsh.err = errText(e); }
  dsh.busy = null; renderDash();
}

// the other Echo Shows this browser is in on (the Echos page finds them)
const dashShows = () => [...others.values()].filter((d) => d.echo && d.logged && d.state && d.state.screen);

async function dashCopy(d) {
  const name = helloLabel(d.state.device || d.echo.hello, d.echo.hello.node);
  const go = await ask({ title: `Copy to ${name}?`, ok: 'Copy', danger: true,
    body: [`${name}'s dashboard is replaced by this one, as it is here now${dashDirty() ? ' (with the changes not saved here yet)' : ''}. Its old one is kept on it as dash.conf.bak.`] });
  if (!go) return;
  dsh.busy = `Copying to ${name}…`; renderDash();
  try { await d.echo.call('POST', '/api/dash', dashNow()); toast(`${name}: copied, its screen shows it now`); }
  catch (e) { toast(`${name}: ${e.message === 'not found' ? 'its hassmic has no dashboard editor yet: update it first' : errText(e)}`); }
  dsh.busy = null; renderDash();
}

// ---------------------------------------------------------------- the page

function buildDash(el) {
  dashBox = h('div', { class: 'dash-ed' });
  el.append(dashBox);
  if (!dsh) { dsh = { saved: '', head: [], views: [], sel: 0, mode: 'form', text: '', busy: null, err: null }; dashRead(); }
  else renderDash();
}

function dashPickers() {
  const dl = $('dash-ents');
  if (!dl) return;
  dl.replaceChildren(...[...dashEnts].sort(([a], [b]) => a.localeCompare(b)).map(([id, name]) => h('option', { value: id }, name || null)));
}

function dashField(label, input, help) {
  return h('label', { class: 'dash-f' }, h('span', { class: 'dash-l' }, label), input, help ? h('span', { class: 'help' }, help) : null);
}

function dashInput(value, onset, props = {}) {
  return h('input', { type: 'text', value: value || '', autocomplete: 'off', spellcheck: 'false', ...props,
    oninput: (e) => { onset(e.target.value); dashFoot(); } });
}

const dashEntity = (value, onset) => dashInput(value, onset, { list: 'dash-ents', placeholder: 'domain.entity_id', class: 'dash-ent' });

function dashButton(label, title, onclick, props = {}) {
  return h('button', { type: 'button', class: 'small', title, 'aria-label': title, onclick, ...props }, label);
}

function renderDash() {
  if (!dashBox) return;
  if (!dsh.views && !dsh.saved) return;
  const parts = [h('datalist', { id: 'dash-ents' })];
  if (dsh.err) parts.push(h('div', { class: 'card dash-err' }, h('div', { class: 'sub-head' }, 'Not saved'), h('p', { class: 'help dash-pad' }, dsh.err)));
  if (dsh.mode === 'text') parts.push(dashTextCard());
  else {
    parts.push(dashTabsCard());
    const v = dsh.views[dsh.sel];
    if (v) parts.push(dashPageCard(v));
  }
  parts.push(h('div', { class: 'card' }, h('div', { class: 'card-foot', id: 'dash-foot' })));
  dashBox.replaceChildren(...parts);
  dashPickers(); dashFoot();
}

function dashTabsCard() {
  const vs = dsh.views;
  const move = (i, d) => { const j = i + d; if (j < 0 || j >= vs.length) return; [vs[i], vs[j]] = [vs[j], vs[i]]; dsh.sel = j; renderDash(); };
  const add = () => {
    if (vs.length >= DASH_MAX_VIEWS) return;
    const v = { path: '', title: 'New page', icon: 'view-dashboard', type: 'tiles', cardTitle: '', opts: {}, items: [], entity: '', links: [], extra: [], fresh: true };   // fresh: its path follows its title (a page that was there keeps its own: start names it)
    v.path = dashSlug(v.title, v); vs.push(v); dsh.sel = vs.length - 1; renderDash();
  };
  return h('div', { class: 'card' },
    h('div', { class: 'sub-head' }, 'Pages'),
    h('p', { class: 'help dash-pad' }, 'The pages swiped across on the screen, in this order. Pick one to change it.'),
    h('div', { class: 'chips dash-pad dash-tabs' },
      vs.map((v, i) => h('button', { type: 'button', class: 'chip' + (i === dsh.sel ? ' on' : ''), onclick: () => { dsh.sel = i; renderDash(); } },
        h('span', { class: 'tick' }, icon('check')), v.title || v.path || '(no title)')),
      h('button', { type: 'button', class: 'chip', disabled: vs.length >= DASH_MAX_VIEWS, onclick: add, title: vs.length >= DASH_MAX_VIEWS ? 'The screen takes 12 pages' : 'Add a page' }, h('span', { class: 'tick' }, icon('plus')), 'Add page')),
    vs.length ? h('div', { class: 'card-foot' },
      h('span', { class: 'help grow' }, `Page ${dsh.sel + 1} of ${vs.length}`),
      dashButton('Move left', 'Move this page left', () => move(dsh.sel, -1), { disabled: dsh.sel === 0 }),
      dashButton('Move right', 'Move this page right', () => move(dsh.sel, 1), { disabled: dsh.sel === vs.length - 1 }),
      h('button', { type: 'button', class: 'small danger', onclick: async () => {
        const v = vs[dsh.sel];
        if (!await ask({ title: `Remove "${v.title || v.path}"?`, ok: 'Remove', danger: true, body: ['The page goes when you press Save; until then, Discard changes brings it back.'] })) return;
        vs.splice(dsh.sel, 1); dsh.sel = Math.max(0, dsh.sel - 1); renderDash();
      } }, 'Remove page')) : null);
}

function dashPageCard(v) {
  const setType = (t) => { v.type = t; if ((t === 'camera' || t === 'media') && !v.entity) v.entity = ''; renderDash(); };
  const type = h('select', { onchange: (e) => setType(e.target.value) }, DASH_TYPES.map(([k, t]) => h('option', { value: k, selected: v.type === k }, t)));
  const head = h('div', { class: 'dash-grid dash-pad' },
    dashField('Title', dashInput(v.title, (x) => { v.title = x; if (v.fresh) v.path = dashSlug(x, v); dashTabTitle(); }), 'On the screen above the page'),
    dashField('Icon', dashInput(v.icon, (x) => { v.icon = x; }, { placeholder: 'lightbulb-group' }), h('span', {}, 'A ', h('a', { href: 'https://pictogrammers.com/library/mdi/', target: '_blank', rel: 'noopener' }, 'Material Design icon'), ' name, without mdi:')),
    dashField('Shows', type));
  const body = [head];
  if (v.type === 'camera' || v.type === 'media') {
    body.push(h('div', { class: 'dash-grid dash-pad' }, dashField(v.type === 'camera' ? 'Camera' : 'Player', dashEntity(v.entity, (x) => { v.entity = x; }),
      v.type === 'camera' ? 'camera.… : the whole page is its picture' : 'media_player.… : its title, cover, controls and volume')));
    if (v.type === 'media') {
      if (!v.links.length) v.links.push({ label: '', icon: '', url: '' });
      const l = v.links[0];
      body.push(h('div', { class: 'sub-head' }, 'Button'),
        h('div', { class: 'dash-grid dash-pad' },
          dashField('Label', dashInput(l.label, (x) => { l.label = x; }, { placeholder: 'Open Otogakure' })),
          dashField('Icon', dashInput(l.icon, (x) => { l.icon = x; }, { placeholder: 'music-box-multiple' })),
          dashField('Address', dashInput(l.url, (x) => { l.url = x; }, { placeholder: 'https://…' }), 'Opens full screen on the Echo. Leave it empty for no button.')));
    }
  } else body.push(dashGridCard(v));
  if (v.extra.length) body.push(h('p', { class: 'help dash-pad' }, `${v.extra.length} more line${v.extra.length === 1 ? '' : 's'} on this page (state words) are kept as they are: Edit as text shows them.`));
  return h('div', { class: 'card' }, h('div', { class: 'sub-head' }, v.title || 'Page'), ...body);
}

// the page's title as it is typed: on its chip too, without drawing the page again (the field keeps its focus)
function dashTabTitle() {
  const chip = dashBox && dashBox.querySelectorAll('.dash-tabs .chip')[dsh.sel];
  const v = dsh.views[dsh.sel];
  if (chip && v) chip.lastChild.textContent = v.title || v.path || '(no title)';
}

function dashGridCard(v) {
  const cols = h('select', { onchange: (e) => { v.opts.cols = e.target.value; dashFoot(); } },
    h('option', { value: '', selected: !v.opts.cols }, 'Default (4)'), [1, 2, 3, 4].map((n) => h('option', { value: String(n), selected: v.opts.cols === String(n) }, String(n))));
  const sizeOut = h('span', { class: 'dash-num' }, v.opts.size || '1');
  const size = h('input', { type: 'range', min: '0.75', max: '1.6', step: '0.05', value: v.opts.size || '1',
    oninput: (e) => { v.opts.size = e.target.value === '1' ? '' : e.target.value; sizeOut.textContent = e.target.value; dashFoot(); } });
  const items = v.items;
  const move = (i, d) => { const j = i + d; if (j < 0 || j >= items.length) return; [items[i], items[j]] = [items[j], items[i]]; renderDash(); };
  const rows = items.map((it, i) => dashItemRow(v, it, i, move));
  return h('div', {},
    h('div', { class: 'dash-grid dash-pad' },
      dashField('Card title', dashInput(v.cardTitle, (x) => { v.cardTitle = x; })),
      dashField('Columns', cols),
      dashField('Size', h('span', { class: 'dash-size' }, size, sizeOut), 'How big the tiles are: 0.75 to 1.6')),
    h('div', { class: 'sub-head' }, v.type === 'controls' ? 'Switches' : 'Tiles'),
    h('div', { class: 'dash-items' }, rows.length ? rows : h('p', { class: 'help dash-pad' }, 'Nothing on this page yet.')),
    h('div', { class: 'card-foot' },
      h('span', { class: 'help grow' }, `${items.length} of ${DASH_MAX_ITEMS}`),
      h('button', { type: 'button', class: 'small', disabled: items.length >= DASH_MAX_ITEMS,
        onclick: () => { items.push({ label: '', entity: '', prec: '', opts: {} }); renderDash(); } }, icon('plus'), 'Add')));
}

function dashItemRow(v, it, i, move) {
  const kind = h('select', { title: 'How it shows', onchange: (e) => { it.opts.card = e.target.value; if (e.target.value !== 'gauge') for (const k of ['min', 'max', 'green', 'yellow', 'red']) delete it.opts[k]; renderDash(); } },
    DASH_ITEM_KINDS.map(([k, t]) => h('option', { value: k, selected: (it.opts.card || '') === k }, t)));
  const gauge = it.opts.card === 'gauge';
  const num = (key, ph) => dashInput(it.opts[key], (x) => { it.opts[key] = x; }, { placeholder: ph, class: 'dash-small', inputmode: 'decimal' });
  return h('div', { class: 'dash-item' },
    h('div', { class: 'dash-item-main' },
      dashField('Name', dashInput(it.label, (x) => { it.label = x; }, { placeholder: 'As on the screen' })),
      dashField('Entity', dashEntity(it.entity, (x) => { it.entity = x; })),
      v.type === 'tiles' ? dashField('Shows as', kind) : null,
      v.type === 'controls' ? null : dashField('Decimals', dashInput(it.prec, (x) => { it.prec = x.replace(/[^0-9]/g, ''); }, { placeholder: 'auto', class: 'dash-small', inputmode: 'numeric' })),
      h('div', { class: 'dash-item-btns' },
        dashButton('↑', 'Move up', () => move(i, -1), { disabled: i === 0 }),
        dashButton('↓', 'Move down', () => move(i, 1), { disabled: i === v.items.length - 1 }),
        dashButton('✕', 'Remove', () => { v.items.splice(i, 1); renderDash(); }))),
    gauge ? h('div', { class: 'dash-item-gauge' },
      dashField('Min', num('min', '0')), dashField('Max', num('max', '100')),
      dashField('Green from', num('green', '')), dashField('Yellow from', num('yellow', '')), dashField('Red from', num('red', ''))) : null);
}

function dashTextCard() {
  const ta = h('textarea', { class: 'dash-text', rows: 24, spellcheck: 'false', value: dsh.text,
    oninput: (e) => { dsh.text = e.target.value; dashFoot(); } });
  return h('div', { class: 'card' }, h('div', { class: 'sub-head' }, 'dash.conf'),
    h('p', { class: 'help dash-pad' }, 'The whole file: one line each, fields separated by tabs (the Dashboard page of the wiki has every line). The Echo checks it when you save.'),
    h('div', { class: 'dash-pad' }, ta));
}

function dashFoot() {
  const f = $('dash-foot');
  if (!f || !dsh) return;
  const dirty = dashDirty(), busy = !!dsh.busy, shows = dashShows();
  const copy = shows.length ? h('select', { disabled: busy, title: 'Send this dashboard to another Echo Show',
    onchange: (e) => { const d = shows[+e.target.value]; e.target.value = ''; if (d) dashCopy(d); } },
    h('option', { value: '' }, 'Copy to…'), shows.map((d, i) => h('option', { value: String(i) }, helloLabel(d.state.device || d.echo.hello, d.echo.hello.node)))) : null;
  f.replaceChildren(...[
    h('span', { class: 'help grow' }, busy ? [h('span', { class: 'spin' }), dsh.busy] : dirty ? 'Changes not saved yet' : 'As on the screen'),
    h('button', { type: 'button', class: 'small', disabled: busy, onclick: () => {
      if (dsh.mode === 'text') { dashLoadText(dsh.text); dsh.mode = 'form'; } else { dsh.text = dashText(dsh); dsh.mode = 'text'; }
      renderDash();
    } }, dsh.mode === 'text' ? 'Back to the editor' : 'Edit as text'),
    copy,
    h('button', { type: 'button', class: 'small', disabled: busy || !dirty, onclick: () => { dashLoadText(dsh.saved); dsh.text = dsh.saved; dsh.err = null; renderDash(); } }, 'Discard changes'),
    h('button', { type: 'button', class: 'primary', disabled: busy || !dirty, onclick: dashSave }, 'Save')].filter(Boolean));
}
