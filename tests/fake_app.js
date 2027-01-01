// Remplace la partie macOS de l'app : reçoit les commandes de l'interface et y répond.
window.sent = [];
window.fake = {
  state: null,
  outputs: [
    { uid: 'emberton', name: 'EMBERTON III', kind: 'bt', on: 0 },
    { uid: 'mac', name: 'Haut-parleurs MacBook Pro', kind: 'interne', on: 0 },
    { uid: 'jbl', name: 'JBL Flip 7', kind: 'bt', on: 0 },
    { uid: 'virtuel', name: 'Sortie virtuelle', kind: 'virtuel', on: 0 },
  ],
  sync: { bad: -1, lag: [150, 312], level: [0.6, 0.3] },
};

const replies = {
  ready: () => on('init', { state: fake.state, outs: fake.outputs, apps: [] }),
  on(m) {
    fake.outputs = fake.outputs.map((o) => (o.uid === m.uid ? { ...o, on: m.on ? 1 : 0 } : o));
    on('outs', { outs: fake.outputs });
  },
  source: (m) => on('deck', { d: m.d, mode: m.app ? 'live' : 'none' }),
  open(m) {
    const peaks = Array.from({ length: 300 }, (_, i) => 0.25 + 0.6 * Math.abs(Math.sin(i * 0.21)));
    on('deck', { d: m.d, mode: 'file', title: 'Mon morceau', dur: 213, peaks });
  },
  sync: () => on('synced', fake.sync),
};

window.webkit = {
  messageHandlers: {
    app: {
      postMessage(m) {
        sent.push(m);
        if (replies[m.c]) setTimeout(() => replies[m.c](m), 5);
      },
    },
  },
};
