// All devices, plugins and meters here are examples. Nothing leaves this page.
const preview = document.querySelector('.preview');
const app = preview.querySelector('.vc');
const dialog = preview.querySelector('dialog');
const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');
const ru = document.documentElement.lang === 'ru';
const t = (en, russian) => ru ? russian : en;
const number = (value, digits = 1) => value.toFixed(digits).replace('.', t('.', ','));
const ms = t('ms', 'мс'), seconds = t('s', 'с'), hz = t('Hz', 'Гц');
const tabs = [t('Via cable', 'Через кабель'), t('Cable-free', 'Без кабеля'), 'ASIO', t('Voice speed', 'Скорость голоса')];
const inputs = ['Studio USB Microphone', 'Headset Microphone', 'Line In'];
const baseOutputs = ['Line 1 (Virtual Audio Cable)', 'Studio Headphones', 'USB Speakers'];
let outputs;
const profileLabel = t('Profile', 'Профиль');
const start = t('Start', 'Запустить'), stop = t('Stop', 'Остановить');
const settings = t('Settings', 'Настройки'), profiles = t('Profiles…', 'Профили…');
const close = t('Close', 'Закрыть'), remove = t('Remove', 'Удалить');
const input = t('Input', 'Вход'), output = t('Output', 'Выход');
const devices = t('Audio devices', 'Аудиоустройства');
const virtualCable = t('Virtual cable', 'Виртуальный кабель');
const cablePage = 4;
const tabIndex = () => page === cablePage ? 0 : page;
const soundSettings = t('Windows sound settings…', 'Параметры звука Windows…');
const plugins = t('Plugins', 'Плагины'), folders = t('Folders', 'Папки');
const builtIn = t('Built-in', 'Встроенные');
const compressor = t('Compressor', 'Компрессор'), equalizer = t('Equalizer', 'Эквалайзер'), limiter = t('Limiter', 'Лимитер');
const builtins = [compressor, equalizer, limiter];
const catalog = {
  [builtIn]: builtins,
  Acme: ['Air', 'Echo Remover', 'Clarity', 'Voice Comp'],
  'Blue Hill': ['Noise Gate', 'Tone EQ', 'De-Esser', 'Studio Limiter'],
  Contoso: ['Tape Colour', 'Overdrive', 'Guitar Amp', 'Cabinet'],
  Fabrikam: ['Stereo Delay', 'Room Reverb', 'Chorus', 'Tremolo'],
  Northwind: ['Bus Comp', 'Dynamic EQ', 'Plate Reverb', 'Stereo Width', 'Transient Shaper'],
  Tailspin: ['Phaser', 'Bright EQ', 'Gain', 'Echo'],
  Wingtip: ['Vintage Amp', 'Pan', 'Filter', 'Hall'],
  Zenith: ['Bus Limiter', 'Bass EQ', 'Doubler', 'Spring']
};
const names = Object.values(catalog).flat();
const outputEffects = ['Tone EQ', 'Bus Comp', 'Stereo Width', 'Studio Limiter'];
const presets = {
  'Voice chat': ['Noise Gate', 'De-Esser', 'Voice Comp'],
  Music: outputEffects,
  Guitar: ['Noise Gate', 'Overdrive', 'Guitar Amp', 'Cabinet', 'Stereo Delay', 'Room Reverb'],
  Discord: builtins,
  Browser: [equalizer],
  [t('No profile', 'Без профиля')]: []
};
const effect = name => ({ name, on: name !== 'Tape Colour', mix: 100, gain: 0 });
const rack = (profile = 'Voice chat') => ({
  profile: Object.keys(presets).indexOf(profile), chains: Object.values(presets).map(list => list.map(effect)), bypass: false
});
const device = (out, index = 0, profile = out ? 'Music' : 'Voice chat') => {
  return { ...rack(profile), out, index, enabled: !out, folded: out };
};
const layouts = [
  [['audio', 'monitor'], ['chain'], ['catalog']],
  [['apo', 'monitor'], ['catalog']],
  [['asio'], ['chain'], ['catalog']],
  [['voice'], ['signal', 'monitor']],
  [['cables'], ['mix', 'engine']]
];
let pages, page, muted, preferences;
function reset() {
  pages = layouts.map((columns, i) => ({
    columns: columns.map(col => [...col]), run: i !== 0, listen: false,
    fields: { monitor: 1, level: -18, rate: 1, buffer: 2, send: 0, guitar: 0, source: 0 },
    query: '', expanded: new Set([builtIn])
  }));
  pages[0].rack = rack();
  Object.assign(pages[1], { devices: [
    { ...device(false, 1, 'Discord'), app: true }, device(false), device(true, 1)
  ], selected: 0 });
  pages[2].rack = rack('Guitar');
  pages[2].fields.buffer = 1;
  pages[2].fields.send = 1;
  pages[2].fields.guitar = -6;
  pages[3].sources = [
    { speed: 80, limit: 2, sensitivity: 0, run: true, delay: .39 },
    { speed: 90, limit: 10, sensitivity: 0, run: false, delay: 0 }
  ];
  Object.assign(pages[cablePage], {
    devices: [cable('Discord', 1), cable('Browser', 2, -6), cable('Music', 3, -12)], selected: 0,
    engine: { ...enginePresets[0] }, draft: { ...enginePresets[0] }
  });
  updateOutputs();
  muted = false;
  preferences = {};
  page = 0;
  app.className = 'vc';
  render();
}
const active = () => pages[page];
const currentRack = () => page === 1 ? active().devices[active().selected] : active().rack;
const chain = (r = currentRack()) => r.chains[r.profile];
const effectList = () => app.querySelector(page === 1 ? '.device.selected .fx-list' : '.fx-list');
const voice = () => pages[3].sources[pages[3].fields.source];
const running = () => page === cablePage ? active().devices.some(c => c.enabled && c.application && !c.muted)
  : page === 3 ? voice().run : active().run;
const rates = [44100, 48000, 96000];
const buffers = () => page === 2 ? [64, 128, 256, 512, 1024] : [120, 240, 480, 960, 1920];
const duration = samples => `${number(samples * 1000 / rates[active().fields.rate])} ${ms}`;
const rateLabel = rate => `${Math.floor(rate / 1000)} ${String(rate).slice(-3)} ${hz}`;
const format = name => builtins.includes(name) ? 'DSP'
  : ['Plate Reverb', 'Transient Shaper', 'Chorus', 'Doubler', 'Vintage Amp'].includes(name) ? 'VST3' : 'VST2';

