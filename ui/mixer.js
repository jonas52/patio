// SPDX-License-Identifier: GPL-3.0-only
// Interface de la table de mixage.
// Échanges avec l'app : post({ c: 'commande', ... }) à l'aller, window.on('message', {...}) au retour.

const $ = (i) => document.getElementById(i),
  createEl = (t, c, x) => {
    const e = document.createElement(t);
    if (c) e.className = c;
    if (x != null) e.textContent = x;
    return e;
  };
// La même interface sert sur macOS (WebKit) et sur Windows (WebView2) : seuls quelques mots changent
const WINDOWS = !!window.chrome?.webview;
const post = (m) => {
  if (WINDOWS) window.chrome.webview.postMessage(m);
  else window.webkit?.messageHandlers?.app?.postMessage(m);
};
const local = (text) =>
  WINDOWS
    ? String(text)
        .replace(/Réglages Système > Bluetooth/g, 'Paramètres > Bluetooth et appareils')
        .replace(/\bCmd\b/g, 'Ctrl')
    : text;
const shortcut = (e) => (WINDOWS ? e.ctrlKey : e.metaKey);
if (WINDOWS) {
  const walk = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  while (walk.nextNode())
    if (walk.currentNode.parentNode.tagName !== 'SCRIPT')
      walk.currentNode.data = local(walk.currentNode.data);
  document.querySelectorAll('[title]').forEach((e) => (e.title = local(e.title)));
  $('firewall').hidden = false;
}
const clamp = (v, a, b) => Math.max(a, Math.min(b, v)),
  curve = (v) => (v / 100) ** 2;
let onAct = null,
  calm = [$('big').textContent, $('small').textContent], // dernier message normal, remis quand on ferme une alerte
  msg = { b: '', s: '' },
  spId = 0;
const say = (b, s, bad, act, fn) => {
  b = local(b);
  if (s != null) s = local(s);
  onAct = fn || null;
  $('act').hidden = !act;
  $('act').textContent = act || '';
  msg = { b, s: s ?? msg.s, bad: !!bad, act: act || '' };
  push();
  $('big').textContent = b;
  if (s != null) $('small').textContent = s;
  $('lcd').classList.toggle('bad', !!bad);
  $('close').hidden = !bad;
  if (!bad) calm = [b, msg.s];
};
$('close').onclick = () => say(...calm);
let settings = { master: 70, sp: {}, presets: {}, decks: [{ vol: 85, src: 'com.apple.Music' }] },
  speakers = new Map(),
  apps = [],
  busy = false,
  saveT;
const save = () => {
  clearTimeout(saveT);
  saveT = setTimeout(() => {
    post({ c: 'save', json: JSON.stringify(settings) });
    keep();
  }, 400);
};
// Historique : volumes, décalages, égaliseur et côtés
const FIELDS = ['vol', 'delay', 'low', 'mid', 'high', 'ch'],
  pick = (s) => Object.fromEntries(FIELDS.map((k) => [k, s[k]]));
const snap = () =>
  JSON.stringify({
    master: settings.master,
    sp: Object.fromEntries(Object.entries(settings.sp).map(([u, s]) => [u, pick(s)])),
  });
let past = [],
  future = [],
  cur = null;
const undoBtn = () => {
  $('undo').disabled = !past.length || busy;
  if (cur !== null) push();
};
function keep() {
  const n = snap();
  if (cur !== null && n !== cur) {
    const a = JSON.parse(cur),
      b = JSON.parse(n);
    for (const u in b.sp) if (!a.sp[u]) a.sp[u] = b.sp[u];
    const p = JSON.stringify(a);
    b.master = a.master;
    if (p !== JSON.stringify(b)) {
      past.push(p);
      if (past.length > 60) past.shift();
      future = [];
    }
  }
  cur = n;
  undoBtn();
}
function travel(from, to) {
  if (busy) return;
  if (cur !== null && snap() !== cur) {
    clearTimeout(saveT);
    keep();
  }
  if (!from.length) return;
  to.push(snap());
  const p = JSON.parse(from.pop());
  for (const u in p.sp) if (settings.sp[u]) Object.assign(settings.sp[u], p.sp[u]);
  cur = null;
  master.set(p.master);
  speakers.forEach((o) => {
    o.show();
    o.send();
  });
  cur = snap();
  undoBtn();
  push();
  say(
    to === future ? 'Réglage annulé' : 'Réglage rétabli',
    to === future ? 'Cmd + Maj + Z pour le rétablir.' : '',
  );
}

