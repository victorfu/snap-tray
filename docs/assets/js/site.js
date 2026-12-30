function toggleNavState(open) {
  const header = document.querySelector('[data-header]');
  const nav = document.querySelector('[data-nav]');
  const toggle = document.querySelector('[data-nav-toggle]');
  const toggleLabel = toggle ? toggle.querySelector('[data-nav-toggle-label]') : null;

  if (!header || !nav || !toggle) {
    return;
  }

  const nextOpen = typeof open === 'boolean' ? open : !header.classList.contains('nav-open');
  header.classList.toggle('nav-open', nextOpen);
  nav.classList.toggle('is-open', nextOpen);
  toggle.setAttribute('aria-expanded', String(nextOpen));
  if (toggleLabel) {
    toggleLabel.textContent = nextOpen ? toggle.dataset.close : toggle.dataset.open;
  }
}

function initNav() {
  const header = document.querySelector('[data-header]');
  const nav = document.querySelector('[data-nav]');
  const toggle = document.querySelector('[data-nav-toggle]');
  if (!header || !nav || !toggle) {
    return;
  }

  toggleNavState(false);
  header.addEventListener('focusout', (event) => {
    if (event.relatedTarget && !header.contains(event.relatedTarget)) toggleNavState(false);
  });

  toggle.addEventListener('click', () => toggleNavState());

  nav.querySelectorAll('a').forEach((link) => {
    link.addEventListener('click', () => toggleNavState(false));
  });

  document.addEventListener('click', (event) => {
    if (!header.classList.contains('nav-open')) {
      return;
    }

    if (event.target instanceof Node && header.contains(event.target)) {
      return;
    }

    toggleNavState(false);
  });

  document.addEventListener('keydown', (event) => {
    if (event.key !== 'Escape' || !header.classList.contains('nav-open')) {
      return;
    }
    if (nav.querySelector('[data-lang-toggle][aria-expanded="true"]')) return;
    toggleNavState(false);
    toggle.focus();
  });

  window.addEventListener('resize', () => {
    if (window.innerWidth > 900) {
      toggleNavState(false);
    }
  });
}

// Fallback for the scroll reveal. Where CSS scroll-driven animations exist the
// stylesheet does all of it, and visitors who ask for reduced motion get no
// reveal, so in both cases this leaves the page alone.
function initReveal() {
  const items = document.querySelectorAll('[data-reveal]');
  const nativeReveal = typeof CSS !== 'undefined' && typeof CSS.supports === 'function'
    && CSS.supports('(animation-timeline: view()) and (animation-range: entry)');
  const motionOk = typeof window.matchMedia === 'function'
    && window.matchMedia('(prefers-reduced-motion: no-preference)').matches;

  if (!items.length || nativeReveal || !motionOk || !('IntersectionObserver' in window)) {
    return;
  }

  let observer;
  try {
    // Whatever is already on screen stays visible, so the first paint is final.
    const viewportHeight = window.innerHeight || document.documentElement.clientHeight;
    items.forEach((item) => {
      const rect = item.getBoundingClientRect();
      if (rect.top < viewportHeight && rect.bottom > 0) {
        item.classList.add('is-visible');
      }
    });

    observer = new IntersectionObserver((entries, obs) => {
      entries.forEach((entry) => {
        if (!entry.isIntersecting) {
          return;
        }
        entry.target.classList.add('is-visible');
        obs.unobserve(entry.target);
      });
    }, {
      threshold: 0.15,
      rootMargin: '0px 0px -40px 0px'
    });

    items.forEach((item) => {
      if (!item.classList.contains('is-visible')) {
        observer.observe(item);
      }
    });
    document.documentElement.classList.add('reveal-ready');
  } catch (error) {
    if (observer) observer.disconnect();
    document.documentElement.classList.remove('reveal-ready');
  }
}