function button(action, text, label = '', extra = '') {
  return `<button type="button" data-action="${action}" ${label ? `title="${label}" aria-label="${label}"` : ''} ${extra}>${text}</button>`;
}
const escapeText = text => String(text).replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('"', '&quot;');
const pressed = value => `aria-pressed="${value}"`;
const disabled = value => value ? 'disabled' : '';
function select(id, label, options, value = active().fields[id] ?? 0, lock = false, unavailable = []) {
  return `<label class="field">${label}<select data-field="${id}" ${disabled(lock)}>
    ${options.map((name, i) => `<option ${i === value ? 'selected' : ''} ${disabled(unavailable.includes(i))}>${escapeText(name)}</option>`).join('')}
  </select></label>`;
}
function check(id, label, value) {
  return `<label class="check"><input type="checkbox" data-field="${id}" ${value ? 'checked' : ''}>${label}</label>`;
}
function readout(id, value) {
  if (id === 'balance') return value ? `${value < 0 ? 'L' : 'R'} ${Math.abs(value)}%` : '0';
  if (id === 'speed') return `${number(value / 100, 2)}×`;
  if (id === 'limit') return `${value} ${seconds}`;
  if (id === 'mix' || id === 'compression') return `${value}%`;
  return `${value > 0 ? '+' : ''}${value} dB`;
}
function range(id, label, value, min, max, resetValue, lock = false) {
  return `<label class="control ${id}">${label}
    <span class="slider" style="--position:${100 * (value - min) / (max - min)}%">
      <input type="range" data-field="${id}" min="${min}" max="${max}" value="${value}" data-reset="${resetValue}"
        aria-label="${label || t('Monitor volume', 'Громкость мониторинга')}" aria-valuetext="${readout(id, value)}" ${disabled(lock)}>
    </span><span class="reading">${readout(id, value)}</span></label>`;
}
function meter(unit = 'dBFS') {
  const on = running() && !muted;
  return `<div class="meter ${on ? 'live' : ''}"><i></i>${on ? '−12.0' : '−∞'} ${unit}</div>`;
}
const icons = {
  minimize: 'M3.5 8h9',
  maximize: 'M3.5 3.5h9v9h-9z',
  restore: 'M3 5.5h7.5V13H3zM5.5 5.5V3H13v7.5h-2.5',
  close: 'M3.8 3.8l8.4 8.4M12.2 3.8l-8.4 8.4',
  fold: 'M6 4l4 4-4 4',
  devicePower: 'M8 .5v7M11.835 3.13a6.6 6.6 0 1 1-7.67 0',
  settings: 'M2 5h4m4 0h8M2 10h10m4 0h2M2 15h4m4 0h8M6 3h4v4H6zM12 8h4v4h-4zM6 13h4v4H6z',
  mute: 'M2 2l16 16M7 4a3 3 0 0 1 6 1v5M7 7v3a3 3 0 0 0 4 3M4 9a6 6 0 0 0 10 5M16 9v2M10 15v3m-3 0h6',
  listen: 'M3 13v-3a7 7 0 0 1 14 0v3M3 11h3v6H3zM14 11h3v6h-3z',
  folder: 'M2 4h6l2 2h8v10H2z',
  power: 'M10 2v8M6 5a7 7 0 1 0 8 0',
  scan: 'M3 8a7 7 0 0 1 13-2l1-3m0 0v5h-5M17 12a7 7 0 0 1-13 2l-1 3m0 0v-5h5',
  search: 'M11 11l6 6M13 8a5 5 0 1 1-10 0 5 5 0 1 1 10 0'
};
const icon = (id, size = 20) => `<svg aria-hidden="true" viewBox="0 0 ${size} ${size}"><path d="${icons[id]}"/></svg>`;
const mute = () => button('mute', icon('mute') + (muted ? t('Unmute', 'Включить звук') : t('Mute', 'Заглушить')), '', pressed(muted));
const run = () => button('run', running() ? stop : start);
const pair = (a, b) => `<div class="pair">${a}${b}</div>`;
function monitor() {
  const { fields, listen } = active();
  return select('monitor', t('Listen on', 'Устройство мониторинга'), outputs, fields.monitor)
    + range('level', '', fields.level, -60, 0, -18)
    + button('listen', icon('listen') + (listen ? stop : t('Listen', 'Прослушать')), '', `${pressed(listen)} ${disabled(!running())}`);
}
function audioPanel(asio) {
  const s = active().fields, lock = running();
  const rate = select('rate', asio ? t('Rate', 'Частота') : t('Sample rate', 'Частота дискретизации'), rates.map(rateLabel), s.rate, lock);
  const buffer = select('buffer', t('Buffer size', 'Размер буфера'), buffers().map(n =>
    `${n}${asio ? '' : t(' samples', ' сэмплов')} (${duration(n)})`), s.buffer, lock);
  const io = select('input', input, asio ? ['2  Instrument', '1  Microphone', '1 / 2  Stereo'] : inputs, s.input, lock)
    + meter() + select('output', output, asio ? ['1 / 2  Left + Right', '3 / 4  Left + Right'] : outputs, s.output, lock) + meter();
  if (!asio) return io + rate + buffer;
  return select('driver', t('ASIO driver', 'Драйвер ASIO'), ['Studio USB ASIO', 'USB Interface ASIO'], s.driver, lock)
    + io + pair(rate, buffer)
    + select('send', t('Send to microphone', 'Вывод в микрофон'), [t('Off', 'Выкл.'), ...inputs], s.send, lock)
    + range('guitar', t('Guitar level', 'Громкость гитары'), s.guitar, -60, 12, 0, !s.send)
    + pair(run(), mute()) + button('diagnostics', t('ASIO diagnostics', 'Диагностика ASIO'));
}
function voiceHint() {
  const speed = voice().speed;
  if (speed === 100) return t('Normal speed and pitch.', 'Обычная скорость и высота голоса.');
  if (speed < 100) return t('Slower and deeper. Pauses reduce the delay.', 'Голос ниже и медленнее. Паузы сокращают отставание.');
  return t('Faster and higher. Initial delay: ', 'Голос выше и быстрее. Запас речи: ') + number(10 - 1000 / speed, 2) + ` ${seconds}.`;
}
function voicePanel() {
  const s = active().fields, v = voice();
  const toggle = s.source ? (v.run ? stop : start) : (v.run ? t('Disable effect', 'Выключить эффект') : t('Enable effect', 'Включить эффект'));
  return select('source', t('Source', 'Источник'), [`APO: ${inputs[0]}`, t('Virtual cable', 'Виртуальный кабель')])
    + (s.source ? pair(select('input', t('Microphone', 'Микрофон'), inputs, s.input, v.run),
      select('output', t('Virtual cable', 'Виртуальный кабель'), outputs, s.output, v.run)) : '')
    + range('speed', tabs[3], v.speed, 75, 125, 100)
    + `<div class="hint">${voiceHint()}</div>`
    + range('limit', t('Slowdown limit', 'Предел при замедлении'), v.limit, 1, 30, 10)
    + range('sensitivity', t('Sensitivity', 'Чувствительность'), v.sensitivity, -18, 18, 0)
    + `<div class="pair">${button('run', icon('power') + toggle, '', pressed(v.run))}
      ${button('clear', t('Clear queue', 'Сбросить очередь'), '', disabled(!v.delay))}${mute()}</div>`;
}
function signal() {
  const v = voice();
  const state = muted ? t('Muted', 'Заглушено') : !v.run ? t('Stopped', 'Остановлен') : t('Speech', 'Речь');
  return `<div>${state}${meter()}</div>
    <div>${pair(t('Delay', 'Отставание'), `<span>${number(v.delay, 2)} ${seconds}</span>`)}
    <progress max="${v.speed > 100 ? 2 : v.limit}" value="${v.delay}"></progress></div>`;
}