// Contrôle générique : fader vertical (fv), horizontal (fh) ou potard (kn). Maj = réglage fin, double-clic = valeur de départ.
function control(kind, label, o, cb) {
  const el = createEl('div', kind),
    i = createEl('i');
  el.append(i);
  let v = o.def,
    raw = v;
  el.tabIndex = 0;
  el.setAttribute('role', 'slider');
  el.setAttribute('aria-label', label);
  el.title = label;
  el.setAttribute('aria-valuemin', o.min);
  el.setAttribute('aria-valuemax', o.max);
  const step = o.step || 1;
  el.set = (x, quiet) => {
    v = clamp(Math.round(x / step) * step, o.min, o.max);
    const f = (v - o.min) / (o.max - o.min),
      z = o.min < 0 ? 0.5 : 0;
    el.style.setProperty('--f', f * 100 + '%');
    el.style.setProperty('--p', Math.min(f, z) * 270 + 'deg');
    el.style.setProperty('--q', Math.max(f, z) * 270 + 'deg');
    if (kind === 'fv') i.style.top = `calc(13px + (100% - 26px)*${1 - f})`;
    else if (kind === 'fh') i.style.left = `calc(13px + (100% - 26px)*${f})`;
    else i.style.transform = `rotate(${-135 + 270 * f}deg)`;
    el.setAttribute('aria-valuenow', v);
    if (!quiet) cb(v);
  };
  el.onpointerdown = (e) => {
    if (e.button) return;
    el.setPointerCapture(e.pointerId);
    el.focus();
    raw = v;
    let x = e.clientX,
      y = e.clientY;
    if (kind !== 'kn' && e.target === el) {
      const r = el.getBoundingClientRect(),
        f =
          kind === 'fv'
            ? 1 - (e.clientY - r.top - 13) / (r.height - 26)
            : (e.clientX - r.left - 13) / (r.width - 26);
      raw = o.min + clamp(f, 0, 1) * (o.max - o.min);
      el.set(raw);
    }
    el.onpointermove = (m) => {
      const dx = m.clientX - x,
        dy = y - m.clientY;
      x = m.clientX;
      y = m.clientY;
      const len = kind === 'kn' ? 170 : (kind === 'fv' ? el.clientHeight : el.clientWidth) - 26,
        d = kind === 'kn' ? dx + dy : kind === 'fv' ? dy : dx;
      raw = clamp(raw + (d / len) * (o.max - o.min) * (m.shiftKey ? 0.15 : 1), o.min, o.max);
      el.set(raw);
    };
  };
  el.onpointerup = el.onpointercancel = () => {
    el.onpointermove = null;
  };
  el.ondblclick = () => el.set(o.reset ? o.reset() : o.def);
  el.onwheel = (e) => {
    e.preventDefault();
    raw = clamp(
      (Math.abs(raw - v) < step ? raw : v) - ((e.deltaY || e.deltaX) * (o.max - o.min)) / 2500,
      o.min,
      o.max,
    );
    el.set(raw);
  };
  el.onkeydown = (e) => {
    const k = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1, PageUp: 10, PageDown: -10 }[e.key];
    if (k) {
      e.preventDefault();
      el.set(v + k * step);
    }
  };
  el.set(v, true);
  return el;
}
const vu = () => {
  const e = createEl('div', 'vu');
  e.append(createEl('i'));
  e.lv = 0;
  e.show = (p) => {
    const x = p > 0 ? clamp((20 * Math.log10(p) + 48) / 48, 0, 1) : 0;
    e.lv = Math.max(x, e.lv - 0.06);
    e.firstChild.style.clipPath = `inset(${100 - e.lv * 100}% 0 0 0)`;
  };
  return e;
};
const wrap = (c, l) => {
  const e = createEl('div', 'k');
  e.append(c, createEl('span', 'cap', l));
  return e;
};
function num(label, min, max, cb) {
  const n = createEl('input', 'num');
  n.inputMode = 'numeric';
  n.setAttribute('aria-label', label);
  n.onchange = () => {
    const v = parseInt(n.value, 10);
    cb(clamp(isNaN(v) ? 0 : v, min, max));
    n.blur();
  };
  n.onkeydown = (e) => {
    if (e.key === 'Enter') n.blur();
  };
  n.onfocus = () => n.select();
  return n;
}

// --- Platines
const IC = {
  prev: 'M6 5h2.4v14H6zM20 5v14L9.5 12z',
  next: 'M15.600 5H18v14h-2.400zM4 5l10.500 7L4 19z',
  play: 'M7 4.500v15l13-7.500z',
  pause: 'M6.500 5h4v14h-4zM13.500 5h4v14h-4z',
};
function icon(b, n) {
  if (b.ic === n) return;
  b.ic = n;
  const v = document.createElementNS('http://www.w3.org/2000/svg', 'svg'),
    p = document.createElementNS(v.namespaceURI, 'path');
  v.setAttribute('viewBox', '0 0 24 24');
  p.setAttribute('d', IC[n]);
  v.append(p);
  b.replaceChildren(v);
}
const mmss = (s) => Math.floor(s / 60) + ':' + String(Math.floor(s % 60)).padStart(2, '0');
const SCRIPTED = { 'com.apple.Music': 'Musique', 'com.spotify.client': 'Spotify' };
const DEF = ['#ff8a3d', '#46b9e6'];
function tint(a, b) {
  const R = document.documentElement.style;
  R.setProperty('--a1', a);
  R.setProperty('--c', a);
  R.setProperty('--c2', b);
  acc = a;
  acc2 = b;
  if (typeof decks === 'object') push();
}
let acc = DEF[0],
  acc2 = DEF[1],
  bgi = 0;
