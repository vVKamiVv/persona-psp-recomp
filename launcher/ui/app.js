// The launcher page: eight screens over one state from the launcher's Rust side (src/lib.rs).
'use strict';

const T = window.__TAURI__;
// Opened outside the launcher (a browser, for checking the page): sample state, nothing runs.
const preview = !T;
const invoke = preview ? previewInvoke : T.core.invoke;
const listen = preview ? () => {} : T.event.listen;

let state = null;
let screen = 'play';
let sel = 0;
let isoPath = null;
let building = false;
let installing = false;
let installDir = null;  // chosen on the install screen

const $ = (id) => document.getElementById(id);
const el = (tag, cls, text) => {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text != null) e.textContent = text;
  return e;
};

const NAMES = { play: 'PSP recomp', saves: 'Saves', graphics: 'Options', mods: 'Mods', gamebanana: 'GameBanana', controls: 'Controls', achievements: 'Achievements', setup: 'Setup', about: 'About',
  install: 'Install', uninstall: 'Uninstall' };
// the install and uninstall screens stand alone: no tabs, no Esc
const alone = () => screen === 'install' || screen === 'uninstall';

function show(name) {
  screen = name;
  for (const s of document.querySelectorAll('.screen')) s.hidden = s.id !== 'screen-' + name;
  for (const t of document.querySelectorAll('.tab')) t.setAttribute('aria-current', t.dataset.screen === name ? 'page' : 'false');
  $('screen-name').textContent = NAMES[name];
  $('tabs').hidden = alone();
  document.querySelector('.hints').classList.toggle('alone', alone());
  render();
  if (name === 'gamebanana' && !gb.items.length) gbLoad(true);
}

// --- Graphics rows: each maps to one setting (src/home.rs Settings) ---
const ROWS = [
  { key: 'scale', name: 'Resolution scale', hint: 'Times the PSP’s 480×272',
    opts: [['Auto', 0], ['2×', 2], ['4×', 4], ['8×', 8]],
    desc: 'Draws the game at several times the PSP’s 480×272. Auto picks the smallest scale that covers your display.' },
  { key: 'msaa', name: 'Anti-aliasing', hint: 'MSAA, reduced to what your GPU supports',
    opts: [['Off', 1], ['2×', 2], ['4×', 4], ['8×', 8]],
    desc: 'Smooths jagged edges. If your GPU can’t do the level you pick, the nearest one it supports is used.' },
  { key: 'anisotropy', name: 'Anisotropic filtering', hint: 'Sharper floors and walls at a slant',
    opts: [['Off', 1], ['2×', 2], ['4×', 4], ['8×', 8], ['16×', 16]],
    desc: 'Keeps textures seen at a slant sharp, such as dungeon floors and walls toward the horizon. Costs next to nothing.' },
  { key: 'smooth_gradients', name: 'Smooth gradients', hint: 'Leaves out the PSP’s dithering',
    opts: [['Off', false], ['On', true]],
    desc: 'The PSP dithers colours to fake more of them. Turning this on draws smooth gradients instead.' },
  { key: 'inbetween_frames', name: 'In-between frames', hint: 'For displays faster than 60 Hz',
    opts: [['Off', false], ['On', true]],
    desc: 'Draws frames between the game’s own, following its camera in dungeons, so walks and turns look smooth on 120 Hz and 144 Hz displays.' },
  { key: 'psp_timing', name: 'PSP timing', hint: 'Heavy rooms slow down as on the PSP',
    opts: [['Off', false], ['On', true]],
    desc: 'Makes each frame take as long as it would have on the PSP, including slowdown in heavy rooms. Off by default.' },
  { key: 'dungeon_fps', name: 'Dungeon frame rate', hint: 'Sets the walking speed too',
    opts: [['Game’s own', 0], ['20', 20], ['30', 30], ['60', 60]],
    desc: 'The game runs first-person dungeons at about 40 frames a second, unevenly. 30 makes them steady, 20 is the PlayStation original’s pace, and 60 doubles the speed: the game moves a set step each frame, so walking and turning get faster with the frame rate. The idea comes from Quantum_Dog’s Persona 1 FPS mod.' },
  { key: 'encounter_steps', name: 'Dungeon battles', hint: 'Steps before random battles can start',
    opts: [['×½', 50], ['Normal', 100], ['×2', 200], ['×4', 400], ['×6', 600], ['×8', 800]],
    desc: 'In dungeons the game counts 9 to 12 steps before random battles can start, then rolls on each step. This sets that count: ×2 makes it 18 to 24, ×½ makes it 5 or 6. After the count, battles come as often as before. The idea comes from Megaflan’s Persona Encounter Mod.' },
  { key: 'fullscreen', name: 'Fullscreen', hint: 'Borderless; F11 switches in game',
    opts: [['Off', false], ['On', true]],
    desc: 'Starts the game in borderless fullscreen. F11 switches between window and fullscreen while you play.' },
];
const DEFAULTS = { scale: 0, msaa: 1, anisotropy: 1, smooth_gradients: false, inbetween_frames: false, psp_timing: false, encounter_steps: 100, dungeon_fps: 0, fullscreen: false };

