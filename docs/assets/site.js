const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');
const modes = document.querySelector('.modes');
const buttons = modes.querySelectorAll('button');
const gallery = modes.nextElementSibling;
const screenshots = gallery.querySelectorAll('figure');
let current = 0;
const tip = document.createElement('div');
tip.className = 'tip';
tip.id = 'tip';
function closeTip() {
  const active = gallery.querySelector('[aria-expanded=true]');
  if (!active) return;
  active.setAttribute('aria-expanded', 'false');
  active.removeAttribute('aria-describedby');
  tip.remove();
}
gallery.querySelectorAll('.points').forEach(points => {
  points.querySelectorAll('button').forEach(point => {
    point.setAttribute('aria-label', point.querySelector('b').textContent);
    point.setAttribute('aria-expanded', 'false');
    const content = [...point.childNodes];
    point.replaceChildren();
    point.addEventListener('click', () => {
      const open = point.getAttribute('aria-expanded') === 'true';
      closeTip();
      if (open) return;
      point.setAttribute('aria-expanded', 'true');
      point.setAttribute('aria-describedby', tip.id);
      tip.replaceChildren(...content);
      points.after(tip);
      const { left, top } = point.style;
      tip.style.setProperty('--x', left);
      tip.style.setProperty('--y', top);
      tip.classList.toggle('above', parseFloat(top) >= 50);
    });
  });
  points.hidden = false;
});
document.addEventListener('click', event => { if (!event.target.closest('.points, .tip')) closeTip(); });
document.addEventListener('keydown', event => { if (event.key === 'Escape') closeTip(); });
gallery.addEventListener('focusout', event => { if (event.relatedTarget && !event.relatedTarget.closest('.points')) closeTip(); });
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
    closeTip();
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

const route = document.querySelector('.route');
const stages = route.querySelectorAll('button');
const steps = document.querySelectorAll('#start li');
function selectStage(index) {
  stages.forEach((stage, i) => {
    stage.setAttribute('aria-pressed', i === index);
    steps[i].classList.toggle('active', i === index);
  });
}
stages.forEach((stage, index) => {
  steps[index].id = `step-${index}`;
  stage.setAttribute('aria-describedby', steps[index].id);
  stage.addEventListener('click', () => selectStage(index));
});
selectStage(0);
route.hidden = false;

const reveal = new IntersectionObserver(entries => {
  for (const entry of entries) {
    if (!entry.isIntersecting) continue;
    reveal.unobserve(entry.target);
    if (!reducedMotion.matches && entry.boundingClientRect.top > 40) {
      entry.target.animate({ opacity: [0.25, 1], transform: ['translateY(18px)', 'none'] },
        { duration: 460, easing: 'ease-out' });
    }
  }
});
document.querySelectorAll('.split').forEach(section => reveal.observe(section));

const audio = document.querySelector('audio');
const sample = document.querySelector('.sample');
const filename = document.querySelector('.filename');
const presets = document.querySelectorAll('[data-speed]');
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
  presets.forEach(button => button.setAttribute('aria-pressed', button.dataset.speed === speed.value));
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

function loadTrack(file) {
  audio.pause();
  if (audio.src.startsWith('blob:')) URL.revokeObjectURL(audio.src);
  sample.setAttribute('aria-pressed', !file);
  filename.hidden = !file;
  filename.textContent = file?.name || '';
  error.hidden = true;
  transport.hidden = false;
  seek.value = 0;
  seek.disabled = true;
  paintSlider(seek);
  time.textContent = '0:00';
  audio.src = file ? URL.createObjectURL(file) : audio.dataset.sample;
  applySpeed();
}

