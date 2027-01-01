// SPDX-License-Identifier: GPL-3.0-only
// Télécommande pour téléphone : lit GET state chaque seconde et envoie POST cmd.

const $ = (i) => document.getElementById(i),
  createEl = (t, c, x) => {
    const e = document.createElement(t);
    if (c) e.className = c;
    if (x != null) e.textContent = x;
    return e;
  };
let seenMsg = null,
  msgAt = 0,
  S = null,
  art = '',
  fails = 0,
  sig = '',
  prs = '',
  srs = '',
  hold = 0;
const cards = new Map(),
  open = new Set();
const cmd = (d, v = 0, i = -1) =>
  fetch(`cmd?do=${d}&v=${Math.round(v)}&i=${i}`, { method: 'POST' })
    .then(() => setTimeout(poll, 130))
    .catch(() => {});
const mmss = (s) => Math.floor(s / 60) + ':' + String(Math.floor(s % 60)).padStart(2, '0');
// Curseur : envoie au plus 10 fois par seconde, et ignore les anciennes valeurs pendant le geste
function range(e, out, fmt, send) {
  let last = 0,
    t;
  e.until = 0;
  const lo = +e.min,
    hi = +e.max,
    at = (v) => `calc(15px + (100% - 30px)*${(v - lo) / (hi - lo)})`,
    z = lo < 0 ? 0 : lo;
  const paint = () => {
    const v = +e.value;
    e.style.setProperty('--a', lo < 0 ? at(Math.min(v, z)) : '0%');
    e.style.setProperty('--b', at(Math.max(v, z)));
    if (out) out.textContent = fmt(v);
  };
  const go = () => {
    last = Date.now();
    send(+e.value);
  };
  e.oninput = () => {
    e.until = Date.now() + 1200;
    paint();
    clearTimeout(t);
    Date.now() - last > 100 ? go() : (t = setTimeout(go, 100));
  };
  e.show = (v) => {
    if (Date.now() < e.until) return;
    e.value = v;
    paint();
  };
  return e;
}
function field(name, label, min, max, fmt, send) {
  const l = createEl('label', 'f', name),
    o = createEl('output'),
    r = createEl('input');
  r.type = 'range';
  r.min = min;
  r.max = max;
  r.setAttribute('aria-label', label);
  l.append(o, r);
  l.r = range(r, o, fmt, send);
  return l;
}
const pc = (v) => v + ' %',
  db = (v) => (v > 0 ? '+' : '') + String(v / 2).replace('.', ',') + ' dB',
  ms = (v) => v + ' ms';