function backdrop(url) {
  const l = $('bg').children;
  l[bgi].className = '';
  if (url) {
    bgi = 1 - bgi;
    l[bgi].style.backgroundImage = `url("${url}")`;
    l[bgi].className = 'on';
  }
}
// Deux couleurs vives tirées de la pochette, assez claires pour rester lisibles
function palette(img) {
  const k = document.createElement('canvas');
  k.width = k.height = 40;
  const x = k.getContext('2d');
  x.drawImage(img, 0, 0, 40, 40);
  const D = x.getImageData(0, 0, 40, 40).data,
    H = Array.from({ length: 24 }, () => [0, 0, 0]);
  for (let i = 0; i < D.length; i += 4) {
    const r = D[i] / 255,
      g = D[i + 1] / 255,
      b = D[i + 2] / 255,
      M = Math.max(r, g, b),
      m = Math.min(r, g, b),
      d = M - m;
    if (d < 0.14 || M < 0.2) continue;
    let h = M === r ? ((g - b) / d + 6) % 6 : M === g ? (b - r) / d + 2 : (r - g) / d + 4;
    h *= 60;
    const w = d * d,
      e = H[Math.floor(h / 15) % 24];
    e[0] += w;
    e[1] += h * w;
    e[2] += (d / M) * w;
  }
  const o = H.map((e, i) => ({ w: e[0], h: e[0] ? e[1] / e[0] : 0, s: e[0] ? e[2] / e[0] : 0 })).sort(
    (a, b) => b.w - a.w,
  );
  if (o[0].w < 2) return ['#f0dcc0', '#b9c6cf'];
  const gap = (a, b) => Math.min(Math.abs(a - b), 360 - Math.abs(a - b)),
    two = o.find((e) => e.w > o[0].w * 0.04 && gap(e.h, o[0].h) > 40) || {
      h: (o[0].h + 150) % 360,
      s: o[0].s,
    };
  const css = (e) =>
    `hsl(${Math.round(e.h)} ${Math.round(45 + 45 * Math.min(1, e.s))}% ${e.h > 205 && e.h < 290 ? 74 : e.h > 40 && e.h < 190 ? 60 : 67}%)`;
  return [css(o[0]), css(two)];
}
const decks = [0].map((d) => {
  const el = createEl('div', 'deck'),
    pl = createEl('div', 'plat'),
    wh = createEl('div', 'wheel'),
    lab = createEl('div', 'lab'),
    cover = createEl('div', 'cover'),
    img = createEl('img'),
    ask = createEl('button', '', 'Chercher les pochettes sur Internet');
  wh.append(createEl('div', 'disc'), lab);
  cover.append(img, ask);
  pl.append(wh, cover);
  img.alt = '';
  img.hidden = ask.hidden = true;
  const info = createEl('div', 'info'),
    name = createEl('div', 'name'),
    by = createEl('div', 'by'),
    cv = createEl('canvas'),
    tr = createEl('div', 'tr'),
    prev = createEl('button'),
    play = createEl('button', 'pp'),
    next = createEl('button'),
    pg = createEl('div', 'prog'),
    t0 = createEl('span', 'time'),
    t1 = createEl('span', 'time'),
    sel = createEl('select'),
    src = createEl('div', 'src'),
    tp0 = createEl('div', 'tempo');
  prev.setAttribute('aria-label', 'Morceau précédent');
  next.setAttribute('aria-label', 'Morceau suivant');
  icon(prev, 'prev');
  icon(next, 'next');
  sel.setAttribute('aria-label', 'Source de la musique');
  cv.width = 1400;
  cv.height = 112;
  let quiet = 99,
    drag = false;
  const hist = new Array(150).fill(0);
  const o = {
    el,
    sel,
    mode: 'none',
    dur: 0,
    peaks: [],
    pos: 0,
    at: 0,
    playing: false,
    track: null,
    art: null,
  };
  const bar = control('fh', 'Position dans le morceau', { min: 0, max: 1000, def: 0 }, (v) => {
    drag = true;
    t0.textContent = mmss((v / 1000) * o.dur);
    clearTimeout(o.sk);
    o.sk = setTimeout(() => {
      drag = false;
      const t = (v / 1000) * o.dur;
      o.pos = t;
      o.at = performance.now();
      o.mode === 'file' ? post({ c: 'seek', d, t }) : post({ c: 'media', do: 'seek', t });
    }, 180);
  });
  const tl = createEl('span', 'cap', 'Tempo 0,0 %'),
    tp = control('fh', 'Tempo du fichier', { min: -8, max: 8, def: 0, step: 0.1 }, (v) => {
      post({ c: 'tempo', d, v: 1 + v / 100 });
      tl.textContent = 'Tempo ' + (v > 0 ? '+' : '') + v.toFixed(1).replace('.', ',') + ' %';
    });
  tp0.append(tl, tp);
  pg.append(t0, bar, t1);
  tr.append(prev, play, next, pg);
  // Windows donne le morceau et les commandes de n'importe quelle app
  const scripted = (o.scripted = () =>
    o.mode === 'live' && (!!SCRIPTED[settings.decks[0].src] || (WINDOWS && !!o.track?.title)));
  const toggle = () => {
    if (o.mode === 'file') post({ c: 'play', d, on: !o.playing });
    else if (scripted()) {
      o.pos = now();
      o.at = performance.now();
      o.playing = !o.playing;
      o.hold = performance.now() + 1200;
      post({ c: 'media', do: 'toggle' });
      o.show();
    }
  };
  const skip = (k) => {
    if (o.mode === 'file') post({ c: 'seek', d, t: 0 });
    else if (scripted()) post({ c: 'media', do: k });
  };
  play.onclick = toggle;
  prev.onclick = () => skip('prev');
  next.onclick = () => skip('next');
  o.keys = { toggle, skip };
  o.seek = (t) => {
    if (!o.dur) return;
    t = clamp(t, 0, o.dur);
    o.pos = t;
    o.at = performance.now();
    o.mode === 'file' ? post({ c: 'seek', d, t }) : post({ c: 'media', do: 'seek', t });
    o.clock();
    push();
  };
  const now = () =>
    o.mode === 'file' || !o.playing
      ? o.pos
      : Math.min(o.dur || 1e9, o.pos + (performance.now() - o.at) / 1000);
  ask.onclick = () => {
    settings.net = true;
    save();
    ask.hidden = true;
    post({ c: 'net', on: true });
  };
  sel.onchange = () => {
    const v = sel.value;
    if (v === 'file') {
      post({ c: 'open', d });
      o.fill();
    } else {
      settings.decks[d].src = v;
      save();
      o.track = null;
      o.setArt(null);
      post({ c: 'source', d, app: v });
    }
  };
  o.fill = () => {
    const cur = o.mode === 'file' ? 'cur' : settings.decks[d].src,
      list = [
        ['', 'Aucune source'],
        ['com.apple.Music', 'Musique (Apple Music)'],
        ['com.spotify.client', 'Spotify'],
      ];
    if (o.mode === 'file') list.unshift(['cur', 'Fichier : ' + o.title]);
    for (const a of apps) if (!list.some((l) => l[0] === a.id)) list.push([a.id, a.name]);
    if (cur && cur !== '*' && !list.some((l) => l[0] === cur)) list.push([cur, cur]);
    list.push(['*', "Tout le son de l'ordinateur"], ['file', 'Charger un fichier…']);
    sel.replaceChildren(
      ...list.map(([v, t]) => {
        const p = createEl('option', '', t);
        p.value = v;
        return p;
      }),
    );
    sel.value = cur;
  };
  const g = cv.getContext('2d');
  o.draw = () => {
    const W = cv.width,
      H = cv.height,
      f = o.mode === 'file',
      a = f ? o.peaks : hist,
      n = a.length,
      w = W / n;
    g.clearRect(0, 0, W, H);
    a.forEach((p, i) => {
      const h = Math.max(5, Math.min(1, p * 1.1) * H * 0.96),
        lit = f ? i / n < o.pos / o.dur : p > 0.003;
      g.fillStyle = lit ? acc : '#ffffff40';
      g.globalAlpha = lit && !f ? 0.35 + (0.65 * i) / n : 1;
      g.beginPath();
      g.roundRect(i * w, (H - h) / 2, w * 0.6, h, w * 0.3);
      g.fill();
    });
    g.globalAlpha = 1;
  };
  o.setArt = (url) => {
    o.art = url;
    if (!url) {
      img.hidden = true;
      lab.style.backgroundImage = '';
      backdrop(null);
      tint(...DEF);
      o.draw();
      return;
    }
    const p = new Image();
    p.onload = () => {
      if (o.art !== url) return;
      img.src = url;
      img.hidden = false;
      ask.hidden = true;
      lab.style.backgroundImage = `url("${url}")`;
      backdrop(url);
      tint(...palette(p));
      o.draw();
    };
    p.onerror = () => {
      if (o.art === url) o.setArt(null);
    };
    p.src = url;
  };
  o.show = () => {
    const f = o.mode === 'file',
      sc = scripted(),
      k = o.track,
      app = SCRIPTED[settings.decks[0].src];
    name.textContent = f
      ? o.title
      : sc && k?.title
        ? k.title
        : o.mode === 'live'
          ? sel.selectedOptions[0]?.text || 'Musique'
          : 'Choisis ta musique';
    by.textContent = f
      ? 'Fichier audio'
      : sc
        ? k?.title
          ? [k.artist, k.album].filter(Boolean).join(' · ')
          : k?.denied
            ? 'Pour afficher les titres : Réglages Système > Confidentialité et sécurité > Automatisation'
            : 'Lance un morceau dans ' + app
        : o.mode === 'live'
          ? 'Son capté en direct'
          : 'Sélectionne une source ci-dessous';
    tr.hidden = !(f || sc);
    tp0.hidden = !f;
    next.hidden = f;
    pg.style.visibility = o.dur ? '' : 'hidden';
    icon(play, o.playing ? 'pause' : 'play');
    play.setAttribute('aria-label', o.playing ? 'Pause' : 'Lecture');
    prev.setAttribute('aria-label', f ? 'Retour au début' : 'Morceau précédent');
    o.clock();
    if (o.ready) push();
  };
  o.clock = () => {
    if (drag) return;
    const p = now();
    t0.textContent = mmss(p);
    t1.textContent = mmss(o.dur);
    bar.set(o.dur ? (p / o.dur) * 1000 : 0, true);
  };
  o.setTrack = (m) => {
    if (o.mode === 'file') return;
    const was = o.track;
    o.track = m.app ? m : null;
    const same = was && m.app && was.key === m.key;
    o.dur = m.dur || 0;
    if (!(o.hold > performance.now() && same)) {
      o.playing = !!m.playing;
      o.pos = m.pos || 0;
      o.at = performance.now();
    }
    if (!same && o.art) o.setArt(null);
    o.show();
  };
  o.noArt = () => {
    ask.hidden = WINDOWS || !!settings.net || !o.track?.title;
  };
  o.tick = (p, on, pk) => {
    const f = o.mode === 'file';
    if (f) {
      o.pos = p;
      if (on !== o.playing) {
        o.playing = on;
        o.show();
      } else if (on && Date.now() - tickPush > 2000) {
        tickPush = Date.now();
        push();
      }
    }
    o.clock();
    quiet = pk > 0.003 ? 0 : quiet + 1;
    pl.classList.toggle('turn', f ? on : quiet < 14);
    if (f) o.draw();
    else if (quiet < 160) {
      hist.push(pk);
      hist.shift();
      o.draw();
    }
  };
  o.fader = control('fh', 'Volume de la musique', { min: 0, max: 100, def: 85 }, (v) => {
    settings.decks[d].vol = v;
    post({ c: 'dgain', d, v: curve(v) / curve(85) });
    save();
  });
  info.append(name, by, cv, tr, tp0, src);
  el.append(pl, info);
  src.append(sel, createEl('span', 'cap', 'Volume musique'), o.fader);
  o.fill();
  o.show();
  o.draw();
  o.ready = true;
  return o;
});
document.addEventListener(
  'keydown',
  (e) => {
    if (/^(INPUT|SELECT|BUTTON)$/.test(e.target.tagName)) return;
    if (e.key === ' ') {
      e.preventDefault();
      decks[0].keys.toggle();
    } else if (shortcut(e) && e.key === 'ArrowRight') {
      e.preventDefault();
      e.stopPropagation();
      decks[0].keys.skip('next');
    } else if (shortcut(e) && e.key === 'ArrowLeft') {
      e.preventDefault();
      e.stopPropagation();
      decks[0].keys.skip('prev');
    }
  },
  true,
);
$('top').append(decks[0].el);

