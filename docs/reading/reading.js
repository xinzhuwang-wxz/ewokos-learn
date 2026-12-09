(() => {
  const links = [...document.querySelectorAll('.toc a[href^="#"]')];
  const sections = [...document.querySelectorAll('main section[id]')];
  const progress = document.querySelector('.reading-progress');
  const mobileToc = document.querySelector('.toc-mobile');

  const setCurrent = (id) => {
    for (const link of links) {
      const active = link.getAttribute('href') === `#${id}`;
      link.classList.toggle('target-current', active);
      if (active) link.setAttribute('aria-current', 'location');
      else link.removeAttribute('aria-current');
    }
  };

  if ('IntersectionObserver' in window && sections.length) {
    const visible = new Map();
    const observer = new IntersectionObserver((entries) => {
      for (const entry of entries) {
        if (entry.isIntersecting) visible.set(entry.target.id, entry.intersectionRatio);
        else visible.delete(entry.target.id);
      }
      let bestId = null;
      let bestRatio = -1;
      for (const [id, ratio] of visible) {
        if (ratio > bestRatio) {
          bestId = id;
          bestRatio = ratio;
        }
      }
      if (bestId) setCurrent(bestId);
    }, { rootMargin: '-12% 0px -66% 0px', threshold: [0, 0.05, 0.25, 0.5, 1] });
    sections.forEach((section) => observer.observe(section));
  }

  let scheduled = false;
  const updateProgress = () => {
    scheduled = false;
    const root = document.documentElement;
    const available = root.scrollHeight - root.clientHeight;
    if (progress) progress.value = available > 0 ? Math.min(1, root.scrollTop / available) : 1;
  };
  const onScroll = () => {
    if (scheduled) return;
    scheduled = true;
    requestAnimationFrame(updateProgress);
  };
  document.addEventListener('scroll', onScroll, { passive: true });
  updateProgress();

  for (const link of links) {
    link.addEventListener('click', () => {
      setCurrent(link.getAttribute('href').slice(1));
      if (mobileToc && mobileToc.contains(link)) mobileToc.removeAttribute('open');
    });
  }
})();