const KEYS = [
  ['✕', 'Confirm', 'Z'], ['○', 'Cancel', 'X'], ['□', 'Square', 'A'], ['△', 'Menu', 'S'],
  ['L', 'Left shoulder', 'Q'], ['R', 'Right shoulder', 'W'], ['✚', 'D-pad', 'Arrows'], ['Start', 'Start', 'Enter'],
  ['Select', 'Select', 'Backspace'], ['F11', 'Fullscreen', 'F11'],
];

function saveSettings() {
  invoke('save_settings', { settings: state.settings }).catch(showError);
}

function showError(e) {
  $('error-line').textContent = String(e);
}

function when(secs) {
  return new Date(secs * 1000).toLocaleString(undefined, { month: 'short', day: 'numeric', hour: 'numeric', minute: '2-digit' });
}

function latestSlot() {
  // the system and Suspend files aren't saves a player picks
  const slots = state.slots.filter((s) => /^ULUS10432\d{4}$/.test(s.folder));
  return slots.reduce((a, b) => (!a || b.modified > a.modified ? b : a), null);
}

function render() {
  if (!state) return;
  const s = state.settings;

  // Play
  const last = latestSlot();
  $('last-head').textContent = last ? 'Last save · slot ' + (parseInt(last.folder.slice(-4), 10) + 1) : 'No saves yet';
  $('last-text').textContent = last ? [last.detail[1], last.detail[0], 'Saved ' + when(last.modified)].filter(Boolean).join(' · ')
    : state.set_up ? 'Press Play and start a new game.' : state.mods_changed ? 'EBOOT or disc mods changed: press Build again on the Mods screen.' : state.saved_iso ? 'This launcher version builds the game again: press Build on the Setup screen.' : 'Set the game up first, on the Setup screen.';
  const facts = $('launch-facts');
  facts.replaceChildren();
  const scale = s.scale === 0 ? 'Fits the display' : s.scale + '× · ' + 480 * s.scale + '×' + 272 * s.scale;
  for (const [k, v] of [
    ['Picture', scale + (s.msaa > 1 ? ' · MSAA ' + s.msaa + '×' : '') + (s.anisotropy > 1 ? ' · AF ' + s.anisotropy + '×' : '')],
    ['Motion', s.inbetween_frames ? 'In-between frames on' : 'The game’s own frames'],
    ['Window', s.fullscreen ? 'Fullscreen' : 'Windowed'],
  ]) {
    const row = el('div', 'fact');
    row.append(el('span', 'fact-k', k), el('span', '', v));
    facts.append(row);
  }
  $('play').disabled = !state.set_up;
  $('setup-state').innerHTML = '';
  const dot = el('span', state.set_up ? 'dot-ok' : 'dot-no', '● ');
  $('setup-state').append(dot, state.set_up ? 'Set up' : 'Not set up yet');
  $('build-label').textContent = 'Build ' + state.version;

  // Achievements
  $('ra-form').hidden = !!state.ra_user;
  $('ra-signed-in').hidden = !state.ra_user;
  $('ra-name').textContent = state.ra_user;

  // Saves
  const slots = $('slots');
  const firstSlots = !slots.childElementCount;
  slots.replaceChildren();
  const shown = state.slots.filter((x) => x.detail.length);
  if (!shown.length) slots.append(el('div', 'empty', 'No saves yet. Save at an Agastya Tree in the game.'));
  for (const x of shown) {
    const n = /^ULUS10432\d{4}$/.test(x.folder) ? String(parseInt(x.folder.slice(-4), 10) + 1) : x.folder.endsWith('CNTI') ? 'S' : '·';
    const row = el('div', 'slot' + (firstSlots ? ' rise-in' : '') + (x === last ? ' latest' : ''));
    const main = el('div');
    main.append(el('div', 'slot-place', x.detail[1] || x.title), el('div', 'slot-meta', [x.detail[0], x.detail[2], when(x.modified)].filter(Boolean).join(' · ')));
    row.append(el('div', 'slot-n', n), main, el('span', 'slot-tag', x === last ? 'Latest' : n === 'S' ? 'Suspend' : ''));
    slots.append(row);
  }
  $('ppsspp-path').textContent = s.ppsspp_saves || 'No folder chosen';
  $('import-head').textContent = s.ppsspp_saves ? 'Ready to import' : 'How it works';

  // Graphics
  const gfx = $('gfx');
  const firstGfx = !gfx.childElementCount;  // rows rise in once, not on every click
  gfx.replaceChildren();
  ROWS.forEach((r, i) => {
    const row = el('div', 'row' + (firstGfx ? ' rise2' : '') + (i === sel ? ' sel' : ''));
    const pick = el('button', 'row-pick');
    pick.type = 'button';
    pick.setAttribute('aria-pressed', String(i === sel));
    const names = el('span');
    names.append(el('span', 'row-name', r.name), el('span', 'row-hint', r.hint));
    pick.append(el('span', 'cursor', i === sel ? '▸' : ''), names);
    pick.onclick = () => { sel = i; render(); };
    const chips = el('div', 'chips');
    for (const [label, value] of r.opts) {
      const c = el('button', 'chip', label);
      c.type = 'button';
      c.setAttribute('aria-pressed', String(s[r.key] === value));
      c.onclick = () => { sel = i; s[r.key] = value; saveSettings(); render(); };
      chips.append(c);
    }
    row.append(pick, chips);
    gfx.append(row);
  });
  $('sel-name').textContent = ROWS[sel].name;
  $('sel-desc').textContent = ROWS[sel].desc;
  $('pack-clear').hidden = !s.texture_pack;
  $('pack-path').textContent = s.texture_pack ? 'Texture pack: ' + s.texture_pack : 'No texture pack (PPSSPP packs for this game work unchanged).';

  // Mods
  const mods = $('mods');
  const firstMods = !mods.childElementCount;
  mods.replaceChildren();
  if (!state.mods.length) mods.append(el('div', 'empty', 'No mods yet. Add one from the GameBanana tab, or its .zip or .7z.'));
  $('mods-rebuild').hidden = !state.mods_changed || !state.saved_iso;
  for (const m of state.mods) {
    const row = el('div', 'row' + (firstMods ? ' rise2' : ''));
    const names = el('span');
    names.append(el('span', 'row-name', m.name));
    if (m.build) names.append(el('span', 'row-hint', 'Changes the EBOOT or the disc: built into the game'));
    if (m.patches?.length) {
      // several patches for the same file (a mod's 20, 30 and 60 fps versions): the player picks one
      const pick = el('select', 'patch-pick');
      pick.setAttribute('aria-label', 'Patch of ' + m.name);
      for (const [value, text] of [['', 'Whichever fits'], ...m.patches.map((p) => [p, p])]) {
        const o = el('option', null, text);
        o.value = value;
        pick.append(o);
      }
      // a pick whose file is gone counts as no pick, as in src/mods.rs chosen
      pick.value = m.patches.includes(s.mod_patch[m.name]) ? s.mod_patch[m.name] : '';
      pick.onchange = async () => {
        if (pick.value) s.mod_patch[m.name] = pick.value;
        else delete s.mod_patch[m.name];
        try { await invoke('save_settings', { settings: s }); await refresh(); } catch (e) { showError(e); }
      };
      names.append(pick);
    }
    const label = el('span', 'row-pick');
    label.append(el('span', 'cursor', ''), names);
    const chips = el('div', 'chips');
    // a mod that changes the game's code counts as on only once the player agreed to it (src/mods.rs list)
    const isOn = m.on;
    for (const [text, on] of [['Off', false], ['On', true]]) {
      const c = el('button', 'chip', text);
      c.type = 'button';
      c.setAttribute('aria-pressed', String(isOn === on));
      c.onclick = async () => {
        if (on === isOn) return;
        if (on && m.build && !s.code_mods.includes(m.name) && !preview) {
          const yes = await T.dialog.ask('“' + m.name + '” changes the game’s code: its EBOOT or its disc. It is built into the game and runs on this PC '
            + 'with your account’s rights, so turn it on only if you trust where it came from.', { title: 'A mod that changes the game', kind: 'warning', okLabel: 'Turn on', cancelLabel: 'Keep off' });
          if (!yes) return;
        }
        s.mods_off = s.mods_off.filter((n) => n !== m.name).concat(on ? [] : [m.name]);
        s.code_mods = s.code_mods.filter((n) => n !== m.name).concat(on && m.build ? [m.name] : []);
        try { await invoke('save_settings', { settings: s }); await refresh(); } catch (e) { showError(e); }
      };
      chips.append(c);
    }
    row.append(label, chips);
    mods.append(row);
  }

  // Controls
  const keys = $('keys');
  if (!keys.childElementCount) {
    for (const [psp, what, key] of KEYS) {
      const k = el('div', 'key');
      k.append(el('span', 'key-psp', psp), el('span', 'key-what', what), el('span', 'key-cap', key));
      keys.append(k);
    }
  }

  // Setup
  if (!building) setStep('step-iso', isoPath ? 'done' : '', isoPath ? 'Chosen' : 'Waiting', isoPath || 'Your disc image of Persona (US, ULUS-10432), as an .iso.');
  if (!building) setStep('step-build', state.set_up ? 'done' : '', state.set_up ? 'Built' : 'Waiting');
  setStep('step-ready', state.set_up ? 'done' : '', state.set_up ? 'Ready' : 'Waiting');
  $('build').disabled = building || !isoPath || state.recomplauncher;
  $('iso-pick').disabled = building || state.recomplauncher;

  $('about-version').textContent = 'PSP recomp · build ' + state.version;

  // Install, uninstall, updates
  const p = state.program;
  installDir ??= p.folder;
  $('install-dir').textContent = installDir;
  $('install-pick').disabled = $('install-go').disabled = installing;
  $('uninstall-home').textContent = state.home;
  $('program-row').hidden = !p.updates;
  $('uninstall-open').hidden = !p.installed;
}