// --- Général
const mvu = vu(),
  mo = createEl('span', 'cap', '70 %'),
  master = control('fv', 'Volume général', { min: 0, max: 100, def: 70 }, (v) => {
    settings.master = v;
    mo.textContent = v + ' %';
    speakers.forEach((o) => o.send());
    save();
    post({ c: 'master', v });
    push();
  });
$('gen').append(master, mvu);
$('gen').style.setProperty('--h', '330px');
$('gen').after(mo);

// --- Enceintes
const EQ = [
    ['high', 'Aigus'],
    ['mid', 'Médiums'],
    ['low', 'Graves'],
  ],
  CH = [
    ['Sté', 'Stéréo'],
    ['G', 'Côté gauche'],
    ['D', 'Côté droit'],
    ['Mo', 'Mono'],
  ];
function speaker(d) {
  const s = (settings.sp[d.uid] ??= {
    vol: 35,
    delay: 0,
    low: 0,
    mid: 0,
    high: 0,
    ch: 0,
    hidden: d.kind === 'virtuel',
    on: d.kind === 'bt',
  });
  const o = { id: spId++, d, s, on: false, mute: false, sent: '' },
    el = (o.el = createEl('div', 'sp')),
    b = createEl('b', '', d.name);
  b.title = d.name;
  const box = createEl('div', 'box'),
    wf = createEl('u'),
    hd = createEl('div', 'hd'),
    ht = createEl('div');
  box.append(createEl('u'), wf);
  hd.append(box, ht);
  const on = createEl('button'),
    seg = createEl('div', 'seg'),
    body = createEl('div', 'body'),
    k = createEl('div', 'kns'),
    f = createEl('div', 'col'),
    two = createEl('div', 'two'),
    mu = createEl('button', 'mute', 'Muet'),
    te = createEl('button', '', 'Tester'),
    hi = createEl('button', 'link');
  o.send = () => {
    const m = {
        c: 'set',
        uid: d.uid,
        gain: o.mute || muteAll ? 0 : curve(s.vol) * curve(settings.master),
        delay: s.delay,
        low: s.low,
        mid: s.mid,
        high: s.high,
        ch: s.ch,
      },
      j = JSON.stringify(m);
    if (o.on && j !== o.sent) {
      o.sent = j;
      post(m);
    }
  };
  const up = () => {
    o.send();
    o.show();
    save();
    push();
  };
  const segb = CH.map(([t, l], i) => {
    const x = createEl('button', '', t);
    x.title = l;
    x.setAttribute('aria-label', l);
    x.onclick = () => {
      s.ch = i;
      up();
    };
    seg.append(x);
    return x;
  });
  const kn = EQ.map(([id, l]) => {
    const c = control('kn', l + ' de ' + d.name, { min: -12, max: 12, def: 0, step: 0.5 }, (v) => {
      s[id] = v;
      up();
    });
    k.append(wrap(c, l));
    return [c, id];
  });
  const dl = control(
      'kn',
      'Décalage de ' + d.name,
      { min: 0, max: 1000, def: 0, reset: () => s.auto || 0 },
      (v) => {
        s.delay = v;
        up();
      },
    ),
    dn = num('Décalage en ms de ' + d.name, 0, 1000, (v) => {
      s.delay = v;
      up();
    });
  const fd = control('fv', 'Volume de ' + d.name, { min: 0, max: 100, def: 35 }, (v) => {
      s.vol = v;
      up();
    }),
    vn = num('Volume de ' + d.name, 0, 100, (v) => {
      s.vol = v;
      up();
    });
  o.vu = vu();
  const fr = createEl('div', 'fr'),
    r1 = createEl('div', 'row'),
    r2 = createEl('div', 'row');
  fr.append(fd, o.vu);
  r1.append(vn, createEl('span', 'cap', '%'));
  r2.append(dn, createEl('span', 'cap', 'ms'));
  const kd = wrap(dl, 'Décalage');
  kd.append(r2);
  k.append(kd);
  fr.style.setProperty('--h', '190px');
  f.append(fr, r1);
  body.append(f, k);
  two.append(mu, te, hi);
  const hr = createEl('div', 'row hr');
  hr.append(on, seg);
  const bt = createEl('span', 'bat');
  bt.append(createEl('i'), createEl('span'));
  bt.hidden = true;
  const nm = createEl('div', 'row nm');
  nm.append(b, bt);
  ht.append(nm, hr);
  o.battery = (p) => {
    bt.hidden = p == null;
    if (p == null) return;
    bt.firstChild.style.setProperty('--n', p / 100);
    bt.lastChild.textContent = p + ' %';
    bt.classList.toggle('low', p <= 20);
    bt.title = 'Batterie de ' + d.name + ' : ' + p + ' %';
  };
  el.append(hd, body, two);
  o.tint = (i) => el.style.setProperty('--c', i % 2 ? 'var(--c2)' : 'var(--a1)');
  o.level = (p) => {
    o.vu.show(p);
    const l = o.vu.lv;
    wf.style.scale = 1 + l * 0.09;
    el.style.setProperty('--l', l);
  };
  on.onclick = () => {
    s.on = !o.on;
    post({ c: 'on', uid: d.uid, on: s.on });
    save();
  };
  o.up = up;
  o.toggle = () => on.onclick();
  mu.onclick = () => {
    o.mute = !o.mute;
    up();
  };
  te.onclick = () => post({ c: 'beep', uid: d.uid });
  hi.onclick = () => {
    s.hidden = !s.hidden;
    if (s.hidden && o.on) {
      s.on = false;
      post({ c: 'on', uid: d.uid, on: false });
    }
    up();
    hidden();
  };
  o.show = () => {
    on.textContent = o.on ? 'Activée' : 'Activer';
    on.setAttribute('aria-pressed', o.on);
    on.disabled = busy;
    te.disabled = !o.on || busy;
    mu.setAttribute('aria-pressed', o.mute);
    hi.textContent = s.hidden ? 'Afficher' : 'Masquer';
    el.classList.toggle('hid', !!s.hidden);
    el.classList.toggle('live', o.on);
    segb.forEach((x, i) => x.setAttribute('aria-pressed', s.ch === i));
    kn.forEach(([c, id]) => c.set(s[id], true));
    dl.set(s.delay, true);
    fd.set(s.vol, true);
    if (document.activeElement !== dn) dn.value = s.delay;
    if (document.activeElement !== vn) vn.value = s.vol;
  };
  return o;
}
let all = false,
  started = false,
  muteAll = false;