function initDemo() {
  const demo = document.querySelector('[data-demo]');
  if (!demo) return;

  const video = demo.querySelector('video');
  const controls = demo.querySelector('.demo-controls');
  const toggle = controls.querySelector('.demo-toggle');
  const steps = Array.from(controls.querySelectorAll('[data-start]')).reverse();
  const reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)');
  let activeStep;

  function showFallback() {
    controls.hidden = true;
    demo.querySelector('a').hidden = false;
  }

  if (video.error) {
    showFallback();
    return;
  }
  video.addEventListener('error', showFallback);

  function updateToggle() {
    const label = video.paused ? toggle.dataset.play : toggle.dataset.pause;
    toggle.classList.toggle('is-playing', !video.paused);
    toggle.setAttribute('aria-label', label);
    toggle.title = label;
  }

  function updateStep() {
    const current = steps.find(step => video.currentTime >= Number(step.dataset.start));
    if (current === activeStep) return;
    activeStep?.removeAttribute('aria-current');
    current?.setAttribute('aria-current', 'step');
    activeStep = current;
  }

  // Visibility pauses are temporary. Only explicit play re-enables a user-paused demo.
  let wantsPlayback = !reducedMotion.matches && !navigator.connection?.saveData;
  let inView = !('IntersectionObserver' in window);

  function syncPlayback() {
    if (!wantsPlayback || !inView || document.hidden) {
      video.pause();
      return;
    }
    // Autoplay may be blocked even for silent video. Leave the play button usable.
    video.play().catch(updateToggle);
  }

  toggle.addEventListener('click', () => {
    wantsPlayback = video.paused;
    syncPlayback();
  });
  steps.forEach((step) => {
    step.addEventListener('click', () => {
      video.currentTime = Number(step.dataset.start);
      wantsPlayback = true;
      syncPlayback();
    });
  });
  video.addEventListener('play', updateToggle);
  video.addEventListener('pause', updateToggle);
  video.addEventListener('timeupdate', updateStep);
  video.addEventListener('seeking', updateStep);
  video.controls = false;
  updateToggle();
  controls.hidden = false;

  reducedMotion.addEventListener('change', () => {
    if (reducedMotion.matches) {
      wantsPlayback = false;
      syncPlayback();
    }
  });
  document.addEventListener('visibilitychange', syncPlayback);
  if ('IntersectionObserver' in window) {
    new IntersectionObserver(([entry]) => {
      inView = entry.isIntersecting;
      syncPlayback();
    }).observe(video);
  }
  syncPlayback();
}

function initYear() {
  const year = document.getElementById('current-year');
  if (year) {
    year.textContent = new Date().getFullYear();
  }
}

function slugifyHeading(text, index) {
  const base = text
    .toLowerCase()
    .trim()
    .replace(/[^\w\s-]/g, '')
    .replace(/\s+/g, '-')
    .replace(/-+/g, '-');

  if (!base) {
    return `section-${index + 1}`;
  }
  return base;
}

function initDocsSidebar() {
  const sidebar = document.querySelector('[data-docs-sidebar]');
  const toggle = document.querySelector('[data-docs-sidebar-toggle]');
  if (!sidebar || !toggle) {
    return;
  }

  const mobile = window.matchMedia('(max-width: 900px)');
  function setSidebarOpen(open) {
    sidebar.hidden = mobile.matches && !open;
    toggle.setAttribute('aria-expanded', String(!sidebar.hidden));
  }

  setSidebarOpen(false);
  mobile.addEventListener('change', () => setSidebarOpen(false));
  toggle.addEventListener('click', () => setSidebarOpen(sidebar.hidden));
  document.addEventListener('click', (event) => {
    if (!mobile.matches || sidebar.hidden || toggle.contains(event.target)) return;
    if (!sidebar.contains(event.target) || event.target.closest('a')) setSidebarOpen(false);
  });
  document.addEventListener('keydown', (event) => {
    if (event.key !== 'Escape' || !mobile.matches || sidebar.hidden) return;
    setSidebarOpen(false);
    toggle.focus();
  });
}