function effects(r = currentRack()) {
  const list = chain(r);
  const count = r.bypass ? 0 : list.filter(fx => fx.on).length;
  return `<div class="chain-head">${t(`Active: ${count} of ${list.length}`, `Активно: ${count} из ${list.length}`)}
    ${check('bypass', t('Bypass all', 'Обойти все'), r.bypass)}</div>
    <div class="fx-list scroll">${list.map((fx, i) => `
      <div class="fx ${fx.on && !r.bypass ? '' : 'off'}" data-fx="${i}">
        ${button('move', '', t('Drag or use Alt + arrows', 'Перетащи или нажми Alt + стрелки') + `: ${fx.name}`)}
        <input type="checkbox" data-field="toggle" aria-label="${fx.name}" ${fx.on ? 'checked' : ''}>
        <span class="fx-name">${fx.name}</span>
        <small>${format(fx.name)}</small>
        ${button('editor', t('Edit', 'Открыть'), `${t('Edit', 'Открыть')} ${fx.name}`)}
        ${button('menu', '•••', `${t('Actions', 'Действия')}: ${fx.name}`)}
      </div>`).join('') || `<p>${t('Use + in Plugins to add an effect.', 'Нажми + в панели «Плагины», чтобы добавить эффект.')}</p>`}</div>
    <div class="chain-foot"><span>${t('Drag a row to change the order', 'Перетащите строку, чтобы изменить порядок')}</span><span><em>↓</em> ${output}</span></div>`;
}
function pluginList() {
  const query = active().query.toLowerCase().trim();
  return Object.entries(catalog).map(([maker, list]) => {
    const matches = list.filter(name => `${maker} ${name} ${format(name)}`.toLowerCase().includes(query));
    if (!matches.length) return '';
    const open = !!query || active().expanded.has(maker);
    return button('maker', `${icon('fold', 16)}${maker}<span>${matches.length}</span>`, '',
      `data-maker="${maker}" aria-expanded="${open}" aria-disabled="${!!query}"`)
      + `<div class="fold-body" ${open ? '' : 'inert'}><div>${matches.map(name =>
        button('add', `${name}<small>${format(name)}</small><em>+</em>`, `${t('Add', 'Добавить')} ${name}`,
          `data-plugin="${name}" draggable="true" ${disabled(!currentRack())}`)).join('')}</div></div>`;
  }).join('') || `<p>${t('No matching plugins', 'Плагины не найдены')}</p>`;
}
function pluginPanel() {
  const search = t('Search by name or maker', 'Поиск по названию или фирме');
  return `<label class="find">${icon('search')}<input type="search" placeholder="${search}" aria-label="${search}"></label>
    <div class="plugin-list scroll">${pluginList()}</div>`
    + pair(button('folders', icon('folder') + `${folders} (2)`), button('scan', icon('scan') + t('Scan', 'Сканировать')));
}
function profileSelect(r = currentRack()) {
  return select('profile', profileLabel, Object.keys(presets), r.profile);
}
const foldLabel = folded => folded ? t('Show effects', 'Показать эффекты') : t('Hide effects', 'Скрыть эффекты');
function apo() {
  const selected = currentRack();
  return active().devices.map((d, i) => `
    <div class="device ${d === selected ? 'selected' : ''}" data-device="${i}">
      <div class="device-head">
        ${button('move-device', '', t('Drag device or use Alt + arrows', 'Перетащи устройство или нажми Alt + стрелки'), disabled(active().devices.length < 2))}
        ${button('fold', icon('fold', 16), foldLabel(d.folded), `aria-expanded="${!d.folded}"`)}
        ${button('power', icon('devicePower', 16), d.app ? 'SFX' : 'APO', pressed(d.enabled))}
        <div class="endpoint">${d.app ? select('endpoint', t('App', 'Прил.'), apps, d.index, false, [0])
          : select('endpoint', d.out ? output : input, d.out ? outputs : inputs, d.index)}
          ${d.enabled ? meter('dB') : ''}</div>
        ${profileSelect(d)}
        ${button('delete-device', icon('close', 16), remove)}
      </div>
      <div class="fold-body" ${d.folded ? 'inert' : ''}><div>
        <div class="apo-info">${d.app ? 'Studio Headphones · SFX' : `48 000 ${hz} · ${t('Channels', 'Каналы')}: 2 · 480 (${number(10)} ${ms})`}</div>${effects(d)}
      </div></div>
    </div>`).join('') || `<p>${t('Add an input or output above.', 'Добавь вход или выход кнопкой сверху.')}</p>`;
}
const addCable = t('Add cable', 'Добавить кабель'), rename = t('Rename', 'Переименовать');
const apply = t('Apply', 'Применить'), cancel = t('Cancel', 'Отмена'), tools = t('Tools', 'Инструменты');
const listenWindows = t('Listen to this device in Windows', 'Прослушивать это устройство в Windows');
const destinations = [t('Keep Windows preference', 'Как в свойствах Windows'), t('Windows default', 'По умолчанию в Windows'), ...baseOutputs.slice(1)];
const apps = [t('Choose app', 'Приложение'), 'Discord.exe', 'chrome.exe', 'Spotify.exe', 'firefox.exe', 'Game.exe', 'obs64.exe'];
const cableRates = [8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000, 128000, 176400, 192000];
const widths = [t('Mono', 'Моно'), t('Stereo', 'Стерео'), '5.1 (6)', '7.1 (8)'];
const enginePresets = [
  { priority: 0, interval: 0, timer: 1, workers: 0 },
  { priority: 1, interval: 0, timer: 2, workers: 0 },
  { priority: 0, interval: 3, timer: 0, workers: 0 }
];
const cable = (name, application = 0, volume = 0) => ({
  name, application, volume, balance: 0, muted: false, enabled: true, folded: true, listen: true,
  destination: 1, vstBuffer: 0, sync: false, frequency: 8, depth: 1, width: 1, routing: 0
});
const selectedCable = () => active().devices[active().selected];
function updateOutputs() {
  const s = pages[cablePage];
  // Keep the selected endpoint when a cable moves, changes name or disappears.
  const next = s.devices.filter(c => c.enabled);
  if (s.endpoints) {
    const remap = index => {
      if (index == null || index < baseOutputs.length) return index;
      const i = next.indexOf(s.endpoints[index - baseOutputs.length]);
      return i < 0 ? 0 : baseOutputs.length + i;
    };
    for (const p of pages) p.fields.monitor = remap(p.fields.monitor);
    for (const p of [pages[0], pages[3]]) p.fields.output = remap(p.fields.output);
    for (const d of pages[1].devices) if (d.out) d.index = remap(d.index);
  }
  s.endpoints = next;
  outputs = [...baseOutputs, ...next.map(c => `${c.name} (Virtual Audio Cable)`)];
}
function cableState(c) {
  if (!c?.enabled) return t('Off', 'Выкл.');
  if (c.muted) return t('Muted', 'Заглушено');
  return c.application ? t('Running', 'Работает') : t('Waiting', 'Ожидает');
}
function cableMeter(c, side = 0) {
  const pan = c.width === 1 ? 1 + Math.min(0, side * c.balance / 100) : 1;
  const live = c.enabled && !c.muted && c.application && pan > 0;
  const db = Math.min(0, -12 + c.volume + 20 * Math.log10(pan));
  return `<span class="meter ${live ? 'live' : ''}" style="--level:${Math.max(0, 1 + db / 72)};--phase:${-.38 * c.application - .09 * side}s">
    ${side ? '' : `${live ? number(db) : '−∞'} dB`}<i></i></span>`;
}
function cableRows() {
  return active().devices.map((c, i) => `
    <div class="device ${i === active().selected ? 'selected' : ''}" data-device="${i}">
      <div class="device-head">
        ${button('move-device', '', t('Drag or use Alt + arrows', 'Перетащи или нажми Alt + стрелки'), disabled(active().devices.length < 2))}
        ${button('cable-fold', icon('fold', 16), t('Windows format', 'Формат Windows'), `aria-expanded="${!c.folded}"`)}
        ${button('cable-power', icon('devicePower', 16), t('Enable cable', 'Включить кабель'), pressed(c.enabled))}
        ${button('select-cable', `<span>${escapeText(c.name)}</span><span>${cableState(c)}</span>${cableMeter(c)}`)}
        ${select('application', t('Application', 'Приложение'), apps, c.application, !c.enabled)}
        ${button('unlink', icon('close', 16), t('Clear app assignment', 'Сбросить привязку приложения'), disabled(!c.application))}
      </div>
      ${c.folded ? '' : formatFields(c)}
    </div>`).join('') || `<p>${t('Use + Add cable to create a device.', 'Нажми «+ Добавить кабель», чтобы создать устройство.')}</p>`;
}
function formatFields(c) {
  return `<div class="pair">${select('frequency', t('Rate', 'Частота'), cableRates.map(rateLabel), c.frequency)}
    ${select('depth', t('Bit depth', 'Битность'), [8, 16, 24, 32], c.depth)}
    ${select('width', t('Channels', 'Каналы'), widths, c.width)}</div>`;
}
function cableMix() {
  const c = selectedCable();
  if (!c) return `<p>${t('No cable selected', 'Нет выбранного кабеля')}</p>`;
  const buffers = [5, 10, 20, 40].filter(n => n * cableRates[c.frequency] <= 2048000);
  return `<strong>${escapeText(c.name)}</strong>
    <div class="stereo">L ${cableMeter(c, -1)} R ${cableMeter(c, 1)}</div>`
    + range('volume', t('Volume', 'Громкость'), c.volume, -60, 12, 0)
    + range('balance', t('Balance', 'Баланс'), c.balance, -100, 100, 0, c.width !== 1)
    + check('listen', listenWindows, c.listen)
    + select('destination', t('Listen on', 'Выход'), destinations, c.destination, !c.listen)
    + pair(select('vstBuffer', t('VST buffer', 'Буфер VST'), [t('Auto (10 ms)', 'Авто (10 мс)'), ...buffers.map(n => `${n} ${ms}`)], c.vstBuffer),
      check('sync', t('Clock sync', 'Синхронизация'), c.sync))
    + pair(button('rename-cable', rename), button('delete-cable', t('Delete', 'Удалить')));
}
function enginePanel() {
  const { engine, draft } = active();
  const same = other => Object.keys(draft).every(k => draft[k] === other[k]);
  const preset = enginePresets.findIndex(same);
  return select('preset', t('Preset', 'Режим'), [t('Default', 'По умолчанию'), t('Audio priority', 'Приоритет аудио'),
    t('Power saving', 'Экономия'), t('Custom', 'Свои настройки')], preset < 0 ? 3 : preset, false, [3])
    + select('priority', t('Priority', 'Приоритет'), [t('Normal', 'Обычный'), 'Audio', 'Pro Audio'], draft.priority)
    + select('interval', t('Processing interval', 'Шаг обработки'), [1, 2, 3, 4].map(n => `${n} ${ms}`), draft.interval)
    + select('timer', t('Timer, µs', 'Таймер, мкс'), [t('System default', 'Системный'), 1000, 500, 250], draft.timer)
    + select('workers', t('Worker threads', 'Рабочие потоки'), [1, 2, 4], draft.workers)
    + pair(button('tools', tools), button('cancel-engine', cancel, '', disabled(same(engine))) + button('apply-engine', apply, '', disabled(same(engine))));
}
function cableMute() {
  const c = selectedCable();
  return button('cable-mute', icon('mute') + (c?.muted ? t('Unmute', 'Вернуть звук') : t('Mute', 'Заглушить')),
    '', `${pressed(!!c?.muted)} ${disabled(!c?.enabled)}`);
}
function selectDevice(target) {
  const row = target.closest('.device');
  if (!row || row.classList.contains('selected')) return;
  app.querySelector('.device.selected')?.classList.remove('selected');
  row.classList.add('selected');
  active().selected = +row.dataset.device;
  if (page === cablePage) {
    app.querySelector('.mix').outerHTML = panel('mix');
    app.querySelector('[data-action=cable-mute]').outerHTML = cableMute();
  } else app.querySelector('.profiles select').selectedIndex = currentRack().profile;
}
app.addEventListener('focusin', event => selectDevice(event.target));
function toggleDevice(btn) {
  const d = currentRack(), row = btn.closest('.device');
  d.folded = !d.folded;
  row.querySelector('.fold-body').inert = d.folded;
  btn.setAttribute('aria-expanded', !d.folded);
  btn.setAttribute('aria-label', btn.title = foldLabel(d.folded));
  if (!d.folded) revealDevice(row);
}
function revealDevice(row) {
  const list = row.parentElement, start = list.scrollTop, top = row.offsetTop;
  const time = performance.now();
  cancelAnimationFrame(list.reveal);
  function scroll(now) {
    const remaining = reducedMotion.matches ? 0 : Math.min(1, Math.max(0, 1 - (now - time) / 150));
    list.scrollTop = top + (start - top) * remaining ** 3;
    if (remaining && list.isConnected) list.reveal = requestAnimationFrame(scroll);
  }
  scroll(time);
}
function panel(id) {
  const panels = {
    cables: [t('Cables', 'Кабели'), cableRows], mix: [t('Cable settings', 'Настройки кабеля'), cableMix],
    engine: [t('Cable engine', 'Движок кабелей'), enginePanel],
    audio: [devices, () => audioPanel(false)], asio: ['ASIO', () => audioPanel(true)],
    monitor: [t('Monitoring', 'Мониторинг'), monitor], apo: [t('Devices and applications', 'Устройства и приложения'), apo],
    voice: [tabs[3], voicePanel], signal: [t('Signal', 'Сигнал'), signal],
    chain: [t('Effect chain', 'Цепочка эффектов'), effects], catalog: [plugins, pluginPanel]
  };
  const [title, content] = panels[id];
  const list = id === 'apo' || id === 'cables';
  return `<div class="panel ${id}${id === 'cables' ? ' apo' : ''}" data-panel="${id}">
    ${button('panel', `<span>${title}</span>`, '', `aria-label="${t('Move panel', 'Переместить панель')}: ${title}"`)}
    ${list ? `<div class="scroll">${content()}</div>` : content()}</div>`;
}
function columnSize(col) {
  const widths = { audio: 296, monitor: page === 3 ? 366 : 296, catalog: 306, asio: 316, signal: 366, mix: 403, engine: 403 };
  return col.every(id => widths[id]) ? `0 0 ${Math.max(...col.map(id => widths[id]))}px` : '1 1 0';
}
function columnsHTML(columns, draw) {
  return columns.map(col => `<div class="column" style="--size:${columnSize(col)}">${col.map(draw).join('')}</div>`).join('');
}
function status() {
  if (page === cablePage) return [`SAR · ${active().engine.interval + 1} ${ms}`, t('Simulation', 'Симуляция')];
  const fields = active().fields;
  const apo = page === 1 || (page === 3 && !fields.source);
  if (apo) return ['Windows APO', t('Devices enabled: ', 'Включено устройств: ') + pages[1].devices.filter(d => d.enabled).length];
  const samples = buffers()[fields.buffer];
  return [page === 2 ? 'ASIO' : 'WASAPI Shared', rateLabel(rates[fields.rate]), `${t('Buffer', 'Буфер')}: ${duration(samples)}`,
    `${t('Plugin latency', 'Задержка плагинов')}: ${number(0)} ${ms}`];
}
function render(direction = 0) {
  settlePanels?.();
  drag = null;
  const cableTurn = (page === cablePage && app.querySelector('.mode-0')) || (page === 0 && app.querySelector('.mode-4'));
  const s = active();
  const scrolls = [...app.querySelectorAll('.column, .scroll')].map(el => el.scrollTop);
  const focus = document.activeElement;
  const focusIndex = [...app.querySelectorAll('button,select,input')].indexOf(focus);
  const manager = page === cablePage;
  const state = manager ? (running() ? t('Running', 'Работает') : t('Idle', 'Ожидание'))
    : !running() ? t('Stopped', 'Остановлен') : muted ? t('Muted', 'Заглушено')
    : page === 1 ? t('Cable-free: Ready', 'Без кабеля: Готов') : t('Running', 'Работает');
  const captions = document.querySelectorAll('.captions figure');
  captions.forEach((fig, i) => fig.hidden = i !== page);
  const language = ru ? '../#features' : 'ru/#features';
  const collapsed = app.classList.contains('collapsed'), wide = app.classList.contains('wide');
  const restore = t('Restore', 'Восстановить');
  app.innerHTML = `
    <div class="titlebar">
      <b>VST Connector</b><span class="state ${running() && (manager || !muted) ? 'on' : ''}">${state}</span>
      ${currentRack() ? `<div class="profiles">${profileSelect()}${button('profiles', profiles)}</div>` : ''}
      ${button('settings', icon('settings') + settings)}
      <div class="window-buttons">
        ${button('collapse', icon(collapsed ? 'restore' : 'minimize', 16), collapsed ? restore : t('Minimize', 'Свернуть'))}
        ${button('expand', icon(wide ? 'restore' : 'maximize', 16), wide ? restore : t('Maximize', 'Развернуть'))}
        ${button('close', icon('close', 16), close)}
      </div>
    </div>
    <div class="tabs">${tabs.map((name, i) => button('tab', name, '', `data-tab="${i}" ${pressed(tabIndex() === i)}`)).join('')}</div>
    <div class="workspace mode-${page}">
      ${page === 0 ? `<div class="apo-tools">${button('cables', '› ' + virtualCable)}${run()}${mute()}${button('sound', soundSettings)}</div>` : ''}
      ${manager ? `<div class="apo-tools">${button('back', t('← Back to effects', '← К обработке'))}
        ${button('add-cable', '＋ ' + addCable, '', disabled(s.devices.length >= 64))}${cableMute()}${button('sound', soundSettings)}</div>` : ''}
      ${page === 1 ? `<div class="apo-tools">${button('add-input', t('＋ Add input', '＋ Добавить вход'))}
        ${button('add-output', t('＋ Add output', '＋ Добавить выход'))}
        ${button('add-app', t('＋ Add application', '＋ Добавить приложение'))}${run()}${mute()}</div>` : ''}
      <div class="board">${columnsHTML(s.columns, panel)}</div>
    </div>
    <div class="status">${[...status(), `${t('Dropouts', 'Пропуски')}: 0`].map(text => `<span>${text}</span>`).join('')}
      <a href="${language}">${ru ? 'RU / EN' : 'EN / RU'}</a></div>`;
  const search = app.querySelector('[type=search]');
  if (search) search.value = s.query;
  if (!direction) {
    app.querySelectorAll('.column, .scroll').forEach((el, i) => el.scrollTop = scrolls[i] || 0);
    if (focusIndex >= 0) {
      const next = app.querySelectorAll('button,select,input')[focusIndex];
      if (next?.dataset.action === focus.dataset.action && next?.dataset.field === focus.dataset.field)
        next.focus({ preventScroll: true });
    }
  } else {
    app.querySelector(manager ? '[data-action=back]' : focus?.dataset.action === 'back' ? '[data-action=cables]' :
      '[data-tab][aria-pressed=true]').focus({ preventScroll: true });
    if (!reducedMotion.matches)
      app.querySelector('.workspace').animate({ opacity: [.3, 1], transform: [`translateX(${direction * (cableTurn ? 18 : 4)}%)`, 'none'] },
        { duration: cableTurn ? 360 : 230, easing: 'cubic-bezier(.22,.7,.25,1)' });
  }
}