const seenLost = new Set();
function hidden() {
  const n = [...speakers.values()].filter((o) => o.s.hidden).length;
  if (!n) all = false;
  $('seeHid').hidden = !n;
  $('seeHid').textContent = all ? 'Cacher les masquées' : 'Sorties masquées (' + n + ')';
  $('list').classList.toggle('all', all);
  [...speakers.values()].sort((a, b) => !!a.s.hidden - !!b.s.hidden).forEach((o, i) => o.tint(i));
}
$('seeHid').onclick = () => {
  all = !all;
  hidden();
};
const active = () => [...speakers.values()].filter((o) => o.on);
function setOuts(list) {
  const seen = new Set(),
    back = [];
  let lost = 0;
  for (const d of list) {
    seen.add(d.uid);
    let o = speakers.get(d.uid);
    if (!o) {
      o = speaker(d);
      if (started && o.s.on && !o.s.hidden && !d.on) post({ c: 'on', uid: d.uid, on: true });
      speakers.set(d.uid, o);
      $('list').append(o.el);
    }
    d.on = !!d.on;
    if (o.on !== d.on) {
      o.on = d.on;
      o.sent = '';
      o.send();
      if (o.on && seenLost.delete(d.uid) && active().length > 1) back.push(o);
    }
    o.show();
  }
  for (const [u, o] of speakers)
    if (!seen.has(u)) {
      if (o.on) {
        lost++;
        seenLost.add(u);
      }
      o.el.remove();
      speakers.delete(u);
    }
  if (lost)
    say("Une enceinte s'est déconnectée", 'Rallume-la : elle reviendra toute seule avec tes réglages.', true);
  if (back.length) {
    const o = back[0];
    say(
      '« ' + o.d.name + ' » est revenue',
      "Son retard a pu changer. Si tu entends de l'écho, je peux la recaler (12 secondes de silence).",
      false,
      'Recaler',
      () => resync(o),
    );
  }
  hidden();
  batteries();
  push();
}

