/* Short effects over the page, in the game's own shapes: the Velvet Room zigzag, the moon,
   the dialogue box, the Agastya Tree's petals.
   Nothing here is needed to read or use the page. With motion reduced, or without this file,
   it stands as style.css and app.js leave it. app.js calls PersonaFx for the lightbox. */
window.PersonaFx = (() => {
  'use strict';

  const root = document.documentElement;
  if (!root.classList.contains('motion')) return {};
  root.classList.add('fx');

  const $ = (sel, from = document) => from.querySelector(sel);
  const all = (sel, from = document) => [...from.querySelectorAll(sel)];
  const between = (a, b) => a + Math.random() * (b - a);
  const reduced = matchMedia('(prefers-reduced-motion: reduce)');
  const on = () => !reduced.matches && !document.hidden;
  const wait = (ms) => new Promise((done) => setTimeout(done, ms));

  /* Runs step(0 to 1) once a frame for `ms`. It always ends on 1, so nothing is left half way. */
  const run = (ms, step) => new Promise((done) => {
    const start = performance.now();
    const tick = (now) => {
      const k = on() ? Math.min(1, Math.max(0, (now - start) / ms)) : 1;
      step(k);
      if (k < 1) requestAnimationFrame(tick);
      else done();
    };
    requestAnimationFrame(tick);
  });

  const replays = new WeakMap();
  function replay(el, name, ms) {
    clearTimeout(replays.get(el));
    el.classList.remove(name);
    void el.offsetWidth;
    el.classList.add(name);
    replays.set(el, setTimeout(() => el.classList.remove(name), ms));
  }

  /* ---------- What the effects are drawn on ---------- */
  const layer = document.createElement('div');
  layer.className = 'fx-layer';
  layer.setAttribute('aria-hidden', 'true');
  layer.innerHTML = '<canvas></canvas><div class="shutter"><i></i><i></i><i></i></div>';
  document.body.append(layer);

  /* ---------- Petals ---------- */
  const petals = (() => {
    const canvas = $('canvas', layer);
    const g = canvas.getContext('2d');
    const colours = ['#e08ad0', '#e08ad0', '#b93a9e', '#ddccee'];
    let list = [];
    let last = 0;
    let busy = false;
    let w = 0;
    let h = 0;

    const size = () => {
      const d = Math.min(2, devicePixelRatio || 1);
      w = canvas.clientWidth || innerWidth; // without the scrollbar, like everything it is drawn over
      h = innerHeight;
      canvas.width = w * d;
      canvas.height = h * d;
      g.setTransform(d, 0, 0, d, 0, 0);
    };
    function tick(now) {
      const dt = Math.min(0.05, (now - last) / 1000);
      last = now;
      g.clearRect(0, 0, w, h);
      if (!on()) list = [];
      list = list.filter((p) => {
        if (p.wait > 0) {
          p.wait -= dt;
          return true;
        }
        p.t += dt;
        p.x += (p.vx + Math.sin(p.t * p.sway + p.turn) * 46) * dt;
        p.y += p.vy * dt;
        p.vy += (p.fall - p.vy) * dt;
        g.save();
        g.globalAlpha = Math.min(1, p.t * 4, (p.life - p.t) * 1.6);
        g.translate(p.x, p.y);
        g.rotate(p.turn + p.t * p.spin);
        g.scale(1, 0.35 + 0.65 * Math.abs(Math.cos(p.t * p.sway * 1.3))); // it turns over as it falls
        g.fillStyle = p.c;
        g.beginPath();
        g.moveTo(-p.r, 0);
        g.quadraticCurveTo(-p.r * 0.1, -p.r * 0.95, p.r, -p.r * 0.18);
        g.lineTo(p.r * 0.72, 0);
        g.lineTo(p.r, p.r * 0.18);
        g.quadraticCurveTo(-p.r * 0.1, p.r * 0.95, -p.r, 0);
        g.fill();
        g.restore();
        return p.t < p.life && p.y < h + 30;
      });
      busy = list.length > 0;
      if (busy) requestAnimationFrame(tick);
      else g.clearRect(0, 0, w, h);
    }
    const add = (p) => {
      if (list.length > 240) return;
      list.push({
        t: 0, wait: 0, vx: -40, vy: 0, fall: between(46, 120), r: between(5, 10), turn: between(0, 6),
        spin: between(-1.6, 1.6), sway: between(1.2, 2.4), life: between(3, 5), c: colours[Math.floor(Math.random() * colours.length)], ...p,
      });
      if (busy) return;
      busy = true;
      last = performance.now();
      requestAnimationFrame(tick);
    };
    size();
    addEventListener('resize', size);

    return {
      /* off the lower and left edges of a picture, never over it */
      from(el, n) {
        const r = el.getBoundingClientRect();
        for (let i = 0; i < n; i += 1) {
          const low = Math.random() < 0.6;
          add({
            x: low ? between(r.left, r.right) : r.left - 4,
            y: low ? r.bottom + 4 : between(r.top, r.bottom),
            vx: low ? between(-60, 10) : between(-110, -40),
            wait: between(0, 1.4),
          });
        }
      },
      fall(n) {
        for (let i = 0; i < n; i += 1) {
          add({ x: between(0, 1.15) * w, y: -20, vy: between(80, 160), fall: between(120, 230), r: between(6, 13), wait: between(0, 4), life: between(6, 9) });
        }
      },
    };
  })();

  /* ---------- The zigzag cut ----------
     The new picture comes in behind a zigzag edge, as the Velvet Room's floor is cut. */
  const TOOTH = 34;
  const EASE = 'cubic-bezier(.62, 0, .2, 1)';
  function zigzag(x, w, h, back) {
    const rows = Math.max(6, Math.round(h / TOOTH / 2) * 2);
    const edge = Array.from({ length: rows + 1 }, (_, i) => [x + (i % 2 ? TOOTH : 0), (i * h) / rows]);
    const far = back ? w + TOOTH * 4 : -TOOTH * 4;
    return `polygon(${[[far, 0], ...edge, [far, h]].map(([a, b]) => `${a.toFixed(1)}px ${b.toFixed(1)}px`).join(',')})`;
  }
  const edges = (w, back) => (back ? [w + TOOTH, -TOOTH * 3] : [-TOOTH * 2, w + TOOTH * 2]);

  let cuts = 0;
  function cut(go, back) {
    if (!on()) return go();
    const w = innerWidth;
    const h = innerHeight;
    const [from, to] = edges(w, back);
    const timing = { duration: 560, easing: EASE, fill: 'both' };
    const mine = (cuts += 1);
    const shutter = $('.shutter', layer);
    const strip = () => {
      all('i', shutter).forEach((el, i) => {
        const wide = [92, 26, 9][i];
        const lead = back ? [-92, -26, 0][i] : [0, 0, 0][i];
        const rows = Math.max(6, Math.round(h / TOOTH / 2) * 2);
        const side = (x) => Array.from({ length: rows + 1 }, (_, k) => [x + (k % 2 ? TOOTH : 0), (k * h) / rows]);
        const shape = [...side(0), ...side(wide).reverse()].map(([a, b]) => `${a}px ${b.toFixed(1)}px`).join(',');
        el.style.width = `${wide + TOOTH}px`;
        el.style.clipPath = `polygon(${shape})`;
        // `left`, not a transform: the browser then moves it in step with the edge of the page
        el.animate({ left: [`${from + lead}px`, `${to + lead}px`], opacity: [1, 1] }, { ...timing, fill: 'none' });
      });
    };
    if (!document.startViewTransition) {
      go();
      strip();
      return undefined;
    }
    root.classList.add('leap');
    const change = document.startViewTransition(go);
    change.ready.then(() => {
      strip();
      root.animate({ clipPath: [zigzag(from, w, h, back), zigzag(to, w, h, back)] }, { ...timing, pseudoElement: '::view-transition-new(root)' });
      root.animate({ transform: ['none', `translateX(${back ? -5 : 5}%)`], filter: ['none', 'brightness(.35)'] }, { ...timing, pseudoElement: '::view-transition-old(root)' });
    }).catch(() => { /* the browser skipped the cut; the page has moved all the same */ });
    return change.finished.catch(() => {}).then(() => mine === cuts && root.classList.remove('leap'));
  }

  /* Links to a far part of the page cut there. Near ones still scroll. */
  document.addEventListener('click', (e) => {
    const link = e.target.closest && e.target.closest('a[href^="#"]');
    if (!link || e.defaultPrevented || e.button || e.metaKey || e.ctrlKey || e.shiftKey || e.altKey || !on()) return;
    const target = $(link.getAttribute('href'));
    if (!target || link.classList.contains('skip')) return;
    const top = target.id === 'top' ? 0 : target.getBoundingClientRect().top + scrollY - parseFloat(getComputedStyle(root).scrollPaddingTop || 0);
    const goal = Math.min(top, root.scrollHeight - innerHeight);
    if (Math.abs(goal - scrollY) < innerHeight * 0.8) return;
    e.preventDefault();
    const back = goal < scrollY;
    cut(() => {
      if (location.hash !== link.hash) history.pushState(null, '', link.hash);
      scrollTo({ top: goal, behavior: 'instant' });
      target.setAttribute('tabindex', '-1');
      target.focus({ preventScroll: true });
    }, back);
  });

  /* ---------- A capture sharpens ----------
     It starts as a few large pixels and is drawn finer behind a slanted edge, up to the real picture.
     `readout`, if given, names the number of pixels on show at each stage. */
  const small = (img, w, h) => {
    const c = document.createElement('canvas');
    c.width = w;
    c.height = h;
    const g = c.getContext('2d');
    g.imageSmoothingQuality = 'high';
    g.drawImage(img, 0, 0, w, h);
    return c;
  };
  async function sharpen(link, stages, ms, readout, delay = 0) {
    const img = $('img', link);
    const until = performance.now() + delay;
    try {
      await img.decode();
    } catch {
      return;
    }
    // with a delay the picture is on show already: too late to begin again from large pixels
    if (!on() || (delay && performance.now() > until)) return;
    const box = link.getBoundingClientRect();
    const canvas = document.createElement('canvas');
    canvas.className = 'pixels';
    const w = (canvas.width = Math.round(box.width * Math.min(2, devicePixelRatio || 1)));
    const h = (canvas.height = Math.round((w * 272) / 480));
    const g = canvas.getContext('2d');
    g.imageSmoothingEnabled = false;
    const levels = stages.map(([a, b]) => small(img, a, b));
    const lean = h * 0.35;
    link.append(canvas);
    link.classList.remove('unseen');
    const says = readout && readout.textContent;
    const say = (i) => {
      if (readout) readout.textContent = i < stages.length ? `${stages[i][0]}×${stages[i][1]}` : says;
    };
    g.drawImage(levels[0], 0, 0, w, h);
    say(0);
    await wait(until - performance.now());
    for (let i = 0; i < levels.length; i += 1) {
      say(i);
      await run(ms, (k) => {
        const x = k * k * (3 - 2 * k) * (w + lean);
        g.clearRect(0, 0, w, h);
        g.drawImage(levels[i], 0, 0, w, h);
        g.save();
        g.beginPath();
        g.moveTo(-lean, 0);
        g.lineTo(x, 0);
        g.lineTo(x - lean, h);
        g.lineTo(-lean, h);
        g.clip();
        if (levels[i + 1]) g.drawImage(levels[i + 1], 0, 0, w, h);
        else g.clearRect(0, 0, w, h);
        g.restore();
        g.strokeStyle = '#f2f2f2';
        g.lineWidth = Math.max(2, w / 420);
        g.beginPath();
        g.moveTo(x, 0);
        g.lineTo(x - lean, h);
        g.stroke();
      });
    }
    say(levels.length);
    canvas.remove();
  }

  /* ---------- Numbers count up ---------- */
  function count(el) {
    const parts = [...el.childNodes].filter((n) => n.nodeType === 3 && /\d/.test(n.data));
    const ends = parts.map((n) => n.data);
    run(900, (k) => {
      const ease = 1 - (1 - k) ** 3;
      parts.forEach((n, i) => {
        n.data = k === 1 ? ends[i] : ends[i].replace(/\d+(\.\d+)?/g, (v) => (v * ease).toFixed((v.split('.')[1] || '').length));
      });
    });
  }

  /* ---------- The dialogue box ----------
     It prints its line as the game does, and the chevron goes on to the next one.
     The whole line is in the page from the start, only its ink comes later. */
  const LINES = [
    null, // the one in the page
    ['Which copy?', 'The US release for the PSP, ULUS-10432, as an .iso. The launcher checks it before it builds anything.'],
    ['How far does it go?', 'From a new game through SEBEC into the other world’s St. Hermelin. Past that the game is untested, so take care, and report what you find.'],
  ];
  function dialogue() {
    const box = $('.dlg-frame');
    const speaker = $('.dlg-speaker', box);
    const text = $('p', box);
    const chevron = $('.dlg-chev', box);
    LINES[0] = [speaker.textContent, text.textContent];
    let line = 0;
    let turn = 0;
    let typing = false;

    const print = async () => {
      const mine = (turn += 1);
      const [who, words] = LINES[line];
      said.textContent = `${who}: ${words}`;
      speaker.textContent = who;
      const shown = document.createElement('span');
      const rest = document.createElement('span');
      rest.className = 'unsaid';
      rest.textContent = words;
      text.replaceChildren(shown, rest);
      typing = true;
      box.classList.add('typing');
      for (let i = 0; i <= words.length && mine === turn; i += 2) {
        if (!on()) i = words.length;
        shown.textContent = words.slice(0, i);
        rest.textContent = words.slice(i);
        await wait(words[i - 1] === '.' || words[i - 1] === ':' ? 130 : 24);
      }
      if (mine === turn) end();
    };
    const end = () => {
      turn += 1;
      typing = false;
      text.textContent = LINES[line][1];
      box.classList.remove('typing');
    };
    // what is typed is for the eyes: a screen reader gets each line whole, once
    const said = document.createElement('p');
    said.className = 'said';
    said.setAttribute('aria-live', 'polite');
    said.textContent = LINES[0].join(': ');
    [speaker, text].forEach((el) => el.setAttribute('aria-hidden', 'true'));
    box.prepend(said);
    const next = document.createElement('button');
    next.type = 'button';
    next.className = 'dlg-next';
    next.setAttribute('aria-label', 'Next line');
    chevron.replaceWith(next);
    next.append(chevron);
    const hold = () => {
      box.style.minHeight = '';
      if (line === 0) box.style.minHeight = `${box.offsetHeight}px`;
    };
    hold();
    box.classList.add('live');
    box.addEventListener('click', (e) => {
      const picked = getSelection();
      if (picked.toString() && box.contains(picked.anchorNode) && !next.contains(e.target)) return; // they are copying it
      if (typing && e.detail) return end(); // a key or a screen reader (detail 0) goes straight to the next line
      if (line === 0) hold();
      line = (line + 1) % LINES.length;
      print();
    });
    return print;
  }

  /* ---------- What happens when a part of the page is reached, once ---------- */
  const seen = new IntersectionObserver((entries) => entries.forEach((e) => {
    // a fifth of it, or, for what is taller than a small window, a good part of the window
    if (e.intersectionRatio < 0.2 && e.intersectionRect.height < innerHeight * 0.35) return;
    seen.unobserve(e.target);
    e.target.classList.remove('wait');
    e.target.classList.add('arrive');
    const then = arrivals.get(e.target);
    if (then) then(e.target);
  }), { threshold: [0.02, 0.05, 0.1, 0.15, 0.2] });
  const arrivals = new Map();
  const onArrival = (el, then) => {
    if (!el) return;
    el.classList.add('wait');
    if (then) arrivals.set(el, then);
    seen.observe(el);
  };

  all('main h2').forEach((el) => onArrival(el));
  onArrival($('.pair'), (el) => all('.r-stats dd', el).forEach(count));
  all('.steps').forEach((el) => onArrival(el));
  all('.step-card').forEach((el, i) => el.style.setProperty('--n', i));
  all('.gallery .screen-link').forEach((link) => onArrival(link, async () => {
    link.classList.add('unseen');
    await sharpen(link, [[40, 23], [96, 54], [240, 136]], 190);
    link.classList.remove('unseen');
    if (link.closest('.has-petals')) petals.from(link.closest('.psp-screen'), innerWidth < 700 ? 14 : 30);
  }));
  onArrival($('.stage'), async (stage) => {
    stage.classList.add('unseen');
    await sharpen(stage, [[60, 34], [240, 136], [480, 272]], 260);
    stage.classList.remove('unseen');
    await wait(700);
    stage.dispatchEvent(new Event('drawn'));
  });

  /* The filter deals the cards out again */
  all('.moon-filter .mbtn').forEach((btn) => btn.addEventListener('click', () => requestAnimationFrame(() => {
    const cards = all('.status .scard:not(.hidden)');
    cards.forEach((card, i) => {
      card.style.setProperty('--n', i);
      replay(card, 'deal', 1400);
    });
  })));

  /* ---------- The opening ---------- */
  const speak = dialogue();
  const opening = root.classList.contains('dawn');
  if (scrollY < innerHeight * 0.6) {
    const shot = $('.hero-shot');
    sharpen($('.screen-link', shot), [[30, 17], [60, 34], [120, 68], [240, 136], [480, 272]], 210, $('.readout', shot), opening ? 900 : 200);
    wait(opening ? 1150 : 200).then(speak);
  }

  /* ---------- The lightbox, and what it is for ----------
     Every capture you open turns its moon a little. All of them make a full moon. */
  const viewed = new Set();
  const dial = $('.dial');
  let full = false;
  let shown = null;
  const lbMoon = document.createElement('span');
  lbMoon.className = 'moon m0 lb-moon';
  lbMoon.setAttribute('aria-hidden', 'true');
  lbMoon.innerHTML = '<i></i>';
  $('.lb-bar .readout').before(lbMoon);

  function look(index, total) {
    viewed.add(index);
    lbMoon.style.setProperty('--p', Math.round((8 * viewed.size) / total));
    if (viewed.size === total) lbMoon.classList.add('ripe');
  }
  async function fullMoon() {
    if (full || !on()) return;
    full = true;
    const moon = $('.moon', dial);
    const frac = $('.dial-frac', dial);
    const label = $('.dial-label', dial);
    const phase = parseInt(frac.textContent, 10);
    const show = (p) => {
      moon.style.setProperty('--p', p);
      frac.textContent = `${p}/8`;
    };
    for (let p = phase; p <= 8; p += 1) {
      show(p);
      await wait(220);
    }
    label.textContent = 'FULL';
    dial.classList.add('ripe');
    petals.fall(innerWidth < 700 ? 60 : 150);
    await wait(9000);
    dial.classList.remove('ripe');
    label.textContent = 'MOON';
    for (let p = 8; p >= phase; p -= 1) {
      show(p);
      await wait(220);
    }
  }

  return {
    /* the picture grows out of the capture that was opened */
    opened(dialog, trigger, index, total) {
      look(index, total);
      shown = $('#lb-img').getAttribute('src');
      if (!on() || !trigger) return;
      const a = trigger.getBoundingClientRect();
      const b = $('.lb-media', dialog).getBoundingClientRect();
      const c = dialog.getBoundingClientRect();
      if (!b.width || !a.width) return;
      const s = a.width / b.width;
      const x = a.left - c.left - (b.left - c.left) * s;
      const y = a.top - c.top - (b.top - c.top) * s;
      dialog.animate({ transform: [`translate(${x}px, ${y}px) scale(${s})`, 'none'], transformOrigin: ['0 0', '0 0'] }, { duration: 420, easing: 'cubic-bezier(.2, .8, .2, 1)' });
    },
    /* the next one is cut in over it */
    turned(media, index, total, back) {
      look(index, total);
      const img = $('#lb-img', media); // not the picture before it, which may still be there
      const before = shown;
      shown = img.getAttribute('src');
      if (!on() || !before) return;
      all('.lb-old', media).forEach((el) => el.remove());
      const old = new Image();
      old.src = before;
      old.alt = '';
      old.className = 'lb-old';
      media.prepend(old);
      const { width: w, height: h } = media.getBoundingClientRect();
      const [from, to] = edges(w, back);
      img.animate({ clipPath: [zigzag(from, w, h, back), zigzag(to, w, h, back)] }, { duration: 480, easing: EASE }).finished.finally(() => old.remove());
    },
    closed() {
      if (viewed.size === all('[data-lightbox]').length) fullMoon();
    },
  };
})();