function setStep(id, cls, label, detail) {
  const st = $(id);
  st.className = 'step ' + cls;
  st.querySelector('.step-state').textContent = label;
  if (detail != null) st.querySelector('.step-detail').textContent = detail;
}

async function refresh() {
  state = await invoke('state');
  render();
}

async function pickFolder(title) {
  if (preview) return null;
  return T.dialog.open({ directory: true, title });
}

function wire() {
  for (const t of document.querySelectorAll('.tab')) t.onclick = () => show(t.dataset.screen);
  for (const b of document.querySelectorAll('[data-open]')) b.onclick = () => invoke('open_folder', { which: b.dataset.open }).catch(showError);
  for (const b of document.querySelectorAll('[data-link]')) b.onclick = () => !preview && T.opener.openUrl(b.dataset.link);
  if (!preview) {
    const w = T.window.getCurrentWindow();
    $('win-min').onclick = () => w.minimize();
    $('win-close').onclick = () => w.close();
  }
  document.addEventListener('keydown', (e) => {
    if (alone()) return;
    if (e.key === 'Escape') show('play');
    if (e.key === 'Tab' && e.ctrlKey) {
      e.preventDefault();
      const order = [...document.querySelectorAll('.tab')].map((t) => t.dataset.screen);
      show(order[(order.indexOf(screen) + (e.shiftKey ? order.length - 1 : 1)) % order.length]);
    }
  });

  // --- RetroAchievements: the game signs in (src/ra.rs); the password isn't kept here either ---
  $('ra-form').onsubmit = async (e) => {
    e.preventDefault();
    const user = $('ra-user').value.trim(), password = $('ra-pass').value;
    if (!user || !password) { $('ra-error').textContent = 'Enter your RetroAchievements user name and password.'; return; }
    $('ra-sign-in').disabled = true;
    $('ra-error').textContent = 'Signing in…';
    try {
      await invoke('ra_sign_in', { user, password });
      $('ra-pass').value = '';
      $('ra-error').textContent = '';
      await refresh();
    } catch (err) {
      $('ra-error').textContent = String(err);
    } finally {
      $('ra-sign-in').disabled = false;
    }
  };
  $('ra-sign-out').onclick = async () => {
    try { await invoke('ra_sign_out'); await refresh(); } catch (err) { showError(err); }
  };

  // --- install, uninstall, updates ---
  $('install-pick').onclick = async () => {
    const dir = await pickFolder('Where to install Persona');
    if (!dir) return;
    installDir = dir;
    render();
  };
  $('install-go').onclick = async () => {
    installing = true;
    $('step-install').querySelector('.bar').hidden = false;
    setStep('step-install', 'active', '0%');
    render();
    try {
      // the installed copy starts and this Setup closes
      await invoke('install_program', { folder: installDir, menu: $('opt-menu').checked, desktop: $('opt-desktop').checked });
    } catch (e) {
      installing = false;
      $('step-install').querySelector('.bar').hidden = true;
      setStep('step-install', 'bad', 'Problem', String(e));
      render();
    }
  };
  listen('install-progress', (ev) => {
    const { label, fraction } = ev.payload;
    setStep('step-install', 'active', Math.round(fraction * 100) + '%', label);
    $('step-install').querySelector('.bar-fill').style.width = (fraction * 100).toFixed(1) + '%';
  });
  $('uninstall-open').onclick = () => show('uninstall');
  $('uninstall-cancel').onclick = () => show('about');
  $('uninstall-go').onclick = () => {
    $('uninstall-go').disabled = true;
    invoke('uninstall_program').catch((e) => { $('uninstall-go').disabled = false; showError(e); });
  };
  $('update-chip').onclick = () => show('about');
  $('update-check').onclick = () => checkUpdate(true);
  $('update-go').onclick = async () => {
    $('update-go').disabled = $('update-check').disabled = true;
    say('Downloading the update…');
    try {
      await invoke('install_update');   // the new Setup takes over and this launcher closes
    } catch (e) {
      $('update-go').disabled = $('update-check').disabled = false;
      say('Could not update: ' + e);
    }
  };
  listen('update-progress', (ev) => say('Downloading the update… ' + Math.round(ev.payload.fraction * 100) + '%'));

  $('play').onclick = async () => {
    $('launching').hidden = false;
    try {
      await invoke('play_game');
      $('launching-title').textContent = 'Playing Persona';
    } catch (e) {
      $('launching').hidden = true;
      showError(e);
    }
  };
  listen('game-exit', (ev) => {
    $('launching').hidden = true;
    $('launching-title').textContent = 'Starting Persona';
    if (ev.payload && ev.payload !== 0) showError('The game ended with code ' + ev.payload + '. Its log is in the logs folder (About).');
    refresh();
  });

  $('ppsspp-pick').onclick = async () => {
    const dir = await pickFolder('PPSSPP’s memory stick or its PSP/SAVEDATA folder');
    if (!dir) return;
    state.settings.ppsspp_saves = dir;
    saveSettings();
    render();
  };
  $('pack-pick').onclick = async () => {
    const dir = await pickFolder('A PPSSPP texture pack for Persona (the folder with textures.ini)');
    if (!dir) return;
    state.settings.texture_pack = dir;
    saveSettings();
    render();
  };
  $('pack-clear').onclick = () => {
    state.settings.texture_pack = '';
    saveSettings();
    render();
  };
  $('gfx-reset').onclick = () => {
    Object.assign(state.settings, DEFAULTS);
    saveSettings();
    render();
  };

  const addMod = async (path) => {
    if (!path) return;
    try { await invoke('add_mod', { path }); await refresh(); } catch (e) { showError(e); }
  };
  $('mod-add').onclick = async () => !preview && addMod(await T.dialog.open({ title: 'A mod for Persona', filters: [{ name: 'Mod', extensions: ['zip', '7z'] }] }));
  $('mod-add-folder').onclick = async () => addMod(await pickFolder('A mod’s folder'));
  $('mod-browse').onclick = () => show('gamebanana');
  $('mod-rebuild').onclick = () => {
    isoPath ??= state.saved_iso;
    show('setup');
    $('build').click();
  };
  for (const c of $('gb-sort').children) {
    c.onclick = () => {
      gb.sort = c.dataset.sort;
      for (const o of $('gb-sort').children) o.setAttribute('aria-pressed', String(o === c));
      gbLoad(true);
    };
  }
  $('gb-more').onclick = () => gbLoad(false);
  $('gb-page').onclick = () => !preview && gb.detail && T.opener.openUrl(gb.detail.page);
  listen('mod-progress', (ev) => {
    $('gb-bar').hidden = false;
    $('gb-bar').querySelector('.bar-fill').style.width = (ev.payload.fraction * 100).toFixed(1) + '%';
    gbStatus('Downloading… ' + Math.round(ev.payload.fraction * 100) + '%');
  });
  $('iso-pick').onclick = async () => {
    if (preview) return;
    const f = await T.dialog.open({ title: 'Your disc image of Persona', filters: [{ name: 'Disc image', extensions: ['iso'] }] });
    if (f) { isoPath = f; render(); }
  };
  $('build').onclick = () => {
    building = true;
    setStep('step-iso', 'done', 'Chosen', isoPath);
    setStep('step-build', 'active', '0%');
    $('step-build').querySelector('.bar').hidden = false;
    render();
    invoke('start_setup', { iso: isoPath, eboot: null }).catch(showError);
  };
  listen('setup-progress', (ev) => {
    const { label, fraction } = ev.payload;
    setStep('step-build', 'active', Math.round(fraction * 100) + '%', label);
    $('step-build').querySelector('.bar-fill').style.width = (fraction * 100).toFixed(1) + '%';
  });
  listen('setup-done', async (ev) => {
    building = false;
    $('step-build').querySelector('.bar').hidden = true;
    const { error, input } = ev.payload;
    await refresh();
    if (error) {
      setStep(input === 'iso' ? 'step-iso' : 'step-build', 'bad', 'Problem', error);
    } else {
      show('play');
    }
  });
}