// --- Préréglages
const BUILT = {
  Neutre: { low: 0, mid: 0, high: 0 },
  Soirée: { low: 6, mid: 0, high: 3 },
  Calme: { low: -3, mid: 0, high: -2, master: 40 },
  Voix: { low: -6, mid: 4, high: 1 },
};
let presetRun = {};
function presets() {
  const P = $('pres');
  P.replaceChildren();
  const add = (t, f, del) => {
    const b = createEl('button', '', t);
    b.onclick = f;
    if (del) {
      b.title = 'Clic droit pour supprimer';
      b.oncontextmenu = (e) => {
        e.preventDefault();
        del();
      };
    }
    P.append(b);
  };
  presetRun = {};
  const put = (n, g, del) => {
    const f = () => {
      if (busy) return;
      if (cur !== null) keep();
      g();
    };
    presetRun[n] = f;
    add(n, f, del);
  };
  for (const n in BUILT)
    put(n, () => {
      const p = BUILT[n];
      speakers.forEach((o) => {
        Object.assign(o.s, { low: p.low, mid: p.mid, high: p.high });
        o.show();
        o.send();
      });
      if (p.master != null) master.set(p.master);
      say('Préréglage ' + n, 'Les basses, médiums et aigus sont réglés sur toutes les enceintes.');
      save();
    });
  for (const n of Object.keys(settings.presets))
    put(
      n,
      () => {
        const p = settings.presets[n];
        for (const u in p.sp) if (settings.sp[u]) Object.assign(settings.sp[u], p.sp[u]);
        speakers.forEach((o) => {
          o.show();
          o.send();
        });
        master.set(p.master);
        say('Préréglage ' + n, 'Volumes, décalages, égaliseur et côtés restaurés.');
      },
      () => {
        delete settings.presets[n];
        presets();
        save();
      },
    );
  add('Enregistrer…', () => {
    const i = createEl('input');
    i.placeholder = 'Nom, puis Entrée';
    i.style.width = '150px';
    i.maxLength = 20;
    i.setAttribute('aria-label', 'Nom du préréglage');
    P.replaceChildren(i);
    i.focus();
    let ok = false;
    i.onkeydown = (e) => {
      if (e.key === 'Enter') i.blur();
      if (e.key === 'Escape') {
        i.value = '';
        i.blur();
      }
    };
    i.onblur = () => {
      if (ok) return;
      ok = true;
      const n = i.value.trim();
      if (n && !BUILT[n]) {
        const sp = {};
        for (const u in settings.sp) {
          sp[u] = pick(settings.sp[u]);
        }
        settings.presets[n] = { master: settings.master, sp };
        save();
        say('Préréglage « ' + n + ' » enregistré', 'Clic droit dessus pour le supprimer.');
      }
      presets();
    };
  });
}

// --- Synchro
let syncList = [],
  only = null;
function resync(o) {
  const ref = active().find((x) => x !== o);
  if (!o.on || !ref || busy) return;
  only = o;
  syncList = [ref, o];
  $('clicks').setAttribute('aria-pressed', false);
  lock(true);
  say('Je recale « ' + o.d.name + ' »', "Fais silence et laisse l'ordinateur là où tu écoutes.");
  post({ c: 'sync', uids: [ref.d.uid, o.d.uid] });
}
function lock(b) {
  busy = b;
  $('auto').disabled = $('start').disabled = $('clicks').disabled = $('act').disabled = b;
  undoBtn();
  speakers.forEach((o) => o.show());
}
function sync() {
  only = null;
  syncList = active();
  if (syncList.length < 2) {
    say('Active au moins deux enceintes', 'La synchro compare les enceintes entre elles.', true);
    return;
  }
  $('clicks').setAttribute('aria-pressed', false);
  lock(true);
  say('Synchro en cours', "Fais silence et laisse l'ordinateur là où tu écoutes.");
  post({ c: 'sync', uids: syncList.map((o) => o.d.uid) });
}
$('auto').onclick = sync;
function wake(auto) {
  let n = 0;
  const known = Object.values(settings.sp).some((x) => x.auto != null || x.delay > 0);
  if (auto && !known) return; // première fois : on attend le clic, car la synchro siffle et demande le micro
  speakers.forEach((o) => {
    if (!o.on && !o.s.hidden && o.s.on) {
      post({ c: 'on', uid: o.d.uid, on: true });
      n++;
    }
  });
  if (!n && !active().length) {
    if (auto) {
      started = true;
      $('start').hidden = true;
      say("J'attends tes enceintes", "Allume-les : elles s'activeront toutes seules avec tes réglages.");
    } else
      say(
        'Aucune enceinte Bluetooth',
        'Connecte-les dans Réglages Système > Bluetooth, ou active une sortie ci-dessous.',
        true,
      );
    return;
  }
  started = true;
  $('start').hidden = true;
  setTimeout(
    () => {
      if (known)
        say(
          'Tes réglages sont repris',
          "En cas d'écho, clique sur Synchro auto. Annuler revient en arrière.",
        );
      else if (active().length > 1) sync();
      else say('Une enceinte active', 'Lance ta musique.');
    },
    n ? 900 : 0,
  );
}
$('throughok').onclick = () => {
  settings.through = true;
  save();
  $('through').hidden = true;
};
$('start').onclick = () => wake(false);
$('act').onclick = () => {
  const f = onAct;
  $('act').hidden = true;
  f && f();
};
$('undo').onclick = () => travel(past, future);
document.addEventListener('keydown', (e) => {
  if (shortcut(e) && e.key.toLowerCase() === 'z' && e.target.tagName !== 'INPUT') {
    e.preventDefault();
    e.shiftKey ? travel(future, past) : travel(past, future);
  }
});
// --- État partagé avec la barre de menus et la télécommande
let pushed = '',
  queued = false;
