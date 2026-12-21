'use strict';

// Offline source for the three failure screens and the reset label.
const fs = require('node:fs');
const path = require('node:path');
const { parseArgs } = require('node:util');
process.env.DISABLE_SYSTEM_FONTS_LOAD = '1';
const { createCanvas, GlobalFonts, loadImage } = require('@napi-rs/canvas');

const root = path.resolve(__dirname, '..');
const { values } = parseArgs({
  args: process.argv.slice(2),
  options: {
    'font-dir': { type: 'string' },
    speaker: { type: 'string', default: path.join(root, 'launcher/app/src/main/res/drawable-nodpi/sprite_station_hero.webp') },
    'output-dir': { type: 'string', default: path.join(root, 'assets/recovery') },
    preview: { type: 'string' },
  },
});
const sizes = [
  ['sysrecovery_fail.png', 1180, 560],
  ['sysrecovery_fail_1k.png', 1760, 800],
  ['sysrecovery_fail_4k.png', 3520, 1860],
];
const title = ['Не удалось', 'восстановить настройки'];
const description = [
  'Запишите модель устройства и версию системы.',
  'Обратитесь за помощью в проект OpenStation.',
];

function registerFont(filename, alias) {
  const file = path.resolve(values['font-dir'], filename);
  if (!fs.statSync(file, { throwIfNoEntry: false })?.isFile() || !GlobalFonts.registerFromPath(file, alias)) {
    throw new Error('Missing or invalid font: ' + file);
  }
}

function blackScreen(width, height) {
  const canvas = createCanvas(width, height);
  const ctx = canvas.getContext('2d');
  ctx.fillStyle = '#000000';
  ctx.fillRect(0, 0, width, height);
  ctx.imageSmoothingQuality = 'high';
  return ctx;
}

function fit(ctx, family, lines, limit, maxSize) {
  for (let size = Math.round(maxSize); size > maxSize * 0.8; --size) {
    const font = size + 'px ' + family;
    ctx.font = font;
    if (lines.every(line => ctx.measureText(line).width <= limit)) return { font, size };
  }
  throw new Error('Text is too wide: ' + lines.join(' '));
}

function failure(width, height, speaker) {
  const ctx = blackScreen(width, height);
  const scale = width / 1180;
  const left = Math.round(width * 0.055);
  const column = Math.round(width * 0.61);
  const heading = fit(ctx, 'RecoveryBold', title, column, 50 * scale);
  const body = fit(ctx, 'RecoveryRegular', description, column, 29 * scale);
  const line = Math.round(heading.size * 1.18);
  const leading = Math.round(body.size * 1.5);
  const gap = Math.round(41 * scale);
  const first = Math.round((height - line - leading - gap - body.size + heading.size * 0.7) / 2);
  ctx.fillStyle = '#ffffff';
  ctx.font = heading.font;
  title.forEach((text, i) => ctx.fillText(text, left, first + i * line));
  ctx.fillStyle = '#d6deea';
  ctx.font = body.font;
  description.forEach((text, i) => ctx.fillText(text, left, first + line + gap + body.size + i * leading));

  const factor = Math.min(width * 0.242 / speaker.width, height * 0.79 / speaker.height);
  const w = Math.round(speaker.width * factor);
  const h = Math.round(speaker.height * factor);
  ctx.drawImage(speaker, Math.round(width * 0.82 - w / 2), Math.round((height - h) / 2), w, h);
  console.log(width + 'x' + height, 'title', heading.size, 'body', body.size, 'speaker', w + 'x' + h);
  return ctx.canvas;
}

function footer() {
  const ctx = blackScreen(668, 39);
  const text = 'Сброс настроек';
  ctx.font = '26px RecoveryRegular';
  ctx.fillStyle = '#ffffff';
  ctx.textAlign = 'center';
  const m = ctx.measureText(text);
  ctx.fillText(text, 334, Math.round((39 + m.actualBoundingBoxAscent - m.actualBoundingBoxDescent) / 2));
  return ctx.canvas;
}

function preview(screens) {
  const width = 840;
  const heights = screens.map(([, screen]) => Math.round(width * screen.height / screen.width));
  const ctx = blackScreen(width, heights.reduce((a, b) => a + b) + 4);
  let y = 0;
  screens.forEach(([, screen], i) => {
    if (i) {
      ctx.fillStyle = '#283244';
      ctx.fillRect(0, y, width, 2);
      y += 2;
    }
    ctx.drawImage(screen, 0, y, width, heights[i]);
    y += heights[i];
  });
  return ctx.canvas;
}

async function main() {
  if (!values['font-dir']) throw new Error('Pass --font-dir with DejaVuSans.ttf and DejaVuSans-Bold.ttf');
  registerFont('DejaVuSans.ttf', 'RecoveryRegular');
  registerFont('DejaVuSans-Bold.ttf', 'RecoveryBold');
  // Pass only local bytes to the decoder. Never fetch images by URL.
  const speaker = await loadImage(fs.readFileSync(values.speaker));
  if (!speaker.width || !speaker.height) throw new Error('Invalid speaker image');
  const screens = sizes.map(([file, w, h]) => [file, failure(w, h, speaker)]);
  const output = [...screens, ['sysrecovery_footer.png', footer()]];
  fs.mkdirSync(values['output-dir'], { recursive: true });
  for (const [file, canvas] of output) {
    fs.writeFileSync(path.join(values['output-dir'], file), canvas.toBuffer('image/png'));
  }
  if (values.preview) fs.writeFileSync(values.preview, preview(screens).toBuffer('image/png'));
}

main().catch(error => {
  console.error(error.message);
  process.exitCode = 1;
});
