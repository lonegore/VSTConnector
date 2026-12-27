const modes = document.querySelector('.modes');
const buttons = modes.querySelectorAll('button');
const screenshots = document.querySelectorAll('#features figure');
modes.hidden = false;
buttons.forEach((button, index) => {
  button.addEventListener('click', () => {
    buttons.forEach((item, i) => {
      item.setAttribute('aria-pressed', i === index);
      screenshots[i].hidden = i !== index;
    });
  });
});

const audio = document.querySelector('audio');
const speed = document.querySelector('#speed');
const error = document.querySelector('.player [role=alert]');
const format = new Intl.NumberFormat(document.documentElement.lang, { minimumFractionDigits: 2 });
function applySpeed() {
  const rate = speed.valueAsNumber / 100;
  document.querySelector('output').value = `${format.format(rate)}×`;
  audio.preservesPitch = false;
  audio.defaultPlaybackRate = audio.playbackRate = rate;
}

if ('preservesPitch' in audio) {
  document.querySelector('nav a[href="#demo"]').hidden = false;
  document.querySelector('#demo').hidden = false;
  document.querySelector('[type=file]').addEventListener('change', event => {
    const file = event.target.files[0];
    if (!file) return;
    error.hidden = true;
    if (audio.src) URL.revokeObjectURL(audio.src);
    audio.src = URL.createObjectURL(file);
    applySpeed();
  });
  audio.addEventListener('error', () => { error.hidden = false; });
  speed.addEventListener('input', applySpeed);
  document.querySelector('.player button').addEventListener('click', () => {
    speed.value = 100;
    applySpeed();
  });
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

// Draw a static waveform at the display's resolution, only on resize.
const canvas = document.querySelector('canvas');
function drawWave() {
  const w = canvas.clientWidth, h = canvas.clientHeight;
  const scale = Math.min(devicePixelRatio, 2);
  canvas.width = w * scale;
  canvas.height = h * scale;
  const ctx = canvas.getContext('2d');
  ctx.scale(scale, scale);
  const edge = Math.max(0.06, (w - 760) / (2 * w));
  const ink = ctx.createLinearGradient(0, 0, w, 0);
  for (const x of [0, 1]) {
    ink.addColorStop(x, '#b2d53f66');
    ink.addColorStop(x ? 1 - edge * .42 : edge * .42, '#b2d53fbd');
    ink.addColorStop(x ? 1 - edge : edge, '#b2d53f00');
  }
  ctx.fillStyle = ink;
  const mid = h * .39;
  const amplitude = Math.min(h * .32, w * edge * .94);
  for (let x = 0; x < w; x += 5) {
    const t = x < w / 2 ? x : w - x + 47;
    const envelope = .48 + .25 * Math.sin(t / 32) - .22 * Math.sin(t / 13);
    const peak = 2 + amplitude * envelope * (.25 + .75 * Math.abs(Math.sin(t * .83)));
    ctx.fillRect(x, mid - peak, 2, peak * 2);
  }
}
new ResizeObserver(drawWave).observe(canvas);