const sources = () => [...decks[0].sel.options].filter((x) => x.value !== 'file' && x.value !== 'cur'),
  presetNames = () => [...Object.keys(BUILT), ...Object.keys(settings.presets)];
let tickPush = 0;
function push() {
  if (queued) return;
  queued = true;
  queueMicrotask(() => {
    queued = false;
    const o = decks[0],
      f = o.mode === 'file',
      k = o.track,
      ctl = f || o.scripted(),
      low = active().filter((x) => x.bat != null && x.bat <= 15);
    const d = {
        title: f ? o.title : k?.title || (o.mode === 'live' ? "Son de l'ordinateur" : ''),
        artist: f ? '' : k?.artist || '',
        playing: !!o.playing,
        ctl,
        master: settings.master,
        mute: muteAll,
        c1: acc,
        c2: acc2,
        art: o.art && k ? k.key : '',
        sp: [...speakers.values()]
          .filter((x) => !x.s.hidden || x.on)
          .map((x) => ({
            i: x.id,
            n: x.d.name,
            on: x.on,
            v: x.s.vol,
            b: x.bat ?? null,
            m: x.mute,
            low: x.s.low,
            mid: x.s.mid,
            high: x.s.high,
            d: x.s.delay,
            ch: x.s.ch,
          })),
        pos: o.pos,
        ts: Math.round((Date.now() - (f ? 0 : performance.now() - o.at)) / 1000) * 1000,
        dur: o.dur,
        file: f,
        album: f ? '' : k?.album || '',
        pre: presetNames(),
        src: sources().map((x) => x.textContent),
        cur: sources().findIndex((x) => x.value === o.sel.value),
        undo: past.length > 0,
        redo: future.length > 0,
        busy,
        msg,
      },
      j = JSON.stringify(d);
    if (j === pushed) return;
    pushed = j;
    post({
      c: 'state',
      json: j,
      title: d.title,
      artist: d.artist,
      playing: d.playing,
      ctl,
      master: d.master,
      warn: low.length ? low[0].d.name + ' : ' + low[0].bat + ' %' : '',
    });
  });
}
$('keys').onclick = () => {
  const on = $('keys').getAttribute('aria-pressed') !== 'true';
  settings.keys = on;
  save();
  post({ c: 'keys', on, v: settings.master });
};
$('rem').onclick = () => post({ c: 'remote', do: 'start' });
$('remok').onclick = () => {
  $('modal').hidden = true;
};
$('remnew').onclick = () => post({ c: 'remote', do: 'new' });
$('remoff').onclick = () => post({ c: 'remote', do: 'stop' });
$('modal').onclick = (e) => {
  if (e.target === $('modal')) $('modal').hidden = true;
};
$('addr').onfocus = (e) => e.target.select();
$('clicks').onclick = (e) => {
  const on = e.target.getAttribute('aria-pressed') !== 'true';
  e.target.setAttribute('aria-pressed', on);
  post({ c: 'clicks', on });
};

// --- Batteries : rapport Bluetooth de macOS (profil) et liste des accessoires (pmset)
let batText = {};
const warned = new Set();
function batteries() {
  const hex = (x) =>
      String(x)
        .toUpperCase()
        .replace(/[^0-9A-F]/g, ''),
    low = (x) => String(x).trim().toLowerCase(),
    byA = {},
    byN = {};
  for (const l of (batText.acc || '').split('\n')) {
    const m = l.match(/^\s*-(.+?)\s*(?:\(id=\d+\))?\s+(\d{1,3})%/);
    if (m) byN[low(m[1])] = +m[2];
  }
  try {
    for (const c of JSON.parse(batText.bt || '{}').SPBluetoothDataType || [])
      for (const e of c.device_connected || [])
        for (const n in e) {
          const v = Object.keys(e[n])
            .filter((k) => /^device_batteryLevel/.test(k) && !/case/i.test(k))
            .map((k) => parseInt(e[n][k], 10))
            .filter((x) => x >= 0 && x <= 100);
          if (v.length) {
            const p = Math.min(...v);
            byN[low(n)] = p;
            if (e[n].device_address) byA[hex(e[n].device_address)] = p;
          }
        }
  } catch (e) {}
  speakers.forEach((o, u) => {
    const a = /^([0-9A-F]{2}[-:]){5}[0-9A-F]{2}/i.exec(u);
    const p =
      batText.levels?.[u] ?? (a && byA[hex(a[0])]) ?? (o.d.kind === 'bt' ? byN[low(o.d.name)] : null) ?? null;
    o.battery(p);
    o.bat = p;
    if (p != null && p > 25) warned.delete(u);
    if (p != null && p <= 15 && o.on && !warned.has(u) && !busy) {
      warned.add(u);
      say('Batterie faible : « ' + o.d.name + ' »', 'Il reste ' + p + ' %. Pense à la brancher.', true);
    }
  });
  push();
}