// --- GameBanana (src/gamebanana.rs, src/hosts.rs): Persona's mods, one entry's files, downloads ---
const gb = { sort: 'new', page: 0, more: false, items: [], pick: null, detail: null, busy: false, watch: 0 };

async function gbLoad(reset) {
  if (reset) Object.assign(gb, { page: 0, items: [], more: false });
  try {
    const f = await invoke('gb_feed', { page: gb.page + 1, sort: gb.sort });
    gb.page += 1;
    gb.items.push(...f.items);
    gb.more = f.more;
  } catch (e) {
    showError(e);
  }
  gbList();
}

function gbList() {
  const list = $('gb-list');
  list.replaceChildren();
  if (!gb.items.length) list.append(el('div', 'empty', 'Loading Persona’s mods from GameBanana…'));
  for (const it of gb.items) {
    const row = el('div', 'row' + (gb.pick === it ? ' sel' : ''));
    const pick = el('button', 'row-pick');
    pick.type = 'button';
    if (it.thumb) {
      const img = el('img', 'gb-thumb');
      img.src = it.thumb;
      img.alt = '';
      img.loading = 'lazy';
      pick.append(img);
    }
    const names = el('span');
    names.append(el('span', 'row-name', it.name), el('span', 'row-hint', [it.category, it.author, it.model === 'Wip' ? 'work in progress' : ''].filter(Boolean).join(' · ')));
    pick.append(names);
    pick.onclick = () => gbPick(it);
    row.append(pick);
    list.append(row);
  }
  $('gb-more').hidden = !gb.more;
}

