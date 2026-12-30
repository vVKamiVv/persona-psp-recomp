// The launcher page: its screens over one state from the launcher's Rust side (src/lib.rs).
'use strict';

const T = window.__TAURI__;
// Opened outside the launcher (a browser, for checking the page): sample state, nothing runs.
const preview = !T;
const invoke = preview ? previewInvoke : T.core.invoke;
const listen = preview ? () => {} : T.event.listen;

let state = null;
let screen = 'play';
const sel = { gfx: 0, snd: 0 };  // the picked row of the Options and Sound screens
let isoPath = null;
let building = false;
let playing = false;    // from Play until game-exit: one game at a time, and no build under it
let setupError = null;  // the last build's problem ({ input, error }), shown until the next pick or build
let saving = false;     // a mod order change on its way: the next waits for it
let installing = false;
let installDir = null;  // chosen on the install screen

const $ = (id) => document.getElementById(id);
const el = (tag, cls, text) => {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text != null) e.textContent = text;
  return e;
};

const NAMES = { play: 'PSP recomp', saves: 'Saves', graphics: 'Options', sound: 'Sound', mods: 'Mods', gamebanana: 'GameBanana', controls: 'Controls', achievements: 'Achievements', setup: 'Setup', about: 'About',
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

// --- Options rows: each maps to one setting (src/home.rs Settings) ---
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
// --- Sound rows: a row without opts is a volume in percent ---
const SOUND_ROWS = [
  { key: 'master_volume', name: 'Overall volume', hint: 'Everything the game plays',
    desc: 'Turns all of the game’s sound up or down together. 100% is the volume the game has on its own.' },
  { key: 'music_volume', name: 'Music', hint: 'Background music',
    desc: 'The volume of the background music. The music inside movies follows the Movies volume.' },
  { key: 'effects_volume', name: 'Sound effects', hint: 'Menus, steps and battles',
    desc: 'The volume of menu sounds, footsteps, attacks and the game’s other effects.' },
  { key: 'movie_volume', name: 'Movies', hint: 'Everything heard in them',
    desc: 'The volume of the animated movies, with everything heard in them.' },
  { key: 'effects_echo', name: 'Echo on effects', hint: 'The game adds it to many effects',
    opts: [['Off', false], ['On', true]],
    desc: 'The game puts an echo on many of its sound effects, as on the PSP. Turn it off to hear them without it.' },
  { key: 'large_sound_buffer', name: 'Sound buffer', hint: 'Larger if the sound crackles',
    opts: [['Normal', false], ['Larger', true]],
    desc: 'Larger keeps more sound ready, which helps against gaps and crackling when the PC is busy, such as while recording. Everything is then heard about a tenth of a second later.' },
];
const DEFAULTS = { scale: 0, msaa: 1, anisotropy: 1, smooth_gradients: false, inbetween_frames: false, psp_timing: false, encounter_steps: 100, dungeon_fps: 0, fullscreen: false,
  master_volume: 100, music_volume: 100, effects_volume: 100, movie_volume: 100, effects_echo: true, large_sound_buffer: false };

// A screen's setting rows into #<id>; the picked one is explained in #<id>-name and #<id>-desc. Picking marks the
// row in place, so the slider or button in use keeps the focus.
function renderRows(id, rows) {
  const s = state.settings, box = $(id);
  const first = !box.childElementCount;  // rows rise in once, not on every click
  box.replaceChildren();
  const mark = (picked) => {
    sel[id] = picked;
    [...box.children].forEach((row, i) => {
      row.classList.toggle('sel', i === picked);
      row.querySelector('.row-pick').setAttribute('aria-pressed', String(i === picked));
      row.querySelector('.cursor').textContent = i === picked ? '▸' : '';
    });
    $(id + '-name').textContent = rows[picked].name;
    $(id + '-desc').textContent = rows[picked].desc;
  };
  rows.forEach((r, i) => {
    const row = el('div', 'row' + (first ? ' rise2' : ''));
    const pick = el('button', 'row-pick');
    pick.type = 'button';
    const names = el('span');
    names.append(el('span', 'row-name', r.name), el('span', 'row-hint', r.hint));
    pick.append(el('span', 'cursor'), names);
    pick.onclick = () => mark(i);
    const chips = el('div', 'chips');
    for (const [label, value] of r.opts ?? []) {
      const c = el('button', 'chip', label);
      c.type = 'button';
      c.setAttribute('aria-pressed', String(s[r.key] === value));
      c.onclick = () => { sel[id] = i; s[r.key] = value; saveSettings(); render(); };
      chips.append(c);
    }
    if (!r.opts) {
      const v = el('input', 'volume'), shown = el('span', 'volume-value');
      Object.assign(v, { type: 'range', min: 0, max: 100, step: 5, value: s[r.key] });
      v.setAttribute('aria-label', r.name);
      shown.setAttribute('aria-hidden', 'true');  // the slider says it
      v.oninput = () => { shown.textContent = v.value + '%'; v.setAttribute('aria-valuetext', v.value + '%'); };
      v.oninput();
      v.onchange = () => { s[r.key] = Number(v.value); saveSettings(); mark(i); };
      chips.append(v, shown);
    }
    row.append(pick, chips);
    box.append(row);
  });
  mark(sel[id]);
}

function restoreDefaults(rows) {
  for (const r of rows) state.settings[r.key] = DEFAULTS[r.key];
  saveSettings();
  render();
}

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
  $('play').disabled = !state.set_up || building || playing;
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

  // Options and Sound
  renderRows('gfx', ROWS);
  renderRows('snd', SOUND_ROWS);
  $('pack-clear').hidden = !s.texture_pack;
  $('pack-path').textContent = s.texture_pack ? 'Texture pack: ' + s.texture_pack : 'No texture pack (PPSSPP packs for this game work unchanged).';

  // Mods
  const mods = $('mods');
  const firstMods = !mods.childElementCount;
  mods.replaceChildren();
  if (!state.mods.length) mods.append(el('div', 'empty', 'No mods yet. Add one from the GameBanana tab, or its .zip or .7z.'));
  $('mods-rebuild').hidden = !state.mods_changed || !state.saved_iso;
  // EBOOT mods the game was built with that change the same code (src/setup.rs merge): the higher one kept it
  const clashes = state.mod_conflicts ?? [];
  $('mods-conflicts').hidden = !clashes.length;
  $('mods-conflicts-text').textContent = clashes.map(([w, l]) => '“' + w + '” and “' + l + '” change the same part of the game’s code. “' + w
    + '”, higher in the list, keeps it, and that part of “' + l + '” is left out, so “' + l + '” may not work fully. To swap them, move “' + l
    + '” above “' + w + '” and press Build again.').join('\n\n') + (clashes.length && state.mods_changed ? '\n\n(From the last build: build again to check your changes.)' : '');
  const saveMods = async () => {
    try { await invoke('save_settings', { settings: s }); await refresh(); } catch (e) { showError(e); }
  };
  state.mods.forEach((m, i) => {
    const row = el('div', 'row mod-row' + (firstMods ? ' rise2' : ''));
    // the order the game reads them in: the higher wins a file (src/mods.rs ordered)
    const order = el('div', 'mod-order');
    for (const [text, to, what] of [['▲', i - 1, 'Up'], ['▼', i + 1, 'Down']]) {
      const b = el('button', 'icon-btn', text);
      b.type = 'button';
      b.setAttribute('aria-label', 'Move ' + m.name + ' ' + what.toLowerCase());
      b.disabled = to < 0 || to >= state.mods.length;
      b.title = 'Move ' + what.toLowerCase();
      b.dataset.move = m.name + '\n' + what;
      b.onclick = async () => {
        // two quick clicks: the second would start from the order before the first was saved
        if (saving) return;
        saving = true;
        const names = state.mods.map((x) => x.name);
        [names[i], names[to]] = [names[to], names[i]];
        s.mod_order = names;
        try { await saveMods(); } finally { saving = false; }
        // the rows are drawn again: the keyboard stays on the mod that moved
        const again = [...document.querySelectorAll('[data-move]')].find((x) => x.dataset.move === b.dataset.move);
        (again && !again.disabled ? again : again?.parentElement.querySelector('button:not(:disabled)'))?.focus();
      };
      order.append(b);
    }
    const names = el('span');
    names.append(el('span', 'row-name', m.name));
    const o = m.origin;
    const facts = [m.kind + (m.build ? ', built into the game' : ''), o ? 'GameBanana: ' + o.page : '', o?.version ? 'version ' + o.version : ''];
    names.append(el('span', 'row-hint', facts.filter(Boolean).join(' · ')));
    // the loser may be the disc mods' EBOOT, named "A + B"
    for (const [w, l] of clashes.filter(([, l]) => l === m.name || l.split(' + ').includes(m.name))) {
      names.append(el('span', 'row-hint warn', 'Part of it is left out: it clashes with “' + w + '”, higher in the list'));
    }
    if (o?.note) {
      const note = el('span', 'row-note', o.note);
      note.title = o.note;
      names.append(note);
    }
    if (m.patches?.length) {
      // several patches for the same file (a mod's 20, 30 and 60 fps versions): the player picks one
      const pick = el('select', 'patch-pick');
      pick.setAttribute('aria-label', 'Patch of ' + m.name);
      for (const [value, text] of [['', 'Whichever fits'], ...m.patches.map((p) => [p, patchLabel(p, m.patches)])]) {
        const o = el('option', null, text);
        o.value = value;
        pick.append(o);
      }
      // a pick whose file is gone counts as no pick, as in src/mods.rs chosen
      pick.value = m.patches.includes(s.mod_patch[m.name]) ? s.mod_patch[m.name] : '';
      pick.title = pick.value;
      pick.onchange = () => {
        if (pick.value) s.mod_patch[m.name] = pick.value;
        else delete s.mod_patch[m.name];
        saveMods();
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
        // through its own command: the agreement to a code mod is never written from the page's copy of the settings
        try { await invoke('set_mod_on', { name: m.name, on }); await refresh(); } catch (e) { showError(e); }
      };
      chips.append(c);
    }
    const del = el('button', 'icon-btn del', '');
    del.type = 'button';
    del.title = 'Delete';
    del.setAttribute('aria-label', 'Delete ' + m.name);
    del.innerHTML = '<svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true"><path d="M3 4.5h10M6.5 4.5V3h3v1.5M4.5 4.5l.7 9h5.6l.7-9M7 7v4.5M9 7v4.5" fill="none" stroke="currentColor" stroke-width="1.3"/></svg>';
    del.onclick = async () => {
      const yes = preview || await T.dialog.ask('Delete “' + m.name + '”? Its folder is removed from the mods folder for good: this can’t be undone.',
        { title: 'Delete a mod', kind: 'warning', okLabel: 'Delete', cancelLabel: 'Keep' });
      if (!yes) return;
      try { await invoke('delete_mod', { name: m.name }); await refresh(); } catch (e) { showError(e); }
    };
    row.append(order, label, chips, del);
    mods.append(row);
  });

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
  if (!building && setupError) setStep(setupError.input === 'iso' ? 'step-iso' : 'step-build', 'bad', 'Problem', setupError.error);
  setStep('step-ready', state.set_up ? 'done' : '', state.set_up ? 'Ready' : 'Waiting');
  $('build').disabled = building || playing || !isoPath || state.recomplauncher;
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

// A patch's name in the picker: its file's, without the extension; with its folders when two share a name.
function patchLabel(path, all) {
  const name = (p) => p.split('/').pop().replace(/\.(xdelta|vcdiff)$/i, '');
  return all.filter((p) => name(p) === name(path)).length > 1 ? path.replace(/\.(xdelta|vcdiff)$/i, '') : name(path);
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

// a message from before stays only until the next action
const clearError = () => { $('error-line').textContent = ''; };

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
    $('win-max').onclick = () => w.toggleMaximize();
    $('win-close').onclick = () => w.close();
    // the button shows "restore" while the window is maximised, however it got so (a double click on the bar)
    const maxIcon = async () => {
      const max = await w.isMaximized();
      $('max-one').toggleAttribute('hidden', max);
      $('max-two').toggleAttribute('hidden', !max);
      $('win-max').setAttribute('aria-label', max ? 'Restore' : 'Maximise');
    };
    w.onResized(maxIcon);
    maxIcon();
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
      await invoke('install_update');   // Windows: the new Setup takes over; Linux and macOS: replaced in place, then restarted
    } catch (e) {
      $('update-go').disabled = $('update-check').disabled = false;
      say('Could not update: ' + e);
    }
  };
  listen('update-progress', (ev) => say('Downloading the update… ' + Math.round(ev.payload.fraction * 100) + '%'));

  $('play').onclick = async () => {
    if (playing) return;
    playing = true;
    clearError();
    $('play').disabled = true;
    $('launching').hidden = false;
    try {
      await invoke('play_game');
      $('launching-title').textContent = 'Playing Persona';
      // starting may change the settings (a PPSSPP import done): the page's copy must not write the old ones back
      await refresh();
    } catch (e) {
      playing = false;
      $('launching').hidden = true;
      showError(e);
      render();
    }
  };
  listen('game-exit', (ev) => {
    playing = false;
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
  $('gfx-reset').onclick = () => restoreDefaults(ROWS);
  $('snd-reset').onclick = () => restoreDefaults(SOUND_ROWS);

  const addMod = async (path, replace = false) => {
    if (!path) return;
    try {
      await invoke('add_mod', { path, replace });
      await refresh();
    } catch (e) {
      // a mod of that name is there: replace it (an update) only if the player says so, never a copy beside it
      if (!e?.exists) { showError(e?.message ?? e); return; }
      const yes = await T.dialog.ask('A mod named “' + e.message + '” is already in the mods folder. Replace it with this one?',
        { title: 'Replace a mod', kind: 'warning', okLabel: 'Replace', cancelLabel: 'Keep the old one' });
      if (yes) addMod(path, true);
    }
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
  $('gb-search').oninput = () => gbList();
  $('gb-page').onclick = () => !preview && gb.detail && T.opener.openUrl(gb.detail.page);
  listen('mod-progress', (ev) => {
    $('gb-bar').hidden = false;
    $('gb-bar').querySelector('.bar-fill').style.width = (ev.payload.fraction * 100).toFixed(1) + '%';
    gbStatus('Downloading… ' + Math.round(ev.payload.fraction * 100) + '%');
  });
  $('iso-pick').onclick = async () => {
    if (preview) return;
    const f = await T.dialog.open({ title: 'Your disc image of Persona', filters: [{ name: 'Disc image', extensions: ['iso'] }] });
    if (f) { isoPath = f; setupError = null; render(); }
  };
  $('build').onclick = () => {
    if (playing) return;
    building = true;
    setupError = null;
    clearError();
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
    setupError = error ? { error, input } : null;
    await refresh();
    if (!error) {
      show('play');
    }
  });
}

// --- GameBanana (src/gamebanana.rs, src/hosts.rs): Persona's mods, one entry's files, downloads ---
const gb = { sort: 'new', cat: '', items: [], pick: null, detail: null, busy: false, watch: 0, loading: false, load: 0 };

// Every page of the feed at once: Persona has under a hundred entries, so search and categories see them all.
// shortcut: up to 20 pages (about 300 entries); page through instead if the game's section grows past that.
async function gbLoad() {
  // a new load (another sort) leaves the one before it: its pages are dropped as they come
  const load = ++gb.load;
  gb.loading = true;
  gb.items = [];
  gbList();
  try {
    for (let page = 1; page <= 20; page++) {
      const f = await invoke('gb_feed', { page, sort: gb.sort });
      if (load !== gb.load) return;
      gb.items.push(...f.items);
      gbList();
      if (!f.more) break;
    }
  } catch (e) {
    if (load === gb.load) showError(e);
  } finally {
    if (load === gb.load) {
      gb.loading = false;
      gbList();
    }
  }
}

// The mod an entry's file (`file`) or link (`key`) was installed as, from its persona-mod.json (src/mods.rs Origin).
// A link is told apart by its address's key (src/gamebanana.rs link_key), not its place in the entry's list.
const gbInstalled = (model, id, file, key) => state?.mods.find((m) => m.origin && m.origin.model === model && m.origin.id === id
  && (file === undefined || (file === null ? m.origin.key === key : m.origin.file === file)));

function gbList() {
  // categories as GameBanana names them, from what is loaded
  const cats = $('gb-cats');
  const names = [...new Set(gb.items.map((it) => it.category).filter(Boolean))].sort();
  if (gb.cat && !names.includes(gb.cat)) gb.cat = '';
  cats.replaceChildren();
  for (const c of ['', ...names]) {
    const b = el('button', 'chip', c || 'All');
    b.type = 'button';
    b.setAttribute('aria-pressed', String(gb.cat === c));
    b.onclick = () => { gb.cat = c; gbList(); };
    cats.append(b);
  }
  const q = $('gb-search').value.trim().toLowerCase();
  const shown = gb.items.filter((it) => (!gb.cat || it.category === gb.cat)
    && (!q || [it.name, it.author, it.category].some((t) => t.toLowerCase().includes(q))));
  const list = $('gb-list');
  list.replaceChildren();
  if (!shown.length) {
    list.append(el('div', 'empty', gb.loading ? 'Loading Persona’s mods from GameBanana…' : gb.items.length ? 'No mod matches.' : 'GameBanana didn’t answer. Try New or Popular again.'));
  }
  for (const it of shown) {
    const card = el('button', 'gb-card' + (gb.pick === it ? ' sel' : ''));
    card.type = 'button';
    card.setAttribute('aria-pressed', String(gb.pick === it));
    const art = el('span', 'gb-art');
    if (it.thumb) {
      const img = el('img');
      img.src = it.thumb;
      img.alt = '';
      img.loading = 'lazy';
      art.append(img);
    } else {
      art.append(el('span', 'gb-letter', (it.name.trim()[0] || '?').toUpperCase()));
    }
    if (gbInstalled(it.model, it.id)) art.append(el('span', 'gb-badge', 'Installed'));
    const body = el('span', 'gb-body');
    body.append(el('span', 'gb-name', it.name), el('span', 'row-hint', [it.category, it.author, it.model === 'Wip' ? 'work in progress' : ''].filter(Boolean).join(' · ')));
    card.append(art, body);
    card.onclick = () => gbPick(it);
    list.append(card);
  }
}

async function gbPick(it) {
  gb.pick = it;
  gb.detail = null;
  clearInterval(gb.watch);
  gbList();
  $('gb-pick').hidden = true;
  $('gb-detail').hidden = false;
  $('gb-side').scrollTop = 0;
  $('gb-name').textContent = it.name;
  $('gb-by').textContent = 'Loading…';
  $('gb-text').textContent = '';
  $('gb-text').hidden = true;
  $('gb-license').textContent = '';
  $('gb-shots').replaceChildren();
  $('gb-files').replaceChildren();
  $('gb-add').hidden = true;
  gbStatus('');
  try {
    const d = await invoke('gb_details', { model: it.model, id: it.id });
    if (gb.pick !== it) return;
    gb.detail = d;
  } catch (e) {
    if (gb.pick === it) gbStatus(String(e));
    return;
  }
  gbDetail();
}

const size = (n) => n < 1048576 ? Math.max(1, Math.round(n / 1024)) + ' KB' : (n / 1048576).toFixed(n < 10485760 ? 1 : 0) + ' MB';

function gbDetail() {
  const d = gb.detail;
  $('gb-name').textContent = d.name;
  $('gb-by').textContent = 'By ' + d.author;
  $('gb-text').textContent = d.text;
  $('gb-text').hidden = !d.text;
  $('gb-license').textContent = d.license ? 'Licence: ' + d.license : '';
  // its pictures: the first large, the others to click into its place
  const shots = $('gb-shots');
  if (!shots.childElementCount && d.images.length) {
    const big = el('img', 'gb-shot');
    big.src = d.images[0];
    big.alt = '';
    shots.append(big);
    if (d.images.length > 1) {
      const strip = el('div', 'gb-strip');
      for (const [k, u] of d.images.entries()) {
        const b = el('button', 'gb-mini');
        b.type = 'button';
        b.setAttribute('aria-label', 'Picture ' + (k + 1) + ' of ' + d.images.length);
        const img = el('img');
        img.src = u;
        img.alt = '';
        b.append(img);
        b.onclick = () => { big.src = u; };
        strip.append(b);
      }
      shots.append(strip);
    }
  }
  const files = $('gb-files');
  files.replaceChildren();
  const args = { model: gb.pick.model, id: gb.pick.id };
  const row = (name, hint, mod, go) => {
    const r = el('div', 'row gb-file');
    const names = el('span', 'row-pick');
    const text = el('span');
    text.append(el('span', 'row-name', name), el('span', 'row-hint', hint));
    if (mod) text.append(el('span', 'row-hint ok', 'Installed as “' + mod.name + '”'));
    names.append(text);
    const b = el('button', 'chip' + (mod ? '' : ' go'), mod ? 'Reinstall' : 'Install');
    b.type = 'button';
    b.disabled = gb.busy;
    b.onclick = () => go(mod);
    r.append(names, b);
    return r;
  };
  const group = (title, rows, open = true) => {
    if (!rows.length) return;
    const box = el('details', 'gb-group');
    box.open = open;
    box.append(el('summary', null, title + ' (' + rows.length + ')'), ...rows);
    files.append(box);
  };
  const fileRow = (f) => row(f.name, [size(f.size), f.version ? 'version ' + f.version : '', f.clean ? '' : 'not virus-checked by GameBanana', f.note].filter(Boolean).join(' · '),
    gbInstalled(args.model, args.id, f.id), (mod) => gbInstall('gb_install', { ...args, file: f.id }, undefined, mod));
  group('Files', d.files.filter((f) => !f.archived).map(fileRow));
  group('Downloads on ' + [...new Set(d.sources.map((s) => s.host))].join(' and '), d.sources.map((s) => row(s.label || 'Download', s.host,
    gbInstalled(args.model, args.id, null, s.key), (mod) => gbInstall('gb_install_link', { ...args, index: s.index }, s.host, mod))));
  group('Older files', d.files.filter((f) => f.archived).map(fileRow), false);
  if (!d.files.length && !d.sources.length) files.append(el('div', 'empty', 'Nothing here to install: see its page.'));
}
async function gbDone(name) {
  await refresh();
  gbStatus('Installed as “' + name + '”: it is on the Mods screen.' + (state.mods.find((m) => m.name === name)?.build ? ' It changes the game’s code, so it starts switched off: turn it on there.' : ''));
  gbList();
}
function gbStatus(text) {
  $('gb-status').hidden = !text;
  $('gb-status').textContent = text;
}
// `mod`: the mod this very file was installed as, which it replaces. Otherwise a mod from the same entry may be an
// older version of it: the player says whether this one replaces it, or goes beside it (another of its add-ons).
async function gbInstall(cmd, args, host, mod) {
  args.replace = null;
  if (!mod && !preview) {
    for (const old of state.mods.filter((m) => m.origin && m.origin.model === args.model && m.origin.id === args.id)) {
      const yes = await T.dialog.ask('“' + old.name + '” came from this page too. If this file is a newer version of it, replace it; if it is another part of the mod, keep both.',
        { title: 'Replace an older version?', kind: 'info', okLabel: 'Replace it', cancelLabel: 'Keep both' });
      if (yes) { args.replace = old.name; break; }
    }
  }
  gb.busy = true;
  gbDetail();
  gbStatus('Starting the download…');
  try {
    await gbDone(await invoke(cmd, args));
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
        await gbDone(await invoke('gb_add_download', { path, ...args }));
        if (gb.detail) gbDetail();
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
      settings: { ...DEFAULTS, texture_pack: '', ppsspp_saves: '', mods_off: ['PSX echo'], code_mods: ['FPS'], mod_patch: {}, mod_order: [] },
      ra_user: location.hash === '#ra' ? 'Player' : '',
      mods: [{ name: 'HD UI', on: true, kind: 'Texture pack' }, { name: 'Mr Mew', on: true, kind: 'Texture pack', origin: { page: 'Mr.Mew over Mai’s Mr.Bear', model: 'Mod', id: 5, file: 1, version: '1.0', note: '' } },
        { name: 'PSX echo', on: false, kind: 'Replaces game files' },
        { name: 'Personaencountermod psx music v1', on: true, build: true, kind: 'Patches the EBOOT',
          origin: { page: 'Persona Music Restoration', model: 'Wip', id: 2, file: 8, version: '', note: '(Version 2.3 only) Xdelta patches for the EBOOT to make it easy adding this mod by Megaflan' },
          patches: ['US/Multiply the encounter rate (X0.5) [Between 5 and 6 steps]/Multiply the encounter rate (X0.5) [Between 5 and 6 steps].xdelta',
            'US/Multiply the encounter rate (X2) [Between 18 and 24 steps]/Multiply the encounter rate (X2) [Between 18 and 24 steps].xdelta'] },
        { name: 'FPS', on: true, build: true, kind: 'Patches the EBOOT', patches: ['US/PSP/original_to_20FPS.xdelta', 'US/PSP/original_to_30FPS.xdelta', 'US/PSP/original_to_60FPS.xdelta'] }],
      mods_changed: false, saved_iso: null, mod_conflicts: [['FPS', 'Personaencountermod psx music v1']],
      slots: [
        { folder: 'ULUS104320000', title: 'Game data', detail: ['A A Lv5', 'St. Hermelin 1F', '0:00 BEGINNER'], modified: 1765200000 },
        { folder: 'ULUS104320001', title: 'Game data', detail: ['A A Lv9', 'SEBEC B1', '6:41 BEGINNER'], modified: 1765290000 },
        { folder: 'ULUS10432CNTI', title: 'Game data', detail: ['A A Lv9', 'Infirmary', '6:55 BEGINNER'], modified: 1765295000 },
      ],
    });
  }
  if (cmd === 'gb_feed') {
    return Promise.resolve({ more: false, total: 4, items: [
      { id: 5, model: 'Mod', name: 'Mr.Mew over Mai’s Mr.Bear', category: 'Characters', author: 'Bluss', version: '1.0', thumb: '' },
      { id: 1, model: 'Mod', name: 'PS1-Style UI Textures', category: 'Textures', author: 'veegsredds', version: '1.4', thumb: '' },
      { id: 2, model: 'Wip', name: 'Persona Music Restoration', category: 'BGM', author: 'Someone', version: '', thumb: '' },
      { id: 3, model: 'Mod', name: 'Weaksona: All Personas 3x Weak to Everything', category: 'Modded Eboot’s', author: 'Someone', version: '', thumb: '' },
    ] });
  }
  if (cmd === 'gb_details') {
    return Promise.resolve({ name: 'Persona Music Restoration', author: 'Someone', license: 'CC BY-NC-ND 4.0', page: '',
      text: 'Restores the PS1 soundtrack.\n\n• USA and Japan\n• Works with the encounter mod', images: [],
      files: [{ id: 8, name: 'personaencountermod_psx_music_v1.7z', size: 31000, note: '(Version 2.3 only) Xdelta patches for the EBOOT', version: '', archived: false, clean: true },
        { id: 9, name: 'persona_music_restoration_v15.zip', size: 187482843, note: '', version: '1.5', archived: true, clean: true }],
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