// --- Messages de l'app
const app = {
  init(m) {
    if (m.state) {
      try {
        const s = JSON.parse(m.state);
        settings = { ...settings, ...s };
      } catch (e) {}
    }
    apps = m.apps || [];
    master.set(settings.master, true);
    mo.textContent = settings.master + ' %';
    post({ c: 'cross', v: -1 });
    post({ c: 'net', on: !!settings.net });
    decks.forEach((o, d) => {
      o.fader.set(settings.decks[d].vol);
      o.fill();
      o.show();
      if (settings.decks[d].src) post({ c: 'source', d, app: settings.decks[d].src });
    });
    presets();
    setOuts(m.outs);
    cur = snap();
    if (settings.keys !== false) post({ c: 'keys', on: true, v: settings.master });
    wake(true);
  },
  outs(m) {
    setOuts(m.outs);
  },
  apps(m) {
    apps = m.apps;
    decks.forEach((o) => {
      if (document.activeElement !== o.sel) o.fill();
    });
  },
  // Windows : l'app captée vient d'être baissée dans le mélangeur, on l'explique une fois
  duck(m) {
    $('through').hidden = !m.on || !!settings.through;
  },
  keys(m) {
    $('keys').setAttribute('aria-pressed', !!m.on);
    if (m.why) say('Touches de volume indisponibles', m.why, true);
    if (!m.on && muteAll) {
      muteAll = false;
      speakers.forEach((o) => o.send());
      push();
    }
  },
  remote(m) {
    $('rem').setAttribute('aria-pressed', !!m.on);
    if (m.why) {
      say('Télécommande impossible', m.why, true);
      $('modal').hidden = true;
      return;
    }
    $('modal').hidden = !m.on;
    if (m.on) {
      $('qr').src = m.qr || qrCode(m.url);
      $('addr').value = m.url;
    }
  },
  cmd(m) {
    const k = decks[0].keys,
      v = m.v,
      o = [...speakers.values()].find((x) => x.id === m.i);
    const free = {
      toggle: k.toggle,
      next: () => k.skip('next'),
      prev: () => k.skip('prev'),
      seek: () => decks[0].seek(v),
      mute() {
        muteAll = !!v;
        speakers.forEach((o) => o.send());
        mo.textContent = muteAll ? 'Muet' : settings.master + ' %';
        push();
      },
    };
    const calm = {
      vol: () => master.set(v),
      undo: () => travel(past, future),
      redo: () => travel(future, past),
      sync,
      act: () => onAct && $('act').onclick(),
      pre: () => presetRun[presetNames()[v]]?.(),
      src() {
        const x = sources()[v];
        if (x) {
          decks[0].sel.value = x.value;
          decks[0].sel.onchange();
        }
      },
    };
    const one = {
      sp() {
        o.s.vol = clamp(v, 0, 100);
      },
      low() {
        o.s.low = clamp(v, -24, 24) / 2;
      },
      mid() {
        o.s.mid = clamp(v, -24, 24) / 2;
      },
      high() {
        o.s.high = clamp(v, -24, 24) / 2;
      },
      delay() {
        o.s.delay = clamp(v, 0, 1000);
      },
      ch() {
        o.s.ch = clamp(v, 0, 3);
      },
      smute() {
        o.mute = !!v;
      },
    };
    const has = (t) => Object.prototype.hasOwnProperty.call(t, m.do);
    if (has(free)) free[m.do]();
    else if (busy) return;
    else if (has(calm)) calm[m.do]();
    else if (o && m.do === 'on') {
      if (o.on !== !!v) o.toggle();
    } else if (o && m.do === 'beep') {
      if (o.on) post({ c: 'beep', uid: o.d.uid });
    } else if (o && has(one)) {
      one[m.do]();
      o.up();
    }
  },
  bat(m) {
    batText = m;
    batteries();
  },
  track(m) {
    decks[0].setTrack(m);
  },
  art(m) {
    const o = decks[0];
    if (o.mode === 'file' || !o.track || o.track.key !== m.key) return;
    m.url ? o.setArt(m.url) : o.noArt();
  },
  deck(m) {
    const o = decks[m.d];
    if (!o) return;
    if (m.mode === 'file' || m.mode === 'none') {
      o.track = null;
      o.setArt(null);
    }
    Object.assign(o, {
      mode: m.mode,
      title: m.title || '',
      dur: m.dur || 0,
      peaks: m.peaks || [],
      pos: 0,
      playing: false,
    });
    o.fill();
    o.show();
    o.draw();
  },
  step(m) {
    say(
      'Écoute de « ' + (syncList[m.i]?.d.name || '') + ' »',
      "Fais silence et laisse l'ordinateur là où tu écoutes.",
    );
  },
  synced(m) {
    if (cur !== null) keep();
    if (m.error) {
      lock(false);
      say('Synchro impossible', m.error, true);
      return;
    }
    if (m.bad >= 0) {
      lock(false);
      say(
        "Je n'entends pas « " + syncList[m.bad].d.name + ' »',
        "Monte son volume ou rapproche l'ordinateur, puis relance la synchro. Tes réglages n'ont pas changé.",
        true,
      );
      return;
    }
    if (only) {
      const [ref, o] = syncList;
      let d = Math.round(ref.s.delay + m.lag[0] - m.lag[1]);
      only = null;
      if (d < 0) {
        active().forEach((x) => {
          if (x !== o) x.s.delay = clamp(x.s.delay - d, 0, 1000);
        });
        d = 0;
      }
      const old = o.s.delay;
      o.s.delay = clamp(d, 0, 1000);
      lock(false);
      speakers.forEach((x) => x.send());
      save();
      push();
      say(
        '« ' + o.d.name + ' » est recalée',
        Math.abs(old - o.s.delay) < 8
          ? "Son retard n'avait presque pas changé."
          : "Décalage corrigé. Tes autres réglages n'ont pas bougé.",
      );
      return;
    }
    const mx = Math.max(...m.lag),
      same = Math.max(...syncList.map((o) => o.s.vol)),
      low = Math.min(...m.level);
    syncList.forEach((o, i) => {
      o.s.auto = o.s.delay = clamp(Math.round(mx - m.lag[i]), 0, 1000);
      if (!o.s.eqd) {
        o.s.vol = clamp(Math.round(same * Math.sqrt(low / m.level[i])), 5, 100);
        o.s.eqd = true;
      }
    });
    lock(false);
    speakers.forEach((o) => o.send());
    save();
    say('Enceintes synchronisées', 'Décalages et volumes réglés. Lance ta musique, puis ajuste à ton goût.');
  },
  error(m) {
    say(m.big, m.small, true);
  },
  tick(m) {
    decks.forEach((o, d) => o.tick(m.p[d], m.pl[d], m.dk[d]));
    mvu.show(m.m);
    speakers.forEach((o, u) => o.level(m.sp[u] || 0));
  },
};
window.on = (n, m) => app[n] && app[n](m);
document.addEventListener('contextmenu', (e) => e.preventDefault());
presets();
post({ c: 'ready' });