async function gbPick(it) {
  gb.pick = it;
  gb.detail = null;
  clearInterval(gb.watch);
  gbList();
  $('gb-pick').hidden = true;
  $('gb-detail').hidden = false;
  $('gb-name').textContent = it.name;
  $('gb-by').textContent = 'Loading…';
  $('gb-text').textContent = '';
  $('gb-license').textContent = '';
  $('gb-files').replaceChildren();
  $('gb-add').hidden = true;
  gbStatus('');
  try {
    const d = await invoke('gb_details', { model: it.model, id: it.id });
    if (gb.pick !== it) return;
    gb.detail = d;
  } catch (e) {
    gbStatus(String(e));
    return;
  }
  gbDetail();
}

const mb = (n) => (n / 1048576).toFixed(n < 10485760 ? 1 : 0) + ' MB';

function gbDetail() {
  const d = gb.detail;
  $('gb-name').textContent = d.name;
  $('gb-by').textContent = 'By ' + d.author;
  $('gb-text').textContent = d.text;
  $('gb-license').textContent = d.license ? 'Licence: ' + d.license : '';
  const files = $('gb-files');
  files.replaceChildren();
  const add = (name, hint, label, go) => {
    const row = el('div', 'row');
    const names = el('span', 'row-pick');
    const text = el('span');
    text.append(el('span', 'row-name', name), el('span', 'row-hint', hint));
    names.append(text);
    const b = el('button', 'chip', label);
    b.type = 'button';
    b.disabled = gb.busy;
    b.onclick = go;
    row.append(names, b);
    files.append(row);
  };
  const args = { model: gb.pick.model, id: gb.pick.id };
  for (const f of d.files) {
    const hint = [mb(f.size), f.version, f.archived ? 'an older file' : '', f.clean ? '' : 'not virus-checked by GameBanana', f.note].filter(Boolean).join(' · ');
    add(f.name, hint, 'Install', () => gbInstall('gb_install', { ...args, file: f.id }));
  }
  for (const s of d.sources) add(s.label || 'Download', s.host, 'Install', () => gbInstall('gb_install_link', { ...args, index: s.index }, s.host));
  if (!d.files.length && !d.sources.length) files.append(el('div', 'empty', 'Nothing here to install: see its page.'));
}

