const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');
const modes = document.querySelector('.modes');
const buttons = modes.querySelectorAll('button');
const gallery = modes.nextElementSibling;
const screenshots = gallery.querySelectorAll('figure');
let current = 0;
function positionHighlight() {
  const button = buttons[current];
  modes.style.setProperty('--x', `${button.offsetLeft}px`);
  modes.style.setProperty('--y', `${button.offsetTop}px`);
  modes.style.setProperty('--width', `${button.offsetWidth}px`);
  modes.style.setProperty('--height', `${button.offsetHeight}px`);
}
modes.hidden = false;
new ResizeObserver(positionHighlight).observe(modes);
buttons.forEach((button, index) => {
  button.addEventListener('click', () => {
    if (index === current) return;
    const previous = screenshots[current];
    const next = screenshots[index];
    const direction = Math.sign(index - current);
    const height = gallery.getBoundingClientRect().height;
    current = index;
    modes.classList.add('ready');
    positionHighlight();
    gallery.getAnimations({ subtree: true }).forEach(animation => animation.cancel());
    buttons.forEach((item, i) => {
      item.setAttribute('aria-pressed', i === index);
      screenshots[i].hidden = i !== index;
      screenshots[i].inert = i !== index;
    });
    if (reducedMotion.matches) return;

    // The APO screenshot is taller, so move the following sections with it.
    const timing = { duration: 280, easing: 'cubic-bezier(.22,.7,.25,1)' };
    gallery.animate({ height: [`${height}px`, `${gallery.offsetHeight}px`] }, timing);
    previous.hidden = false;
    previous.animate({
      transform: ['none', `translateX(${-direction * 6}%)`], opacity: [1, 0]
    }, timing).onfinish = () => { if (previous.inert) previous.hidden = true; };
    next.animate({
      transform: [`translateX(${direction * 6}%)`, 'none'], opacity: [0, 1]
    }, timing);
  });
});

const audio = document.querySelector('audio');
const speed = document.querySelector('#speed');
const transport = document.querySelector('.transport');
const play = transport.querySelector('.play');
const seek = document.querySelector('#seek');
const volume = transport.querySelector('.volume input');
const time = transport.querySelector('.time');
const error = document.querySelector('.player [role=alert]');
const format = new Intl.NumberFormat(document.documentElement.lang, { minimumFractionDigits: 2 });
function paintSlider(input) {
  const percent = (input.valueAsNumber - input.min) * 100 / (input.max - input.min);
  input.parentElement.style.setProperty('--position', `${percent}%`);
}
function applySpeed() {
  const rate = speed.valueAsNumber / 100;
  paintSlider(speed);
  document.querySelector('output').value = `${format.format(rate)}×`;
  speed.setAttribute('aria-valuetext', document.querySelector('output').value);
  audio.preservesPitch = false;
  audio.defaultPlaybackRate = audio.playbackRate = rate;
}
function clock(seconds) {
  return `${Math.floor(seconds / 60)}:${String(Math.floor(seconds % 60)).padStart(2, '0')}`;
}
function updateTime() {
  if (!Number.isFinite(audio.duration) || audio.duration <= 0) return;
  seek.max = audio.duration;
  seek.value = audio.currentTime;
  paintSlider(seek);
  time.textContent = `${clock(audio.currentTime)} / ${clock(audio.duration)}`;
  seek.setAttribute('aria-valuetext', time.textContent);
}
function updatePlay() {
  play.classList.toggle('playing', !audio.paused);
  play.setAttribute('aria-label', audio.paused ? play.dataset.play : play.dataset.pause);
}