document.querySelectorAll('[data-d]').forEach((b) => (b.onclick = () => cmd(b.dataset.d)));
range($('m'), $('mo'), pc, (v) => cmd('vol', v));
range(
  $('pos'),
  $('p0'),
  (v) => mmss((v / 1000) * (S?.dur || 0)),
  (v) => {
    clearTimeout(hold);
    hold = setTimeout(() => cmd('seek', (v / 1000) * S.dur), 200);
  },
);
$('mu').onclick = () => cmd('mute', S.mute ? 0 : 1);
$('un').onclick = () => cmd('undo');
$('re').onclick = () => cmd('redo');
$('act').onclick = () => cmd('act');
$('sy').onclick = () => cmd('sync');
$('src').onchange = (e) => cmd('src', e.target.selectedIndex);
const tabs = [...document.querySelectorAll('nav button')];
tabs.forEach(
  (b, i) =>
    (b.onclick = () => {
      tabs.forEach((x, j) => {
        x.setAttribute('aria-selected', i === j);
        $('v' + j).hidden = i !== j;
      });
      scrollTo(0, 0);
    }),
);
function card(x) {
  const el = createEl('div', 'card'),
    hd = createEl('div', 'hd'),
    n = createEl('b', 'cut', x.n),
    bat = createEl('span'),
    sw = createEl('button', 'sw'),
    body = createEl('div', 'body'),
    more = createEl('div', 'body'),
    id = x.i;
  let s = x;
  sw.append(createEl('i'));
  sw.setAttribute('role', 'switch');
  sw.setAttribute('aria-label', x.n);
  sw.onclick = () => cmd('on', s.on ? 0 : 1, id);
  hd.append(n, bat, sw);
  const vol = field('Volume', 'Volume de ' + x.n, 0, 100, pc, (v) => cmd('sp', v, id)),
    two = createEl('div', 'two'),
    mu = createEl('button', 'mute', 'Muet'),
    tg = createEl('button', '', 'Régler');
  two.append(mu, tg);
  mu.onclick = () => cmd('smute', s.m ? 0 : 1, id);
  tg.onclick = () => {
    open.has(id) ? open.delete(id) : open.add(id);
    c.show(s);
  };
  const eq = [
    ['high', 'Aigus'],
    ['mid', 'Médiums'],
    ['low', 'Graves'],
  ].map(([k, l]) => [k, field(l, l + ' de ' + x.n, -24, 24, db, (v) => cmd(k, v, id))]);
  const dl = field('Décalage', 'Décalage de ' + x.n, 0, 1000, ms, (v) => cmd('delay', v, id)),
    st = createEl('div', 'step'),
    dn = createEl('button', '', '−'),
    up = createEl('button', '', '+'),
    mid = createEl('p', '', 'Ajuster ms par ms');
  mid.style.textAlign = 'center';
  dn.setAttribute('aria-label', 'Un ms de moins');
  up.setAttribute('aria-label', 'Un ms de plus');
  const nudge = (k) => {
    const v = Math.max(0, Math.min(1000, +dl.r.value + k));
    dl.r.until = 0;
    dl.r.show(v);
    dl.r.until = Date.now() + 1200;
    cmd('delay', v, id);
  };
  dn.onclick = () => nudge(-1);
  up.onclick = () => nudge(1);
  st.append(dn, mid, up);
  const seg = createEl('div', 'seg'),
    ch = ['Stéréo', 'Gauche', 'Droite', 'Mono'].map((t, i) => {
      const b = createEl('button', '', t);
      b.onclick = () => cmd('ch', i, id);
      seg.append(b);
      return b;
    }),
    te = createEl('button', '', 'Faire sonner cette enceinte');
  te.onclick = () => cmd('beep', 0, id);
  more.append(...eq.map((e) => e[1]), dl, st, seg, te);
  body.append(vol, two);
  el.append(hd, body, more);
  const c = {
    el,
    show(v) {
      s = v;
      n.textContent = s.n;
      sw.setAttribute('aria-checked', s.on);
      bat.textContent = s.b == null ? '' : s.b + ' %';
      bat.className = s.b != null && s.b <= 20 ? 'low' : '';
      if (s.b != null) bat.title = 'Batterie';
      body.hidden = !s.on;
      more.hidden = !s.on || !open.has(id);
      tg.textContent = open.has(id) ? 'Fermer' : 'Régler';
      mu.setAttribute('aria-pressed', s.m);
      vol.r.show(s.v);
      eq.forEach(([k, f]) => f.r.show(s[k] * 2));
      dl.r.show(s.d);
      ch.forEach((b, i) => b.setAttribute('aria-pressed', i === s.ch));
    },
  };
  return c;
}
const okc = (c) => /^(#[0-9a-f]{3,8}|hsl\([\d.%\s]+\))$/i.test(c);
function clock() {
  if (!S?.dur) return;
  const p = Math.min(S.dur, S.pos + (S.playing ? Math.max(0, Math.min(20000, Date.now() - S.ts)) / 1000 : 0));
  $('pos').show((p / S.dur) * 1000);
  $('p1').textContent = mmss(S.dur);
}
// Le même texte sert pour un Mac et un PC
function nameComputer() {
  const walk = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  while (walk.nextNode())
    if (walk.currentNode.parentNode.tagName !== 'SCRIPT')
      walk.currentNode.data = walk.currentNode.data.replace(/\bMac\b/g, 'PC');
}
function show(s) {
  if (s.pc && !S) nameComputer();
  S = s;
  $('t').textContent = s.title || 'Aucune musique';
  $('a').textContent = [s.artist, s.album].filter(Boolean).join(' · ');
  $('tr').hidden = !s.ctl;
  $('nx').hidden = s.file;
  $('prog').hidden = !s.dur;
  $('pp')
    .querySelector('path')
    .setAttribute('d', s.playing ? 'M6.500 5h4v14h-4zM13.500 5h4v14h-4z' : 'M7 4.500v15l13-7.500z');
  $('pp').setAttribute('aria-label', s.playing ? 'Pause' : 'Lecture');
  if (okc(s.c1) && okc(s.c2)) {
    document.documentElement.style.setProperty('--c', s.c1);
    document.documentElement.style.setProperty('--c2', s.c2);
  }
  if (s.art !== art) {
    art = s.art;
    const u = art ? `url("art?${encodeURIComponent(art)}")` : '';
    $('cover').style.backgroundImage = u;
    $('bg').style.backgroundImage = u;
  }
  $('m').show(s.master);
  if (s.mute) $('mo').textContent = 'Muet';
  $('mu').setAttribute('aria-pressed', !!s.mute);
  const k = s.msg || {};
  const kk = k.b + '|' + k.s;
  if (kk !== seenMsg) {
    msgAt = seenMsg === null ? 0 : Date.now();
    seenMsg = kk;
  }
  $('msg').hidden = !k.b || !(k.bad || k.act || s.busy || Date.now() - msgAt < 6000);
  $('mb').textContent = k.b || '';
  $('ms').textContent = k.s || '';
  $('msg').className = k.bad ? 'bad' : '';
  $('act').hidden = !k.act;
  $('act').textContent = k.act || '';
  const g = JSON.stringify(s.sp.map((x) => [x.i, x.n]));
  if (g !== sig) {
    sig = g;
    const keep = new Set(s.sp.map((x) => x.i));
    for (const i of cards.keys()) if (!keep.has(i)) cards.delete(i);
    $('sp').replaceChildren(
      ...s.sp.map((x) => {
        if (!cards.has(x.i)) cards.set(x.i, card(x));
        return cards.get(x.i).el;
      }),
    );
  }
  s.sp.forEach((x) => cards.get(x.i).show(x));
  $('none').hidden = s.sp.length > 0;
  const p = JSON.stringify(s.pre);
  if (p !== prs) {
    prs = p;
    $('pre').replaceChildren(
      ...s.pre.map((n, i) => {
        const b = createEl('button', '', n);
        b.onclick = () => cmd('pre', i);
        return b;
      }),
    );
  }
  const q = JSON.stringify(s.src);
  if (q !== srs) {
    srs = q;
    $('src').replaceChildren(...s.src.map((n) => createEl('option', '', n)));
  }
  if (document.activeElement !== $('src')) $('src').selectedIndex = s.cur;
  $('un').disabled = !s.undo || s.busy;
  $('re').disabled = !s.redo || s.busy;
  $('sy').disabled = s.busy || s.sp.filter((x) => x.on).length < 2;
  clock();
}
async function poll() {
  try {
    const r = await fetch('state');
    if (!r.ok) throw 0;
    const s = await r.json();
    if (s.sp) show(s);
    fails = 0;
    $('off').hidden = true;
  } catch (e) {
    if (++fails > 2) $('off').hidden = false;
  }
}
poll();
setInterval(() => {
  if (!document.hidden) poll();
}, 1000);
setInterval(clock, 500);
document.addEventListener('visibilitychange', () => {
  if (!document.hidden) poll();
});