function gbStatus(text) {
  $('gb-status').hidden = !text;
  $('gb-status').textContent = text;
}

async function gbInstall(cmd, args, host) {
  gb.busy = true;
  gbDetail();
  gbStatus('Starting the download…');
  try {
    const name = await invoke(cmd, args);
    gbStatus('Added “' + name + '” to Mods.');
    await refresh();
  } catch (e) {
    if (e && e.browser) gbBrowser(args, e.message, host);
    else gbStatus(String(e && e.message ? e.message : e));
  } finally {
    gb.busy = false;
    $('gb-bar').hidden = true;
    if (gb.detail) gbDetail();
  }
}

// Drive or MEGA refused: the link opens in the player's browser, and the file it saves in Downloads is offered here.
function gbBrowser(args, message, host) {
  const since = Date.now();
  const name = gb.detail.name;
  invoke('gb_open_link', args).catch(showError);
  gbStatus(message + ' The link opened in your browser: download it there from ' + host + ', and it shows up here.');
  clearInterval(gb.watch);
  gb.watch = setInterval(async () => {
    const path = await invoke('latest_download', { since }).catch(() => null);
    if (!path) return;
    clearInterval(gb.watch);
    const file = path.split(/[\\/]/).pop();
    $('gb-add').hidden = false;
    $('gb-add').textContent = 'Add ' + file;
    $('gb-add').onclick = async () => {
      $('gb-add').hidden = true;
      try {
        const added = await invoke('add_mod', { path, name });
        gbStatus('Added “' + added + '” to Mods.');
        await refresh();
      } catch (e) {
        gbStatus(String(e));
      }
    };
  }, 2000);
}

