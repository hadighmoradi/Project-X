const root = document.documentElement;
const motion = matchMedia('(prefers-reduced-motion: reduce)');
const themeButtons = document.querySelectorAll('.theme-btn');
function applyTheme(theme) {
  root.dataset.theme = theme;
  document.querySelector('meta[name="theme-color"]').content = getComputedStyle(root).getPropertyValue('--bg').trim();
  for (const button of themeButtons) {
    const selected = button.dataset.theme === theme;
    button.classList.toggle('active', selected);
    button.setAttribute('aria-pressed', String(selected));
  }
}
try {
  const saved = localStorage.getItem('project-x-theme');
  if (['dark','light','cyber'].includes(saved)) applyTheme(saved);
} catch {}
for (const button of themeButtons) {
  button.addEventListener('click', () => {
    applyTheme(button.dataset.theme);
    try { localStorage.setItem('project-x-theme', root.dataset.theme); } catch {}
  });
}
const menu = document.querySelector('.menu');
const links = document.querySelector('.links');
function toggleMenu(open) {
  links.classList.toggle('open', open);
  menu.setAttribute('aria-expanded', String(open));
}
menu.addEventListener('click', () => toggleMenu(!links.classList.contains('open')));
document.addEventListener('click', event => {
  if (!menu.contains(event.target)) toggleMenu(false);
});
document.addEventListener('keydown', event => {
  if (event.key === 'Escape' && links.classList.contains('open')) {
    toggleMenu(false);
    menu.focus();
  }
});

const progress = document.querySelector('.progress-bar');
function updateProgress() {
  progress.style.width = 100 * scrollY / Math.max(1, root.scrollHeight - innerHeight) + '%';
}
window.addEventListener('scroll', updateProgress, { passive: true });
window.addEventListener('resize', updateProgress);
updateProgress();

const heading = document.querySelector('.cursor');
const banner = document.querySelector('.banner');
const glow = document.querySelector('.mouse-glow');
if (!motion.matches) {
  const title = heading.textContent;
  let index = 0;
  function typeTitle() {
    heading.textContent = title.slice(0, ++index);
    if (index < title.length) setTimeout(typeTitle, 78);
  }
  typeTitle();
  banner.addEventListener('pointermove', event => {
    const box = banner.getBoundingClientRect();
    glow.style.left = event.clientX - box.left + 'px';
    glow.style.top = event.clientY - box.top + 'px';
    glow.style.opacity = '1';
  });
  banner.addEventListener('pointerleave', () => glow.style.opacity = '0');
}

for (const button of document.querySelectorAll('.copy-btn')) {
  button.addEventListener('click', async () => {
    const snippet = button.closest('.code-window').querySelector('pre');
    try {
      await navigator.clipboard.writeText(snippet.textContent);
      button.textContent = 'Copied!';
      button.classList.add('copied');
    } catch {
      const selection = window.getSelection();
      selection.selectAllChildren(snippet);
      button.textContent = 'Selected';
    }
    setTimeout(() => {
      button.classList.remove('copied');
      button.textContent = 'Copy';
    }, 2000);
  });
}