function show(title, content, confirm = '') {
  dialog.innerHTML = `<h3 id="vc-title">${title}</h3>${content}
    <div class="dialog-foot">${button('dismiss', confirm ? cancel : close)}${confirm}</div>`;
  if (!dialog.open) dialog.showModal();
}
function editCable(creating) {
  const c = creating ? cable('') : selectedCable();
  show(creating ? addCable : rename, `<form class="options">
    <label class="field">${t('Cable name', 'Название кабеля')}
      <input type="text" required maxlength="63" value="${escapeText(c.name)}" placeholder="Game" autocomplete="off"></label>
    ${creating ? formatFields(c) + check('listen', listenWindows, true)
      + select('destination', t('Listen on', 'Выход'), destinations, 1)
      + check('enabled', t('Enable cable after creation', 'Включить кабель после создания'), true) : ''}
    </form>`, button(creating ? 'create-cable' : 'save-name', creating ? t('Create cable', 'Создать кабель') : rename));
  dialog.querySelector('input').select();
}
dialog.addEventListener('submit', event => {
  event.preventDefault();
  dialog.querySelector('.dialog-foot button:last-child').click();
});
function saveCable(creating) {
  const input = dialog.querySelector('[type=text]');
  const name = input.value.trim(), s = active();
  const duplicate = s.devices.some(c => (creating || c !== selectedCable()) && c.name.toLowerCase() === name.toLowerCase());
  input.setCustomValidity(!name || duplicate ? t('Enter a unique cable name.', 'Введи уникальное название кабеля.') : '');
  if (!input.reportValidity()) return;
  if (creating) {
    const c = cable(name);
    for (const field of dialog.querySelectorAll('[data-field]'))
      c[field.dataset.field] = field.type === 'checkbox' ? field.checked : field.selectedIndex;
    s.selected = s.devices.push(c) - 1;
  } else selectedCable().name = name;
  updateOutputs();
  dialog.close();
  render();
  const row = app.querySelector('.device.selected');
  row.querySelector('[data-action=select-cable]').focus({ preventScroll: true });
  revealDevice(row);
}
function showTools() {
  const c = selectedCable();
  const content = c ? `<strong>${escapeText(c.name)}</strong>
    ${select('routing', t('Channels', 'Каналы'), [t('Stereo', 'Стерео'), t('Swap L/R', 'Поменять L/R'), t('Mix to mono', 'Свести в моно')], c.routing, c.width !== 1)}
    <p>${apps[c.application]} → ${escapeText(c.name)} → ${c.listen ? destinations[c.destination] : t('Monitoring off', 'Прослушивание выключено')}</p>
    <p>${cableState(c)} · ${rateLabel(cableRates[c.frequency])} · ${widths[c.width]}</p>` : '';
  show(tools, `<div class="options">${content}
    <a target="_blank" rel="noopener" href="https://github.com/lonegore/VSTConnector/blob/main/docs/CABLES.md${ru ? '' : '#english'}">${t('All cable tools', 'Все инструменты кабелей')} ↗</a></div>`);
}
function showSettings() {
  const channels = ['1 + 2', '1', '2'];
  show(settings, `<div class="options">
    ${check('startup', t('Start with Windows', 'Запускать вместе с Windows'), preferences.startup)}
    ${check('tray', t('Start minimized to tray', 'Запускать свёрнутым в трей'), preferences.tray)}
    ${check('auto', t('Start processing automatically', 'Автоматически запускать обработку'), preferences.auto)}
    ${pair(select('inChannels', t('Input channels', 'Каналы входа'), channels, preferences.inChannels),
      select('outChannels', t('Output channels', 'Каналы выхода'), channels, preferences.outChannels))}
    <p>VST Connector 0.7.0 · ${t('Preview settings only. Changes last until reload.', 'Настройки демо действуют до обновления страницы.')}</p>
  </div>`);
}
function updateDelay() {
  const v = voice();
  v.delay = !v.run || muted ? 0 : v.speed > 100 ? 10 - 1000 / v.speed : (100 - v.speed) * .0195;
}
preview.addEventListener('input', ({ target }) => {
  if (target.type === 'text') target.setCustomValidity('');
  if (target.type === 'search') {
    active().query = target.value;
    app.querySelector('.plugin-list').innerHTML = pluginList();
    return;
  }
  if (target.type !== 'range') return;
  const id = target.dataset.field, value = target.valueAsNumber;
  const object = page === cablePage ? selectedCable() : dialog.open ? chain()[dialog.dataset.fx] : page === 3 && id !== 'level' ? voice() : active().fields;
  object[id] = value;
  target.parentElement.style.setProperty('--position', `${100 * (value - target.min) / (target.max - target.min)}%`);
  target.setAttribute('aria-valuetext', readout(id, value));
  target.closest('label').querySelector('.reading').textContent = readout(id, value);
  if (page === cablePage) {
    app.querySelector('.device.selected .meter').outerHTML = cableMeter(object);
    const [left, right] = app.querySelectorAll('.stereo .meter');
    left.outerHTML = cableMeter(object, -1);
    right.outerHTML = cableMeter(object, 1);
  }
  if (id === 'speed' || id === 'limit') {
    if (id === 'speed') updateDelay();
    app.querySelector('.hint').textContent = voiceHint();
    app.querySelector('.signal').outerHTML = panel('signal');
    app.querySelector('[data-action=clear]').disabled = !voice().delay;
  }
});
preview.addEventListener('dblclick', ({ target }) => {
  if (target.type !== 'range') return;
  target.value = target.dataset.reset;
  target.dispatchEvent(new Event('input', { bubbles: true }));
});
preview.addEventListener('wheel', event => {
  const slider = event.target.closest('.slider')?.querySelector('input:enabled');
  if (!slider || !event.deltaY || event.ctrlKey || event.buttons) return;
  event.preventDefault();
  slider.valueAsNumber -= Math.sign(event.deltaY);
  slider.dispatchEvent(new Event('input', { bubbles: true }));
}, { passive: false });
preview.addEventListener('change', ({ target }) => {
  const id = target.dataset.field;
  if (!id || target.type === 'range') return;
  const value = target.type === 'checkbox' ? target.checked : target.selectedIndex;
  selectDevice(target);
  const s = active();
  if (target.closest('dialog form')) {
    if (id === 'listen') dialog.querySelector('[data-field=destination]').disabled = !value;
    return;
  }
  if (id === 'routing') {
    selectedCable().routing = value;
    return;
  }
  if (dialog.open && id !== 'profile') {
    if (id === 'makeup') chain()[dialog.dataset.fx].makeup = value;
    else preferences[id] = value;
    return;
  }
  if (page === cablePage) {
    if (id === 'preset') s.draft = { ...enginePresets[value] };
    else if (id in s.draft) s.draft[id] = value;
    else {
      const c = selectedCable();
      if (id === 'application' && value)
        for (const other of s.devices) if (other.application === value) other.application = 0;
      c[id] = value;
      if (id === 'frequency' && [0, 5, 10, 20, 40][c.vstBuffer] * cableRates[value] > 2048000) c.vstBuffer = 0;
    }
    return render();
  }
  switch (id) {
    case 'endpoint':
      currentRack().index = value;
      break;
    case 'profile': currentRack().profile = value; dialog.close(); break;
    case 'toggle': chain()[target.closest('[data-fx]').dataset.fx].on = value; break;
    case 'bypass': currentRack().bypass = value; break;
    default: s.fields[id] = value;
  }
  if (id === 'source') s.listen = false;
  render();
});
function effectControls(fx) {
  if (fx.name === compressor)
    return range('compression', t('Compression', 'Сжатие'), fx.compression ?? 55, 0, 100, 55)
      + check('makeup', t('Auto make-up gain', 'Компенсировать громкость'), fx.makeup ?? true);
  if (fx.name === equalizer)
    return range('bass', t('Bass', 'Низкие'), fx.bass ?? 0, -12, 12, 0)
      + range('mid', t('Midrange', 'Средние'), fx.mid ?? 0, -12, 12, 0)
      + range('treble', t('Treble', 'Высокие'), fx.treble ?? 0, -12, 12, 0);
  if (fx.name === limiter) return range('ceiling', t('Ceiling', 'Предел'), fx.ceiling ?? -3, -30, 0, -3);
  return range('mix', 'Mix', fx.mix, 0, 100, 100) + range('gain', t('Gain', 'Усиление'), fx.gain, -24, 24, 0);
}
function openEffect(index, edit) {
  const fx = chain()[index];
  dialog.dataset.fx = index;
  show(fx.name, edit ? `<div class="options">
      ${effectControls(fx)}
      <p>${t('Example controls. No plugin is loaded.', 'Пример регуляторов. Плагин не загружается.')}</p></div>`
    : `<div class="options">
      ${button('bypass-one', fx.on ? t('Bypass', 'Обойти') : t('Enable', 'Включить'))}
      ${pair(button('up', t('↑ Move up', '↑ Выше'), '', disabled(index === 0)),
        button('down', t('↓ Move down', '↓ Ниже'), '', disabled(index === chain().length - 1)))}
      ${button('duplicate', t('Duplicate', 'Дублировать'))}${button('remove', remove)}</div>`);
}
function selectRow(row) {
  app.querySelector('.fx.chosen')?.classList.remove('chosen');
  if (!row) return;
  selectDevice(row);
  row.classList.add('chosen');
  row.querySelector('[data-action=move]').focus({ preventScroll: true });
}
function reorder(list, from, to) {
  const group = list.parentElement.classList.contains('apo');
  const row = list.children[from];
  const rows = [...list.children];
  const before = rows.map(item => item.getBoundingClientRect().top);
  if (from !== to) {
    const data = group ? active().devices : chain();
    data.splice(to, 0, ...data.splice(from, 1));
    list.insertBefore(row, list.children[to + (to > from)] || null);
    [...list.children].forEach((item, index) => item.dataset[group ? 'device' : 'fx'] = index);
  }
  // Keep the exact on-screen positions through the reorder, then settle into the new slots.
  const top = list.getBoundingClientRect().top - list.scrollTop;
  rows.forEach((item, i) => translate(item, before[i] - top - item.offsetTop));
  if (group) {
    active().selected = to;
    if (page === cablePage) updateOutputs();
    row.querySelector('[data-action=move-device]').focus({ preventScroll: true });
  } else selectRow(row);
  slide(list);
}
// Workspace: try a separate column, every gap in a column and direct swaps.
function* placements(columns, id, compact) {
  const rest = columns.map(col => col.filter(name => name !== id)).filter(col => col.length);
  if (compact) {
    // Keep the responsive grid's row breaks on small screens.
    const order = rest.flat();
    for (let i = 0; i <= order.length; ++i) {
      const next = order.toSpliced(i, 0, id);
      yield columns.map(col => next.splice(0, col.length));
    }
  } else {
    if (rest.length < layouts[page].length)
      for (let i = 0; i <= rest.length; ++i) yield rest.toSpliced(i, 0, [id]);
    for (const col of rest)
      for (let i = 0; i <= col.length; ++i)
        yield rest.map(c => c === col ? c.toSpliced(i, 0, id) : c);
  }
  for (const other of columns.flat())
    if (other !== id) yield columns.map(col => col.map(name => name === id ? other : name === other ? id : name));
}