function say(text) {
  $('update-msg').hidden = !text;
  $('update-msg').textContent = text;
}

// Only a self-updating copy checks: the installed one on Windows, the AppImage, the macOS app.
async function checkUpdate(manual) {
  if (!state.program.updates) return;
  if (manual) say('Checking…');
  try {
    const u = await invoke('check_update');
    $('update-go').hidden = !u;
    $('update-chip').hidden = !u;
    if (u) {
      $('update-chip').textContent = 'Update ' + u.version;
      $('update-go').textContent = 'Update to ' + u.version;
      say('Version ' + u.version + ' is available.' + (u.notes ? '\n' + u.notes : ''));
    } else if (manual) {
      say('You have the latest version.');
    }
  } catch (e) {
    if (manual) say('Could not check for updates: ' + e);
  }
}

// --- preview stand-in ---
function previewInvoke(cmd) {
  if (cmd === 'state') {
    return Promise.resolve({
      set_up: true, version: '0.1.1', home: '(preview)', recomplauncher: false,
      program: { setup: location.hash === '#install', installed: true, updates: true, folder: 'C:\\Users\\you\\AppData\\Local\\Programs\\Persona PSP Recomp',
        uninstall: location.hash === '#uninstall', update_error: null },
      settings: { ...DEFAULTS, texture_pack: '', ppsspp_saves: '', mods_off: ['PSX echo'], code_mods: ['FPS'], mod_patch: {} },
      ra_user: location.hash === '#ra' ? 'Player' : '',
      mods: [{ name: 'HD UI', on: true }, { name: 'Mr Mew', on: true }, { name: 'PSX echo', on: false }, { name: 'Music Restoration', on: true, build: true },
        { name: 'FPS', on: true, build: true, patches: ['US/PSP/original_to_20FPS.xdelta', 'US/PSP/original_to_30FPS.xdelta', 'US/PSP/original_to_60FPS.xdelta'] }],
      mods_changed: false, saved_iso: null,
      slots: [
        { folder: 'ULUS104320000', title: 'Game data', detail: ['A A Lv5', 'St. Hermelin 1F', '0:00 BEGINNER'], modified: 1765200000 },
        { folder: 'ULUS104320001', title: 'Game data', detail: ['A A Lv9', 'SEBEC B1', '6:41 BEGINNER'], modified: 1765290000 },
        { folder: 'ULUS10432CNTI', title: 'Game data', detail: ['A A Lv9', 'Infirmary', '6:55 BEGINNER'], modified: 1765295000 },
      ],
    });
  }
  if (cmd === 'gb_feed') {
    return Promise.resolve({ more: true, total: 83, items: [
      { id: 1, model: 'Mod', name: 'PS1-Style UI Textures', category: 'Textures', author: 'veegsredds', version: '1.4', likes: 0, modified: 0, thumb: '' },
      { id: 2, model: 'Wip', name: 'Persona Music Restoration', category: 'BGM', author: 'Someone', version: '', likes: 0, modified: 0, thumb: '' },
      { id: 3, model: 'Mod', name: 'Weaksona: All Personas 3x Weak to Everything', category: 'Modded Eboot’s', author: 'Someone', version: '', likes: 0, modified: 0, thumb: '' },
    ] });
  }
  if (cmd === 'gb_details') {
    return Promise.resolve({ name: 'Persona Music Restoration', author: 'Someone', license: 'CC BY-NC-ND 4.0', page: '',
      text: 'Restores the PS1 soundtrack.\n\n• USA and Japan\n• Works with the encounter mod', images: [],
      files: [{ id: 9, name: 'persona_music_restoration_v15.zip', size: 187482843, note: '', version: '1.5', archived: true, clean: true }],
      sources: [{ index: 0, host: 'Google Drive', label: 'USA Version 2.3++ newest version' }, { index: 2, host: 'MEGA', label: 'Version 1.5 (Legacy)' }] });
  }
  return Promise.resolve();
}

wire();
show('play');
refresh().then(() => {
  const p = state.program;
  // after an update the game is built again, from the copy of the disc image the last setup kept
  isoPath ??= state.saved_iso;
  if (p.setup) show('install');
  else if (p.uninstall) show('uninstall');
  else if (!state.set_up) show('setup');
  if (p.update_error) showError('The update could not finish: ' + p.update_error);
  checkUpdate(false);
}).catch(showError);
