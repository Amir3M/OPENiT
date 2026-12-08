'use strict';
const assert = require('node:assert/strict');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { chromium } = require('playwright');
const { version } = require('../package.json');

const root = path.resolve(__dirname, '..');
const entry = path.join(root, process.argv.includes('--prepared') ? 'native-dist/index.html' : 'index.html');
const viewport = { width: 1440, height: 900 };
const sample = [
  '# Openit release checklist',
  '',
  'Track the desktop and Android builds in one Markdown document.',
  'See the [build guide](docs/build.md) for the release steps.',
  '',
  '## Verification',
  '',
  '- [x] Package the Windows installer',
  '- [ ] Check the Android launcher at small sizes',
  '',
  '| Platform | Artifact |',
  '| --- | --- |',
  '| Windows | x64 installer |',
  '| Android | Launcher assets |',
  '',
  '```js',
  '// Openit reads and edits documents offline.',
  'const release = { version: "' + version + '", offline: true };',
  '```',
  '',
  '> [!WARNING]',
  '> Verify the installer before publishing.',
  '',
  '> [!CAUTION]',
  '> Keep the existing package identifier.',
  ''
].join('\n');

async function open(page) {
  await page.goto(pathToFileURL(entry).href + '?desktop');
  await page.waitForFunction(() => window.RVApp && RVApp.state.ready);
}

async function palette(page) {
  return page.evaluate(() => {
    const root = document.documentElement;
    const styles = getComputedStyle(root);
    const value = name => styles.getPropertyValue(name).trim().toLowerCase();
    return {
      theme: root.dataset.theme, surface: root.dataset.surface,
      bg: value('--bg'), fg: value('--fg'), subdued: value('--bg-subtle'),
      editor: value('--editor-bg'), selection: value('--selection-bg'),
      accent: value('--accent'), accentFg: value('--accent-fg'), link: value('--document-link')
    };
  });
}

async function appearance(page, change) {
  await page.locator('#btnAppearanceToolbar').click();
  await change(page);
  await page.locator('#appearanceApply').click();
  await page.locator('#appearancePanel').waitFor({ state: 'hidden' });
}

function assertOpenit(colors, theme) {
  assert.equal(colors.theme, theme);
  assert.equal(colors.surface, 'openit');
  assert.equal(colors.accent, theme === 'light' ? '#20834a' : '#aaf36f');
  assert.equal(colors.link, colors.accent);
  assert.equal(theme === 'light' ? colors.fg : colors.accentFg, '#103d33');
  assert.deepEqual([colors.bg, colors.subdued, colors.editor, colors.selection], theme === 'light'
    ? ['#fffefa', '#f8f9f4', '#fdfcf8', '#e1efdc']
    : ['#080f0b', '#101e15', '#0b1810', '#294935']);
}

async function checkBrand(page) {
  await page.waitForFunction(() => {
    const image = document.querySelector('#brandMark img');
    return image.complete && image.naturalWidth === image.naturalHeight && image.naturalWidth > 0;
  });
  assert.match(await page.locator('link[rel="icon"]').getAttribute('href'), /openit-icon\.svg$/);
  await page.locator('#brandMark').click();
  await page.locator('[aria-controls="menuHelp"]').click();
  await page.locator('#btnAbout').click();
  const logo = page.getByRole('img', { name: 'Openit', exact: true });
  await logo.waitFor();
  await logo.evaluate(image => image.decode());
  assert.deepEqual(await logo.evaluate(image => [image.naturalWidth, image.naturalHeight]), [780, 276]);
  assert.equal(await logo.evaluate(image => getComputedStyle(image).backgroundColor), 'rgb(237, 250, 222)');
  await page.locator('#btnServiceDone').click();
}