if ('preservesPitch' in audio) {
  document.querySelector('nav a[href="#demo"]').hidden = false;
  document.querySelector('#demo').hidden = false;
  document.querySelector('[type=file]').addEventListener('change', event => {
    const file = event.target.files[0];
    if (!file) return;
    loadTrack(file);
    event.target.value = '';
  });
  sample.addEventListener('click', () => loadTrack());
  audio.addEventListener('loadedmetadata', () => {
    seek.disabled = false;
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
    connectSpectrum();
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
  function applyVolume() {
    audio.volume = volume.valueAsNumber / 100;
    paintSlider(volume);
  }
  volume.addEventListener('input', applyVolume);
  applyVolume();
  speed.addEventListener('input', applySpeed);
  document.querySelectorAll('.slider input').forEach(input => {
    input.addEventListener('pointermove', event => {
      if (event.buttons & 1) input.parentElement.classList.add('dragging');
    });
    input.addEventListener('lostpointercapture', () => input.parentElement.classList.remove('dragging'));
  });
  function setSpeed(value) {
    speed.value = value;
    applySpeed();
  }
  speed.addEventListener('dblclick', () => setSpeed(100));
  presets.forEach(button => button.addEventListener('click', () => setSpeed(button.dataset.speed)));
  loadTrack();
}

// The static history and download link still work if GitHub rate-limits this visitor.
const releasesURL = 'https://github.com/lonegore/VSTConnector/releases';
async function releaseHistory() {
  const response = await fetch('https://api.github.com/repos/lonegore/VSTConnector/releases?per_page=10');
  if (!response.ok) return;
  const releases = (await response.json()).filter(release =>
    !release.prerelease && !release.draft && /^v\d+\.\d+\.\d+$/.test(release.tag_name));
  if (!releases.length) return;
  const language = document.documentElement.lang === 'ru' ? 1 : 0;
  document.querySelector('.releases').replaceChildren(...releases.slice(0, 3).map(release => {
    const link = document.createElement('a');
    link.href = `${releasesURL}/tag/${release.tag_name}`;
    const version = document.createElement('em');
    version.textContent = release.tag_name;
    const headings = [...(release.body || '').matchAll(/^### (.+)$/gm)];
    link.append(version, headings[language]?.[1] || release.name || 'VST Connector');
    return link;
  }));
}
releaseHistory().catch(() => {});

async function latestRelease() {
  const response = await fetch('https://api.github.com/repos/lonegore/VSTConnector/releases/latest');
  if (!response.ok) return;
  const release = await response.json();
  if (!/^v\d+\.\d+\.\d+$/.test(release.tag_name)) return;
  const zip = `VST-Connector-${release.tag_name.slice(1)}-x64.zip`;
  if (!release.assets.some(asset => asset.name === zip && asset.state === 'uploaded')) return;
  document.querySelector('.download').href =
    `${releasesURL}/download/${release.tag_name}/${zip}`;
  document.querySelector('.version span').textContent = release.tag_name;
}
latestRelease().catch(() => {});

const spectrum = document.querySelector('.spectrum');
const bars = spectrum.getContext('2d');
let context, analyser, bins, level = 0;
function connectSpectrum() {
  if (!window.AudioContext) return;
  try {
    if (!context) {
      context = new AudioContext();
      analyser = context.createAnalyser();
      analyser.fftSize = 1024;
      analyser.smoothingTimeConstant = .72;
      bins = new Uint8Array(analyser.frequencyBinCount);
      const source = context.createMediaElementSource(audio);
      source.connect(context.destination);
      source.connect(analyser);
    }
    if (context.state === 'suspended') context.resume();
  } catch {
    // Keep native playback on browsers without media element analysis.
    analyser = null;
  }
}
function drawSpectrum() {
  const w = spectrum.clientWidth, h = spectrum.clientHeight;
  bars.clearRect(0, 0, w, h);
  const count = Math.floor(w / 5);
  for (let i = 0; i < count; ++i) {
    const bin = Math.round(2 * Math.pow(110, i / count));
    const value = level ? bins[bin] / 255 : 0;
    const height = 2 + value * value * (h - 4);
    bars.fillStyle = value > .12 ? '#a9cb38' : '#596435';
    bars.fillRect(i * 5 + 1, (h - height) / 2, 3, height);
  }
}
const canvas = document.querySelector('.hero canvas');
const ctx = canvas.getContext('2d');
const motion = document.querySelector('.motion');
let phase = 0, lastFrame = 0, frame;
let visible = false, playerVisible = false;
let enabled = !reducedMotion.matches;
function resizeWave(target, brush, draw) {
  const scale = Math.min(devicePixelRatio, 2);
  target.width = target.clientWidth * scale;
  target.height = target.clientHeight * scale;
  brush.scale(scale, scale);
  draw();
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
  const amplitude = Math.min(h * .32, w * edge * .94) * (1 + level * .55);
  for (let x = 0; x < w * edge; x += 5) {
    for (const side of [0, 1]) {
      const t = x + side * 47;
      const envelope = .48 + .25 * Math.sin(t / 32 - phase) - .22 * Math.sin(t / 13 + phase * .7);
      const energy = level ? bins[2 + (x / 5) % 120] / 255 : 0;
      const peak = 2 + amplitude * envelope * (.25 + .75 * Math.abs(Math.sin(t * .83 + phase * .55)) + energy * .4);
      ctx.fillRect(side ? w - x - 2 : x, mid - peak, 2, peak * 2);
    }
  }
}
function animateWave(now) {
  if (now - lastFrame >= 1000 / 30) {
    phase += Math.min(now - lastFrame, 60) * .0012;
    lastFrame = now;
    if (analyser && !audio.paused) {
      analyser.getByteFrequencyData(bins);
      level = bins.reduce((sum, value) => sum + value, 0) / bins.length / 128;
    }
    if (visible) drawWave();
    if (playerVisible) drawSpectrum();
  }
  frame = requestAnimationFrame(animateWave);
}
function updateMotion() {
  motion.setAttribute('aria-pressed', enabled);
  document.body.classList.toggle('moving', enabled);
  cancelAnimationFrame(frame);
  if (!enabled || audio.paused) {
    level = 0;
    drawSpectrum();
    drawWave();
  }
  if (enabled && (visible || (playerVisible && !audio.paused)) && !document.hidden)
    frame = requestAnimationFrame(animateWave);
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
audio.addEventListener('play', updateMotion);
audio.addEventListener('pause', updateMotion);
new ResizeObserver(() => resizeWave(canvas, ctx, drawWave)).observe(canvas);
new ResizeObserver(() => resizeWave(spectrum, bars, drawSpectrum)).observe(spectrum);
const visibility = new IntersectionObserver(entries => {
  for (const entry of entries) {
    if (entry.target === canvas) visible = entry.isIntersecting;
    else playerVisible = entry.isIntersecting;
  }
  updateMotion();
});
visibility.observe(canvas);
visibility.observe(spectrum);