function initDocsToc() {
  const prose = document.querySelector('.docs-prose');
  const tocContainer = document.getElementById('docs-toc-nav');

  if (!prose || !tocContainer) {
    return;
  }

  const headings = Array.from(prose.querySelectorAll('h2, h3'));
  if (!headings.length) {
    return;
  }

  const usedIds = new Set();
  headings.forEach((heading, index) => {
    let id = heading.id || slugifyHeading(heading.textContent || '', index);
    while (usedIds.has(id)) {
      id = `${id}-${index + 1}`;
    }
    usedIds.add(id);
    heading.id = id;
  });

  const list = document.createElement('ul');
  list.className = 'docs-toc-list';

  const links = [];
  headings.forEach((heading) => {
    const item = document.createElement('li');
    const link = document.createElement('a');
    link.href = `#${heading.id}`;
    link.textContent = heading.textContent || heading.id;
    link.className = 'docs-toc-link';
    link.dataset.level = heading.tagName.toLowerCase();
    link.dataset.target = heading.id;
    item.appendChild(link);
    list.appendChild(item);
    links.push(link);
  });

  tocContainer.innerHTML = '';
  tocContainer.appendChild(list);

  const setActive = (id) => {
    links.forEach((link) => {
      link.classList.toggle('is-active', link.dataset.target === id);
    });
  };

  const visibleHeadings = new Map();
  if ('IntersectionObserver' in window) {
    const observer = new IntersectionObserver((entries) => {
      entries.forEach((entry) => {
        if (entry.isIntersecting) {
          visibleHeadings.set(entry.target.id, entry.boundingClientRect.top);
        } else {
          visibleHeadings.delete(entry.target.id);
        }
      });

      if (!visibleHeadings.size) {
        return;
      }

      const active = Array.from(visibleHeadings.entries())
        .sort((a, b) => Math.abs(a[1]) - Math.abs(b[1]))[0]?.[0];
      if (active) {
        setActive(active);
      }
    }, {
      rootMargin: '-24% 0px -62% 0px',
      threshold: [0, 1]
    });

    headings.forEach((heading) => observer.observe(heading));
  }

  if (window.location.hash) {
    setActive(window.location.hash.slice(1));
  } else if (headings[0]) {
    setActive(headings[0].id);
  }
}

function initLanguageSwitcher() {
  const switcher = document.querySelector('[data-lang-switcher]');
  const toggle = switcher ? switcher.querySelector('[data-lang-toggle]') : null;
  if (!switcher || !toggle) {
    return;
  }

  const setOpen = (open) => {
    switcher.classList.toggle('is-open', open);
    toggle.setAttribute('aria-expanded', String(open));
  };

  setOpen(false);
  switcher.addEventListener('focusout', (event) => {
    if (event.relatedTarget && !switcher.contains(event.relatedTarget)) setOpen(false);
  });

  toggle.addEventListener('click', (event) => {
    event.stopPropagation();
    setOpen(!switcher.classList.contains('is-open'));
  });

  switcher.querySelectorAll('a').forEach((link) => {
    link.addEventListener('click', () => setOpen(false));
  });

  document.addEventListener('click', (event) => {
    if (!switcher.classList.contains('is-open')) {
      return;
    }
    if (event.target instanceof Node && switcher.contains(event.target)) {
      return;
    }
    setOpen(false);
  });

  document.addEventListener('keydown', (event) => {
    if (event.key === 'Escape' && switcher.classList.contains('is-open')) {
      setOpen(false);
      toggle.focus();
    }
  });
}

document.addEventListener('DOMContentLoaded', () => {
  initNav();
  initLanguageSwitcher();
  initDocsSidebar();
  document.documentElement.classList.remove('no-js');
  initReveal();
  initYear();
  initDocsToc();
  initDemo();
});