function panelRects(board) {
  const origin = board.getBoundingClientRect();
  return Object.fromEntries([...board.querySelectorAll('[data-panel]')].map(panel => {
    const { left, top, width, height } = panel.getBoundingClientRect();
    return [panel.dataset.panel, { x: left - origin.left, y: top - origin.top, width, height }];
  }));
}
function place(panel, rect) {
  panel.style.transform = `translate(${rect.x}px, ${rect.y}px)`;
  panel.style.width = `${rect.width}px`;
  panel.style.height = `${rect.height}px`;
}

let settlePanels;
function startPanels({ item, x, y }) {
  const board = item.closest('.board');
  const id = item.dataset.panel;
  const compact = getComputedStyle(board).display === 'grid';
  const bounds = board.getBoundingClientRect();
  const panels = [...board.querySelectorAll('[data-panel]')];
  const scrolls = [...board.querySelectorAll('.scroll')].map(el => [el, el.scrollTop]);
  const before = active().columns;
  const shown = panelRects(board);
  const moving = shown[id];
  const grabX = x - bounds.left - moving.x, grabY = y - bounds.top - moving.y;
  const cache = new Map();
  // Measure each possible arrangement once, using the same flex/grid rules as the live view.
  function layout(columns, element) {
    const key = JSON.stringify(columns);
    if (cache.has(key)) return cache.get(key);
    const probe = element || document.createElement('div');
    if (!element) {
      probe.className = 'board probe';
      probe.style.width = `${bounds.width}px`;
      probe.innerHTML = columnsHTML(columns, name =>
        `<div class="panel ${name}" data-panel="${name}" style="height:${shown[name].height}px"></div>`);
      board.after(probe);
    }
    const slots = panelRects(probe);
    const neighbours = columns.find(col => col.includes(id));
    const growing = neighbours.filter(name => ['catalog', 'chain', 'apo'].includes(name));
    const overflow = Math.max(...[...probe.children].map(c => c.scrollHeight - c.clientHeight));
    const penalty = compact ? 0 : (neighbours.length > 1 ? 12 : 0) + (growing.length > 1 ? 100 : 0) + Math.min(150, overflow);
    const result = { columns, slots, penalty, height: probe.getBoundingClientRect().height };
    if (!element) probe.remove();
    cache.set(key, result);
    return result;
  }
  const original = layout(before, board);
  let target = original;
  board.style.height = `${bounds.height}px`;
  board.classList.add('arranging');
  const slot = document.createElement('div');
  slot.className = 'slot';
  board.prepend(slot);
  for (const panel of panels) place(panel, shown[panel.dataset.panel]);
  item.classList.add('lifted');
  function distance(candidate) {
    const dest = candidate.slots[id];
    return Math.hypot(moving.x - dest.x + (moving.width - dest.width) / 2,
                      moving.y - dest.y + (moving.height - dest.height) / 2) + candidate.penalty;
  }
  function move(event) {
    const rect = board.getBoundingClientRect();
    moving.x = Math.min(rect.width, Math.max(0, event.clientX - rect.left)) - grabX;
    moving.y = Math.min(rect.height, Math.max(0, event.clientY - rect.top)) - grabY;
    place(item, moving);
    let best = distance(target) - 8;
    for (const columns of placements(target.columns, id, compact)) {
      const candidate = layout(columns);
      const score = distance(candidate);
      if (score < best) {
        best = score;
        target = candidate;
      }
    }
    board.style.height = `${target.height}px`;
    place(slot, target.slots[id]);
  }
  let last = performance.now(), frameId, released = false;
  function settle() {
    cancelAnimationFrame(frameId);
    settlePanels = null;
    board.classList.remove('arranging');
    board.style.height = '';
    slot.remove();
    for (const panel of panels) panel.removeAttribute('style');
    if (target !== original) {
      // Keep the controls connected. Only move panels whose slot has changed.
      const focus = document.activeElement;
      target.columns.forEach((names, i) => {
        const col = board.children[i] || board.appendChild(document.createElement('div'));
        col.className = 'column';
        col.style.setProperty('--size', columnSize(names));
        names.forEach((name, j) => {
          const panel = panels.find(p => p.dataset.panel === name);
          const at = col.children[j] || null;
          if (at === panel) return;
          if (col.moveBefore) col.moveBefore(panel, at);
          else col.insertBefore(panel, at);
        });
      });
      while (board.childElementCount > target.columns.length) board.lastElementChild.remove();
      if (board.contains(focus) && document.activeElement !== focus) focus.focus({ preventScroll: true });
    }
    for (const [el, top] of scrolls) el.scrollTop = top;
  }
  function frame(now) {
    if (!board.isConnected) return;
    const dt = Math.max(0, Math.min(.05, (now - last) / 1000));
    last = now;
    const share = matchMedia('(prefers-reduced-motion: reduce)').matches ? 1 : 1 - Math.exp(-dt / .08);
    let pending = false;
    for (const panel of panels) {
      if (panel === item && !released) continue;
      const rect = shown[panel.dataset.panel], dest = target.slots[panel.dataset.panel];
      for (const key of ['x', 'y', 'width', 'height']) {
        const diff = dest[key] - rect[key];
        rect[key] = Math.abs(diff) < .5 || share === 1 ? dest[key] : rect[key] + diff * share;
        if (rect[key] !== dest[key]) pending = true;
      }
      place(panel, rect);
    }
    if (released && !pending) settle();
    else frameId = requestAnimationFrame(frame);
  }
  frameId = requestAnimationFrame(frame);
  function finish(commit) {
    if (!commit) target = original;
    active().columns = target.columns;
    slot.remove();
    item.classList.remove('lifted');
    released = true;
    settlePanels = settle;
  }
  return { move, finish };
}
preview.addEventListener('click', event => {
  const btn = event.target.closest('[data-action]');
  if (!btn) return;
  const action = btn.dataset.action;
  selectDevice(btn);
  const s = active();
  const index = +btn.closest('[data-fx]')?.dataset.fx;
  const row = +btn.closest('[data-device]')?.dataset.device;
  switch (action) {
    case 'reset': return reset();
    case 'tab': {
      const direction = Math.sign(+btn.dataset.tab - tabIndex()) || (page === cablePage ? -1 : 0);
      page = +btn.dataset.tab;
      return render(direction);
    }
    case 'close':
      app.className = 'vc collapsed';
      app.innerHTML = button('reopen', t('Open VST Connector preview', 'Открыть демо VST Connector'));
      return;
    case 'collapse':
      app.classList.remove('wide');
      app.classList.toggle('collapsed');
      break;
    case 'reopen': app.classList.remove('collapsed'); break;
    case 'expand':
      app.classList.remove('collapsed');
      app.classList.toggle('wide');
      break;
    case 'settings': return showSettings();
    case 'cables': page = cablePage; return render(1);
    case 'back': page = 0; return render(-1);
    case 'select-cable': return;
    case 'add-cable': return editCable(true);
    case 'rename-cable': return editCable(false);
    case 'create-cable': return saveCable(true);
    case 'save-name': return saveCable(false);
    case 'delete-cable': return show(t('Delete cable?', 'Удалить кабель?'), `<p>${escapeText(selectedCable().name)}</p>`,
      button('confirm-delete', t('Delete', 'Удалить')));
    case 'confirm-delete':
      dialog.close();
      s.devices.splice(s.selected, 1);
      s.selected = Math.max(0, Math.min(s.selected, s.devices.length - 1));
      updateOutputs();
      render();
      return app.querySelector(s.devices.length ? '.selected [data-action=select-cable]' : '[data-action=add-cable]').focus({ preventScroll: true });
    case 'cable-fold': s.devices[row].folded = !s.devices[row].folded; break;
    case 'cable-power':
      s.devices[row].enabled = !s.devices[row].enabled;
      updateOutputs();
      break;
    case 'cable-mute': selectedCable().muted = !selectedCable().muted; break;
    case 'unlink': s.devices[row].application = 0; break;
    case 'cancel-engine': s.draft = { ...s.engine }; break;
    case 'apply-engine': s.engine = { ...s.draft }; break;
    case 'tools': return showTools();
    case 'sound': return show(soundSettings, `<p>${t('In the desktop app this opens the Recording tab of the Windows Sound dialog.',
      'В программе эта кнопка открывает вкладку «Запись» в окне «Звук» Windows.')}</p>`);
    case 'dismiss': return dialog.close();
    case 'profiles': return show(profiles, `<div class="options">${profileSelect()}
      <p>${t('Each profile keeps its own effects in this preview.', 'У каждого профиля в демо своя цепочка эффектов.')}</p></div>`);
    case 'mute':
      muted = !muted;
      if (muted) for (const source of pages[3].sources) source.delay = 0;
      break;
    case 'run': {
      const route = page === 3 ? voice() : s;
      route.run = !route.run;
      if (!route.run) s.listen = false;
      if (page === 3) updateDelay();
      break;
    }
    case 'listen': s.listen = !s.listen; break;
    case 'clear': voice().delay = 0; break;
    case 'diagnostics': return show('ASIO', `<p>${status().join(' · ')}</p>`);
    case 'folders': return show(folders, '<p>C:\\VSTPlugins</p><p>C:\\Program Files\\Common Files\\VST3</p>');
    case 'scan': return show(plugins, `<p>${builtIn}: ${builtins.length} · VST2 / VST3: ${names.length - builtins.length}</p>`);
    case 'maker': {
      if (s.query.trim()) return;
      const maker = btn.dataset.maker;
      const open = s.expanded.has(maker);
      if (open) s.expanded.delete(maker);
      else s.expanded.add(maker);
      btn.setAttribute('aria-expanded', !open);
      btn.nextElementSibling.inert = open;
      return;
    }
    case 'add': {
      if (page === 1) currentRack().folded = false;
      chain().push(effect(btn.dataset.plugin));
      render();
      const list = effectList();
      if (page === 1) revealDevice(list.closest('.device'));
      list.scrollTop = list.scrollHeight;
      const added = app.querySelector(`[data-plugin="${btn.dataset.plugin}"]`);
      added.querySelector('em').textContent = '✓';
      setTimeout(() => added.querySelector('em').textContent = '+', 900);
      return;
    }
    case 'menu':
    case 'editor': return openEffect(index, action === 'editor');
    case 'up':
    case 'down':
      dialog.close();
      return reorder(effectList(), index, index + (action === 'up' ? -1 : 1));
    case 'remove': chain().splice(index, 1); dialog.close(); break;
    case 'duplicate': chain().splice(index, 0, { ...chain()[index] }); dialog.close(); break;
    case 'bypass-one': chain()[index].on = !chain()[index].on; dialog.close(); break;
    case 'add-input':
    case 'add-app':
    case 'add-output': {
      const out = action === 'add-output', isApp = action === 'add-app';
      const endpoints = isApp ? apps : out ? outputs : inputs;
      const free = endpoints.findIndex((_, i) => (!isApp || i > 0)
        && !s.devices.some(d => !!d.app === isApp && d.out === out && d.index === i));
      if (free < 0) return show(devices, t('All example devices have been added.', 'Все устройства из примера уже добавлены.'));
      s.selected = s.devices.push(isApp ? { ...device(false, free, free === 1 ? 'Discord' : 'Browser'), app: true } : device(out, free)) - 1;
      currentRack().folded = false;
      render();
      return revealDevice(app.querySelector('.device.selected'));
    }
    case 'delete-device':
      s.devices.splice(row, 1);
      if (s.selected >= row) s.selected = Math.max(0, s.selected - 1);
      break;
    case 'power': s.devices[row].enabled = !s.devices[row].enabled; break;
    case 'fold': return toggleDevice(btn);
    case 'panel': {
      if (event.detail) return;
      const from = btn.parentElement.dataset.panel;
      dialog.dataset.panel = from;
      return show(t('Swap panels', 'Поменять панели местами'), `<div class="options">${
        [...app.querySelectorAll('[data-action=panel]')].filter(el => el !== btn)
          .map(el => button('swap', el.textContent, '', `data-to="${el.parentElement.dataset.panel}"`)).join('')}</div>`);
    }
    case 'swap': {
      dialog.close();
      const from = dialog.dataset.panel, to = btn.dataset.to;
      s.columns = s.columns.map(col => col.map(name => name === from ? to : name === to ? from : name));
      render();
      return app.querySelector(`[data-panel="${from}"] button`).focus({ preventScroll: true });
    }
    case 'restore-layout':
      s.columns = layouts[page];
      return render();
    case 'move': return selectRow(btn.closest('.fx'));
    default: return;
  }
  render();
});
preview.addEventListener('keydown', event => {
  if (drag) {
    if (event.key === 'Escape') finishDrag(event);
    event.preventDefault();
    return;
  }
  if (page === cablePage && !dialog.open && !app.classList.contains('collapsed')) {
    if (event.key === 'Escape') return app.querySelector('[data-action=back]').click();
    if (event.ctrlKey && event.key.toLowerCase() === 'm') {
      event.preventDefault();
      if (!event.repeat) app.querySelector('[data-action=cable-mute]').click();
      return;
    }
  }
  if (event.key === 'Escape' && !dialog.open && app.classList.contains('wide')) app.querySelector('[data-action=expand]').click();
  if (event.target.dataset.action === 'move-device' && event.altKey && ['ArrowUp', 'ArrowDown'].includes(event.key)) {
    event.preventDefault();
    const row = event.target.closest('.device'), from = +row.dataset.device;
    const to = from + (event.key === 'ArrowUp' ? -1 : 1);
    if (row.parentElement.children[to]) {
      reorder(row.parentElement, from, to);
      revealDevice(row);
    }
    return;
  }
  if (event.target.dataset.action !== 'move') return;
  const row = event.target.closest('.fx');
  const from = +row.dataset.fx;
  if (event.key === 'ArrowUp' || event.key === 'ArrowDown') {
    const to = from + (event.key === 'ArrowUp' ? -1 : 1);
    if (to >= 0 && to < chain().length) {
      if (event.altKey) reorder(effectList(), from, to);
      const next = effectList().children[to];
      selectRow(next);
      next.scrollIntoView({ block: 'nearest' });
    }
  } else if (event.key === ' ') row.querySelector('input').click();
  else if (event.key === 'Enter') openEffect(from, true);
  else if (event.key === 'Delete') {
    chain().splice(from, 1);
    render();
    selectRow(effectList().children[Math.min(from, chain().length - 1)]);
  } else return;
  event.preventDefault();
});
preview.addEventListener('contextmenu', event => {
  if (event.target.closest('[data-action=panel]')) {
    event.preventDefault();
    if (drag?.moved) return;
    const menu = document.createElement('div');
    menu.className = 'layout-menu';
    menu.popover = 'auto';
    menu.innerHTML = button('restore-layout', t('Restore the standard panel layout', 'Вернуть исходное расположение панелей'));
    menu.firstChild.disabled = JSON.stringify(active().columns) === JSON.stringify(layouts[page]);
    menu.addEventListener('toggle', () => { if (!menu.matches(':popover-open')) menu.remove(); });
    app.append(menu);
    menu.showPopover();
    menu.style.left = `${Math.min(event.clientX, innerWidth - menu.offsetWidth)}px`;
    menu.style.top = `${Math.min(event.clientY, innerHeight - menu.offsetHeight)}px`;
    return;
  }
  const row = event.target.closest('.fx');
  if (!row) return;
  event.preventDefault();
  selectRow(row);
  openEffect(+row.dataset.fx, false);
});
preview.addEventListener('dblclick', event => {
  const row = event.target.closest('.fx');
  if (row && !event.target.closest('input, button')) openEffect(+row.dataset.fx, true);
});