async function capture(browser) {
  const page = await browser.newPage({ viewport, locale: 'en-US', colorScheme: 'light', reducedMotion: 'reduce' });
  try {
    await open(page);
    await page.evaluate(source => {
      document.getElementById('captionButtons').hidden = false;
      document.getElementById('titlebarDrag').hidden = false;
      RVApp.setDoc(source, 'Openit release.md');
      RVApp.setMode('split');
    }, sample);
    await page.locator('#preview .hljs-keyword').first().waitFor();
    for (const selector of ['#editor', '#preview', '#toolbar']) assert.ok(await page.locator(selector).isVisible());
    for (const theme of ['light', 'dark']) {
      if (theme === 'dark') await page.emulateMedia({ colorScheme: 'dark', reducedMotion: 'reduce' });
      await page.waitForFunction(expected => document.documentElement.dataset.theme === expected, theme);
      assertOpenit(await palette(page), theme);
      assert.equal(await page.locator('#editor').inputValue(), sample);
      const renderColors = await page.evaluate(() => {
        const color = selector => getComputedStyle(document.querySelector(selector)).color;
        return {
          warning: color('.markdown-alert-warning .markdown-alert-title'),
          caution: color('.markdown-alert-caution .markdown-alert-title'),
          link: color('#preview a'),
          keyword: color('#preview .hljs-keyword'),
          code: color('#preview pre')
        };
      });
      assert.notEqual(renderColors.warning, renderColors.caution);
      assert.notEqual(renderColors.keyword, renderColors.code);
      assert.equal(renderColors.link, theme === 'light' ? 'rgb(32, 131, 74)' : 'rgb(170, 243, 111)');
      await page.screenshot({ path: path.join(root, 'docs', 'screenshots', 'openit-' + theme + '.png') });
    }
  } finally { await page.close(); }
}

(async () => {
  const browser = await chromium.launch({ executablePath: process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH || undefined });
  try {
    const page = await browser.newPage({ viewport, locale: 'en-US', colorScheme: 'light', reducedMotion: 'reduce' });
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    await open(page);
    assert.equal(await page.title(), 'Openit');
    assert.equal(await page.evaluate(() => RVApp.state.theme), 'auto');
    const light = await palette(page);
    assertOpenit(light, 'light');

    await appearance(page, page => page.locator('#appearanceTheme').selectOption('dark'));
    const dark = await palette(page);
    assertOpenit(dark, 'dark');
    assert.notEqual(dark.bg, light.bg);
    assert.notEqual(dark.fg, light.fg);
    await checkBrand(page);

    await appearance(page, page => page.locator('#appearanceTheme').selectOption('auto'));
    assert.deepEqual(await palette(page), light);
    await page.emulateMedia({ colorScheme: 'dark', reducedMotion: 'reduce' });
    await page.waitForFunction(() => document.documentElement.dataset.theme === 'dark');
    assert.deepEqual(await palette(page), dark);
    await page.emulateMedia({ colorScheme: 'light', reducedMotion: 'reduce' });
    await page.waitForFunction(() => document.documentElement.dataset.theme === 'light');
    assert.deepEqual(await palette(page), light);

    await appearance(page, async page => {
      await page.locator('#appearanceTheme').selectOption('dark');
      await page.locator('#appearanceSurface').selectOption('cool');
      await page.locator('#accentHex').fill('#8250df');
      await page.locator('#appearanceStandardLinks').check();
    });
    const custom = await palette(page);
    assert.equal(custom.surface, 'cool');
    assert.notEqual(custom.accent, dark.accent);
    assert.notEqual(custom.link, custom.accent);
    await page.reload();
    await page.waitForFunction(() => window.RVApp && RVApp.state.ready);
    assert.deepEqual(await palette(page), custom);
    assert.equal(await page.evaluate(() => RVApp.state.theme), 'dark');
    assert.deepEqual(errors, []);

    if (process.argv.includes('--screenshots')) await capture(browser);
    console.log('Openit identity, first launch, manual Dark, System changes and custom appearance relaunch passed.');
  } finally { await browser.close(); }
})().catch(error => { console.error(error); process.exitCode = 1; });