if ('preservesPitch' in audio) {
  document.querySelector('nav a[href="#demo"]').hidden = false;
  document.querySelector('#demo').hidden = false;
  document.querySelector('[type=file]').addEventListener('change', event => {
    const file = event.target.files[0];
    if (!file) return;
    error.hidden = true;
    document.querySelector('.filename').textContent = file.name;
    audio.pause();
    transport.hidden = true;
    if (audio.src) URL.revokeObjectURL(audio.src);
    audio.src = URL.createObjectURL(file);
    applySpeed();
  });
  audio.addEventListener('loadedmetadata', () => {
    transport.hidden = false;
    updatePlay();
    updateTime();
  });
  audio.addEventListener('error', () => {
    transport.hidden = true;
    error.hidden = false;
  });
  play.addEventListener('click', () => {
    if (!audio.paused) return audio.pause();
    error.hidden = true;
    audio.play().catch(err => { if (err.name !== 'AbortError') error.hidden = false; });
  });
  audio.addEventListener('play', updatePlay);
  audio.addEventListener('pause', updatePlay);
  audio.addEventListener('timeupdate', updateTime);
  audio.addEventListener('durationchange', updateTime);
  seek.addEventListener('input', () => {
    audio.currentTime = seek.valueAsNumber;
    updateTime();
  });
  volume.addEventListener('input', () => {
    audio.volume = volume.valueAsNumber / 100;
    paintSlider(volume);
  });
  paintSlider(volume);
  speed.addEventListener('input', applySpeed);
  document.querySelectorAll('.slider input').forEach(input => {
    input.addEventListener('pointermove', event => {
      if (event.buttons & 1) input.parentElement.classList.add('dragging');
    });
    input.addEventListener('lostpointercapture', () => input.parentElement.classList.remove('dragging'));
  });
  function resetSpeed() {
    speed.value = 100;
    applySpeed();
  }
  speed.addEventListener('dblclick', resetSpeed);
  document.querySelector('.reset').addEventListener('click', resetSpeed);
  applySpeed();
}

// Keep the direct link to the tested ZIP if GitHub's API is unavailable.
async function latestRelease() {
  const response = await fetch('https://api.github.com/repos/lonegore/VSTConnector/releases/latest');
  if (!response.ok) return;
  const release = await response.json();
  if (!/^v\d+\.\d+\.\d+$/.test(release.tag_name)) return;
  const zip = `VST-Connector-${release.tag_name.slice(1)}-x64.zip`;
  if (!release.assets.some(asset => asset.name === zip && asset.state === 'uploaded')) return;
  document.querySelector('.download').href =
    `https://github.com/lonegore/VSTConnector/releases/download/${release.tag_name}/${zip}`;
  document.querySelector('.version span').textContent = release.tag_name;
}
latestRelease().catch(() => {});

const canvas = document.querySelector('canvas');
const ctx = canvas.getContext('2d');
const motion = document.querySelector('.motion');
let phase = 0, lastFrame = 0, frame;
let visible = false;
let enabled = !reducedMotion.matches;
function resizeWave() {
  const scale = Math.min(devicePixelRatio, 2);
  canvas.width = canvas.clientWidth * scale;
  canvas.height = canvas.clientHeight * scale;
  ctx.scale(scale, scale);
  drawWave();
}
function drawWave() {
  const w = canvas.clientWidth, h = canvas.clientHeight;
  const edge = Math.max(.13, (w - 620) / (2 * w));
  ctx.clearRect(0, 0, w, h);
  const ink = ctx.createLinearGradient(0, 0, w, 0);
  for (const x of [0, 1]) {
    ink.addColorStop(x, '#a9cb3870');
    ink.addColorStop(x ? 1 - edge * .32 : edge * .32, '#a9cb38b0');
    ink.addColorStop(x ? 1 - edge : edge, '#a9cb3800');
  }
  ctx.fillStyle = ink;
  const mid = h * (w < 720 ? .24 : .39);
  const amplitude = Math.min(h * .32, w * edge * .94);
  for (let x = 0; x < w * edge; x += 5) {
    for (const side of [0, 1]) {
      const t = x + side * 47;
      const envelope = .48 + .25 * Math.sin(t / 32 - phase) - .22 * Math.sin(t / 13 + phase * .7);
      const peak = 2 + amplitude * envelope * (.25 + .75 * Math.abs(Math.sin(t * .83 + phase * .55)));
      ctx.fillRect(side ? w - x - 2 : x, mid - peak, 2, peak * 2);
    }
  }
}
function animateWave(now) {
  if (now - lastFrame >= 1000 / 30) {
    phase += Math.min(now - lastFrame, 60) * .0012;
    lastFrame = now;
    drawWave();
  }
  frame = requestAnimationFrame(animateWave);
}
function updateMotion() {
  motion.setAttribute('aria-pressed', enabled);
  cancelAnimationFrame(frame);
  if (enabled && visible && !document.hidden) frame = requestAnimationFrame(animateWave);
}
motion.hidden = false;
motion.addEventListener('click', () => {
  enabled = !enabled;
  updateMotion();
});
reducedMotion.addEventListener('change', () => {
  enabled = !reducedMotion.matches;
  updateMotion();
});
document.addEventListener('visibilitychange', updateMotion);
new ResizeObserver(resizeWave).observe(canvas);
new IntersectionObserver(([entry]) => {
  visible = entry.isIntersecting;
  updateMotion();
}).observe(canvas);
