(() => {
  'use strict';

  const motion = document.documentElement.classList.contains('motion');
  const fx = window.PersonaFx || {}; // fx.js: decoration only, may be missing
  setTimeout(() => document.documentElement.classList.remove('dawn'), 2400); // the opening is over

  /* Moon dial: phase in eighths, computed from the status list.
     With motion it steps from new moon up to the phase; otherwise it shows the phase at once. */
  const statusRows = Array.from(document.querySelectorAll('.status li'));
  const worksCount = document.querySelectorAll('.status .works').length;
  const limitsCount = document.querySelectorAll('.status .limits').length;
  const total = statusRows.length;
  const phase = total ? Math.round((8 * (worksCount + limitsCount * 0.5)) / total) : 0;

  const dial = document.querySelector('.dial');
  if (dial) {
    const moon = dial.querySelector('.moon');
    const frac = dial.querySelector('.dial-frac');
    const show = (p) => {
      moon.style.setProperty('--p', p);
      frac.textContent = `${p}/8`;
    };
    dial.setAttribute(
      'aria-label',
      `Status: ${worksCount} of ${total} areas work, ${limitsCount} with limits. Moon ${phase} of 8.`
    );
    if (motion && phase > 0) {
      let p = 0;
      show(p);
      const stepMs = 1800 / phase;
      const timer = setInterval(() => {
        p += 1;
        show(p);
        if (p >= phase) clearInterval(timer);
      }, stepMs);
    } else {
      show(phase);
    }
  }

  /* Status filter */
  const filterBtns = Array.from(document.querySelectorAll('.moon-filter .mbtn'));
  filterBtns.forEach((btn) => {
    btn.addEventListener('click', () => {
      const filter = btn.dataset.filter;
      filterBtns.forEach((b) => b.setAttribute('aria-pressed', String(b === btn)));
      statusRows.forEach((row) => {
        row.classList.toggle('hidden', !(filter === 'all' || row.dataset.state === filter));
      });
    });
  });

  statusRows.forEach((row, i) => row.style.setProperty('--n', i));

  /* The moons turn and the bars fill when the list scrolls into view */
  const statusList = document.querySelector('.status');
  if (statusList) {
    if (motion && 'IntersectionObserver' in window) {
      const io = new IntersectionObserver(
        (entries) => {
          if (entries.some((e) => e.isIntersecting)) {
            statusList.classList.add('in');
            io.disconnect();
          }
        },
        { threshold: 0.15 }
      );
      io.observe(statusList);
    } else {
      statusList.classList.add('in');
    }
  }

  /* Lightbox: the rest of the page is made inert while it is open */
  const triggers = Array.from(document.querySelectorAll('[data-lightbox]'));
  const lb = document.getElementById('lightbox');
  const lbImg = document.getElementById('lb-img');
  const lbCap = document.getElementById('lb-cap');
  const lbCount = document.getElementById('lb-count');
  const lbRaw = document.getElementById('lb-raw');
  const lbSize = document.getElementById('lb-size');
  const lbPrev = document.getElementById('lb-prev');
  const lbNext = document.getElementById('lb-next');
  const lbClose = document.getElementById('lb-close');
  const background = Array.from(document.querySelectorAll('body > header, body > main, body > footer, body > .skip'));

  const items = triggers
    .map((el) => ({
      idx: Number(el.dataset.lightbox),
      href: el.getAttribute('href'),
      cap: el.dataset.cap || '',
      size: el.dataset.size || '',
      alt: el.querySelector('img')?.getAttribute('alt') || '',
    }))
    .sort((a, b) => a.idx - b.idx);

  let current = 0;
  let lastFocused = null;

  function turn(step) {
    render(current + step);
    fx.turned?.(lb.querySelector('.lb-media'), current, items.length, step < 0);
  }

  function render(index) {
    current = (index + items.length) % items.length;
    const item = items[current];
    lbImg.src = item.href;
    lbImg.alt = item.alt;
    lbCap.textContent = item.cap;
    lbCount.textContent = `${current + 1} / ${items.length}`;
    lbRaw.href = item.href;
    lbSize.textContent = item.size;
  }

  function open(index, trigger) {
    if (!lb || !items.length) return;
    lastFocused = trigger || document.activeElement;
    render(index);
    lb.hidden = false;
    background.forEach((el) => (el.inert = true));
    document.body.classList.add('lb-open');
    lbClose.focus();
    fx.opened?.(lb.querySelector('.lb-dialog'), trigger, current, items.length);
  }

  function close() {
    if (!lb || lb.hidden) return;
    lb.hidden = true;
    background.forEach((el) => (el.inert = false));
    document.body.classList.remove('lb-open');
    if (lastFocused && typeof lastFocused.focus === 'function') lastFocused.focus();
    fx.closed?.();
  }

  // a [data-open] link opens a capture that another part of the page holds
  [...triggers, ...document.querySelectorAll('[data-open]')].forEach((el) => {
    el.addEventListener('click', (e) => {
      if (e.metaKey || e.ctrlKey || e.shiftKey || e.altKey || e.button !== 0) return;
      e.preventDefault();
      open(Number(el.dataset.lightbox ?? el.dataset.open), el);
    });
  });

  if (lb) {
    lbPrev.addEventListener('click', () => turn(-1));
    lbNext.addEventListener('click', () => turn(1));
    lbClose.addEventListener('click', close);
    lb.querySelectorAll('[data-close]').forEach((el) => el.addEventListener('click', close));

    // Keep Tab inside the dialog in browsers without inert
    lb.addEventListener('keydown', (e) => {
      if (e.key !== 'Tab') return;
      const focusable = Array.from(lb.querySelectorAll('a[href], button'));
      const first = focusable[0];
      const last = focusable[focusable.length - 1];
      if (e.shiftKey && document.activeElement === first) {
        e.preventDefault();
        last.focus();
      } else if (!e.shiftKey && document.activeElement === last) {
        e.preventDefault();
        first.focus();
      }
    });
  }

  /* The battle up close: each command moves the view to a part of the one capture.
     data-view is that part's left edge, top edge and width, in the capture's own pixels. */
  const stage = document.querySelector('.stage');
  if (stage) {
    const FULL = 3840;
    const img = stage.querySelector('img');
    const views = Array.from(document.querySelectorAll('.cmd[data-view]'));
    const auto = document.querySelector('.cmd.auto');
    const help = document.querySelector('.help-line');
    const size = document.querySelector('.stage-size');
    let tour = 0;
    let used = false;

    // quiet: the view moved by itself, so a screen reader is not told
    const look = (btn, quiet) => {
      help.setAttribute('aria-live', quiet ? 'off' : 'polite');
      const [x, y, w] = btn.dataset.view.split(' ').map(Number);
      img.style.transform = `scale(${FULL / w}) translate(${(-100 * x) / FULL}%, ${(-100 * y) / 2176}%)`;
      views.forEach((b) => b.setAttribute('aria-pressed', String(b === btn)));
      help.textContent = btn.dataset.help;
      size.textContent = w === FULL ? '3840×2176' : `${w}×${Math.round((w * 272) / 480)} of 3840×2176`;
    };
    const stop = () => {
      clearInterval(tour);
      tour = 0;
      auto.setAttribute('aria-pressed', 'false');
    };
    views.forEach((btn) => btn.addEventListener('click', () => {
      used = true;
      stop();
      look(btn);
    }));
    // Auto goes round all of them once, as the game's own Auto fights the round for you, and ends where it began
    auto.addEventListener('click', () => {
      used = true;
      if (tour) return stop();
      let left = views.length;
      const next = () => {
        const i = views.findIndex((b) => b.getAttribute('aria-pressed') === 'true');
        look(views[(i + 1) % views.length], true);
        left -= 1;
        if (!left) stop();
      };
      auto.setAttribute('aria-pressed', 'true');
      tour = setInterval(next, 3600);
      return next();
    });
    document.querySelector('.cmds').addEventListener('keydown', (e) => {
      const step = { ArrowDown: 1, ArrowRight: 1, ArrowUp: -1, ArrowLeft: -1 }[e.key];
      if (!step) return;
      e.preventDefault();
      const all = [...views, auto];
      all[(all.indexOf(document.activeElement) + step + all.length) % all.length].focus();
    });
    // fx.js has drawn the whole picture: go and look at the party, unless the visitor was quicker
    stage.addEventListener('drawn', () => {
      if (!used) look(views[3], true);
    });
  }

  /* Mobile menu */
  const menuBtn = document.getElementById('menu-toggle');
  const mainNav = document.getElementById('main-nav');
  const setMenu = (open) => {
    mainNav.classList.toggle('open', open);
    menuBtn.setAttribute('aria-expanded', String(open));
    if (open) mainNav.querySelector('a').focus(); // the links come before the button in the page
  };
  if (menuBtn && mainNav) {
    menuBtn.addEventListener('click', () => setMenu(!mainNav.classList.contains('open')));
    mainNav.querySelectorAll('a').forEach((a) => a.addEventListener('click', () => setMenu(false)));
  }

  window.addEventListener('keydown', (e) => {
    if (lb && !lb.hidden) {
      if (e.key === 'Escape') close();
      else if (e.key === 'ArrowLeft') turn(-1);
      else if (e.key === 'ArrowRight') turn(1);
      return;
    }
    if (e.key === 'Escape' && mainNav && mainNav.classList.contains('open')) {
      setMenu(false);
      menuBtn.focus();
    }
  });

  /* Scrollspy */
  const spyLinks = Array.from(document.querySelectorAll('.main-nav a[href^="#"]'));
  const spyTargets = spyLinks.map((a) => document.querySelector(a.getAttribute('href'))).filter(Boolean);

  if ('IntersectionObserver' in window && spyTargets.length) {
    const clearSpy = () => spyLinks.forEach((a) => a.removeAttribute('aria-current'));
    const spy = new IntersectionObserver(
      (entries) => {
        if (window.scrollY < 160) {
          clearSpy();
          return;
        }
        entries.forEach((entry) => {
          if (!entry.isIntersecting) return;
          spyLinks.forEach((a) => {
            if (a.getAttribute('href') === `#${entry.target.id}`) a.setAttribute('aria-current', 'true');
            else a.removeAttribute('aria-current');
          });
        });
      },
      { rootMargin: '-28% 0px -60% 0px', threshold: 0.01 }
    );
    spyTargets.forEach((el) => spy.observe(el));
    window.addEventListener('scroll', () => {
      if (window.scrollY < 160) clearSpy();
    }, { passive: true });
  }
})();