// Match ChainPanel and RowMotion: follow the grab point, open a gap at the
// nearest row, and commit the new order only on release.
let drag;
function translate(row, distance) {
  row.style.transform = distance ? `translateY(${distance}px)` : '';
  row.shift = distance;
}
function positionRow() {
  const { item, list, grab, y } = drag;
  const height = item.offsetHeight;
  const last = list.lastElementChild;
  const max = Math.min(list.clientHeight, last.offsetTop + last.offsetHeight) - height;
  drag.pointer = y - list.getBoundingClientRect().top;
  const top = Math.max(0, Math.min(max, drag.pointer - grab)) + list.scrollTop;
  // An expanded device and its effects move as one variable-height row.
  let slot = 0;
  drag.to = 0;
  for (const other of list.children) {
    if (other === item) continue;
    if (top < slot + other.offsetHeight * .5) break;
    slot += other.offsetHeight;
    drag.to++;
  }
  translate(item, top - item.offsetTop);
}
function slide(list) {
  cancelAnimationFrame(list.slideFrame);
  let last = performance.now();
  const rows = [...list.children];
  function frame(now) {
    if (!list.isConnected) return;
    const dt = Math.max(0, Math.min(.05, (now - last) / 1000));
    last = now;
    const moving = drag?.list === list && drag.moved;
    if (moving) {
      const edge = Math.min(0, drag.pointer - 32) + Math.max(0, drag.pointer - list.clientHeight + 32);
      if (edge) list.scrollTop += Math.max(-1, Math.min(1, edge / 32)) * 12 * 43 * dt;
      positionRow();
    }
    let pending = moving;
    const share = reducedMotion.matches ? 1 : 1 - Math.exp(-dt / .065);
    const height = moving ? drag.item.offsetHeight : 0;
    rows.forEach((row, i) => {
      if (moving && row === drag.item) return;
      let target = 0;
      if (moving) {
        const from = drag.from;
        if (i > from && i <= drag.to) target = -height;
        if (i < from && i >= drag.to) target = height;
      }
      const offset = row.shift || 0;
      if (target === offset) return;
      if (Math.abs(target - offset) < .5 || share === 1) translate(row, target);
      else {
        translate(row, offset + (target - offset) * share);
        pending = true;
      }
    });
    if (pending) list.slideFrame = requestAnimationFrame(frame);
  }
  list.slideFrame = requestAnimationFrame(frame);
}
preview.addEventListener('pointerdown', event => {
  if (event.button !== 0 || !event.isPrimary) return;
  settlePanels?.();
  selectDevice(event.target);
  const panel = event.target.closest('[data-action=panel]');
  const grip = event.target.closest('[data-action=move-device]');
  const row = grip ? grip.closest('.device') : event.target.closest('.fx');
  if (!row && !event.target.closest('button, input, select, dialog')) selectRow(null);
  if (!panel && !grip && (!row || event.target.closest('input, button:not([data-action=move])'))) return;
  if (grip) {
    cancelAnimationFrame(row.parentElement.reveal);
    row.parentElement.getAnimations({ subtree: true }).filter(a => a.transitionProperty === 'grid-template-rows').forEach(a => a.finish());
    grip.focus({ preventScroll: true });
  } else if (row) selectRow(row);
  if (panel) panel.focus({ preventScroll: true, focusVisible: false });
  const handle = panel || grip || row;
  drag = { item: panel ? panel.parentElement : row, list: row?.parentElement, id: event.pointerId,
    from: +(row?.dataset.device ?? row?.dataset.fx),
    grab: event.clientY - (row || handle).getBoundingClientRect().top, x: event.clientX, y: event.clientY };
  handle.setPointerCapture(event.pointerId);
});
preview.addEventListener('pointermove', event => {
  if (event.target.type === 'range' && event.buttons === 1) event.target.parentElement.classList.add('dragging');
  if (!drag || drag.id !== event.pointerId) return;
  if (!drag.moved && Math.hypot(event.clientX - drag.x, event.clientY - drag.y) <= (drag.list ? 4 : 5)) return;
  if (drag.list) {
    drag.y = event.clientY;
    positionRow();
    if (!drag.moved) {
      drag.item.classList.add('lifted');
      slide(drag.list);
      drag.moved = true;
    }
    return;
  }
  if (!drag.moved) drag.panels = startPanels(drag);
  drag.moved = true;
  drag.panels.move(event);
});
function finishDrag(event) {
  if (event.target?.type === 'range') event.target.parentElement.classList.remove('dragging');
  if (!drag || (event.pointerId != null && drag.id !== event.pointerId)) return;
  const { item, list, panels, moved, to, from } = drag;
  drag = null;
  if (!moved) return;
  if (list) {
    item.classList.remove('lifted');
    reorder(list, from, event.type === 'pointerup' ? to : from);
    return;
  }
  panels.finish(event.type === 'pointerup');
}
preview.addEventListener('pointerup', finishDrag);
preview.addEventListener('pointercancel', finishDrag);
preview.addEventListener('lostpointercapture', finishDrag);
window.addEventListener('blur', finishDrag);

// A catalog drag inserts a new effect; it never rearranges the existing rows.
let plugin;
function clearInsertion() {
  app.querySelector('.insert-before, .insert-after')?.classList.remove('insert-before', 'insert-after');
}
app.addEventListener('dragstart', event => {
  const entry = event.target.closest('[data-plugin]');
  if (!entry || entry.disabled) return;
  plugin = entry.dataset.plugin;
  event.dataTransfer.effectAllowed = 'copy';
  event.dataTransfer.setData('text/plain', plugin);
});
app.addEventListener('dragend', () => {
  plugin = null;
  clearInsertion();
});
function insertion(event) {
  const list = event.target.closest('.fx-list');
  if (!plugin || !list) return;
  event.preventDefault();
  const rows = [...list.querySelectorAll('.fx')];
  const next = rows.find(row => event.clientY < row.getBoundingClientRect().top + row.offsetHeight / 2);
  if (event.type === 'dragover') {
    clearInsertion();
    if (next) next.classList.add('insert-before');
    else rows.at(-1)?.classList.add('insert-after');
    return;
  }
  const index = next ? +next.dataset.fx : rows.length;
  selectDevice(list);
  chain().splice(index, 0, effect(plugin));
  plugin = null;
  render();
  selectRow(effectList().children[index]);
}
app.addEventListener('dragover', insertion);
app.addEventListener('dragleave', clearInsertion);
app.addEventListener('drop', insertion);
reset();
preview.hidden = false;
