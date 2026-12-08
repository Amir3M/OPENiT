'use strict';
const assert = require('node:assert/strict');
const { chromium } = require('playwright');
const { pathToFileURL } = require('node:url');
const path = require('node:path');
(async () => {
  const browser = await chromium.launch({ executablePath: process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH || undefined });
  try {
    const page = await browser.newPage({ viewport: { width: 1180, height: 750 } });
    page.setDefaultTimeout(7000);
    const rtl = 'این راهنمای مطالعه به چشم کمک می‌کند آغاز سطر بعدی را پیدا کند و متن را پیوسته بخواند. '.repeat(8);
    const ltr = 'A reading guide follows a line of text so the reader can more easily see how to continue reading. '.repeat(8);
    const fixture = '# Sample\n\n' + rtl + '\n\n' + ltr;
    async function setup() {
      await page.goto(pathToFileURL(path.resolve(__dirname, '../index.html')).href);
      await page.waitForFunction(() => window.RVApp && RVApp.state.ready);
      await page.evaluate(source => {
        RVApp.setMode('preview');
        RVApp.setEditPreview(false);
        RVApp.setDoc(source, 'line-guide.md', { path: 'C:/annotation-check/line-guide.md' });
      }, fixture);
      await page.locator('#preview p').first().waitFor();
    }
    const guide = page.locator('.reading-line-guide');
    const toggle = page.locator('#btnNextLineGuide');
    const indicator = page.locator('.reading-line-current');
    const mark = page.locator('.reading-line-bookmark');
    const currentLabel = page.locator('.reading-line-label.is-current');
    const nextLabel = page.locator('.reading-line-label.is-next');
    async function linePoint(paragraph) {
      const point = await page.waitForFunction(index => {
        const node = document.querySelectorAll('#preview p')[index];
        if (!node?.firstChild || node.isContentEditable || document.fonts.status === 'loading') return false;
        const range = document.createRange();
        range.selectNodeContents(node);
        const rows = Array.from(range.getClientRects())
          .filter(rect => rect.width && rect.height)
          .sort((a, b) => a.top - b.top)
          .filter((rect, i, all) => i === 0 || rect.top - all[i - 1].top > 4);
        const current = rows[1], next = rows[2];
        if (!current || !next) return false;
        const x = current.left + Math.min(15, current.width / 2);
        const y = (current.top + current.bottom) / 2;
        return node.contains(document.elementFromPoint(x, y)) ? [x, y] : false;
      }, paragraph);
      const coordinates = await point.jsonValue();
      await point.dispose();
      return coordinates;
    }
    async function clickWrappedLine(paragraph) {
      await page.mouse.click(...await linePoint(paragraph));
    }
    async function verifyBookmark(direction) {
      const row = await indicator.boundingBox();
      const icon = await mark.boundingBox();
      assert.ok(row && icon);
      assert.ok(Math.abs(row.y + row.height / 2 - icon.y - icon.height / 2) < 2);
      assert.ok(direction === 'rtl' ? icon.x >= row.x + row.width - 1 : icon.x + icon.width <= row.x + 1,
        'bookmark in the reading-start gutter');
    }
    const pixels = () => guide.evaluate(canvas => {
      const context = canvas.getContext('2d');
      function average(y, rows) {
        const width = canvas.width;
        const rgba = context.getImageData(0, y, width, rows).data;
        let count = 0, sum = 0;
        for (let pixel = 0; pixel < width * rows; pixel++) {
          if (rgba[pixel * 4 + 3] <= 70) continue;
          count++; sum += pixel % width;
        }
        return count ? sum / count / width : null;
      }
      const band = Math.ceil(canvas.height / 4);
      return [average(0, band), average(canvas.height - band, band)];
    });
    await setup();
    assert.equal(await toggle.getAttribute('aria-pressed'), 'false');
    const hoverPoint = await linePoint(0);
    await page.mouse.move(...hoverPoint);
    await mark.waitFor();
    const hit = await mark.boundingBox();
    await page.mouse.move(hit.x + hit.width / 2, hit.y + hit.height / 2, { steps: 12 });
    assert.ok(await mark.isVisible());
    assert.equal(await currentLabel.isVisible(), false, 'hover offers bookmarking without selecting a row');
    await clickWrappedLine(0);
    await indicator.waitFor();
    assert.equal(await guide.isVisible(), false);
    assert.equal(await nextLabel.isVisible(), false, 'next-line label follows the toggle');
    assert.equal(await currentLabel.innerText(), 'Line 3');
    await verifyBookmark('rtl');
    await mark.click();
    assert.equal(await mark.getAttribute('aria-pressed'), 'true');
    assert.equal(await page.locator('.reading-line-jump').count(), 1);
    await toggle.click();
    assert.equal(await toggle.getAttribute('aria-pressed'), 'true');
    await guide.waitFor();
    assert.equal(await guide.getAttribute('data-direction'), 'rtl');
    assert.equal(await guide.getAttribute('data-has-next'), 'true');
    let [start, end] = await pixels();
    assert.ok(start < 0.15 && end > 0.85, String([start, end]));
    assert.equal(await nextLabel.innerText(), 'Next 4');
    const rail = await guide.evaluate(canvas => {
      const range = document.createRange();
      range.selectNodeContents(document.querySelector('#preview p'));
      const rows = Array.from(range.getClientRects()).filter(rect => rect.width && rect.height).sort((a, b) => a.top - b.top);
      const bounds = canvas.getBoundingClientRect(), scale = devicePixelRatio;
      const current = rows[1], next = rows[2];
      const middle = (current.bottom + next.top) / 2;
      const x = Math.floor(canvas.width / 2);
      const y = Math.round((middle - bounds.top) * scale);
      const alpha = canvas.getContext('2d').getImageData(x, y - 1, 1, 3).data;
      return Math.max(alpha[3], alpha[7], alpha[11]);
    });
    assert.ok(rail > 70, 'rail crosses the midpoint between the two rendered lines');
    const color = await guide.evaluate(canvas => getComputedStyle(canvas).color);
    await page.evaluate(() => document.documentElement.style.setProperty('--accent', '#087f8c'));
    await page.waitForFunction(original => getComputedStyle(document.querySelector('.reading-line-guide')).color !== original, color);
    await page.waitForFunction(() => {
      const canvas = document.querySelector('.reading-line-guide');
      const pixels = canvas.getContext('2d').getImageData(0, 0, canvas.width, canvas.height).data;
      for (let index = 0; index < pixels.length; index += 4) {
        if (pixels[index + 3] > 100 && Math.abs(pixels[index] - 8) < 4 && Math.abs(pixels[index + 1] - 127) < 4 &&
            Math.abs(pixels[index + 2] - 140) < 4) return true;
      }
      return false;
    });
    const originalGuideWidth = await guide.evaluate(canvas => canvas.width);
    await page.setViewportSize({ width: 770, height: 660 });
    await page.waitForFunction(width => {
      const canvas = document.querySelector('.reading-line-guide');
      return !canvas.hidden && canvas.width !== width;
    }, originalGuideWidth);
    assert.equal(await mark.getAttribute('aria-pressed'), 'true');
    await page.evaluate(() => RVApp.setEditPreview(true));
    const editable = page.locator('#preview [data-preview-text-editor]').first();
    await editable.waitFor({ state: 'attached' });
    await guide.waitFor({ state: 'hidden' });
    await page.evaluate(() => RVApp.setReadingFocus(true));
    await editable.waitFor({ state: 'detached' });
    await clickWrappedLine(0);
    await guide.waitFor();
    const focusToggle = page.locator('#btnNextLineGuideFocus');
    assert.equal(await focusToggle.getAttribute('aria-pressed'), 'true');
    await focusToggle.click();
    await guide.waitFor({ state: 'hidden' });
    assert.equal(await nextLabel.isVisible(), false);
    assert.equal(await mark.isVisible(), true);
    await focusToggle.click();
    await guide.waitFor();
    assert.equal(await page.locator('#editor').inputValue(), fixture);
    await page.setViewportSize({ width: 1180, height: 750 });
    await setup();
    await page.locator('.reading-line-jump').first().click();
    assert.ok(await guide.isVisible());
    assert.equal(await mark.getAttribute('aria-pressed'), 'true');
    await page.locator('.reading-line-remove').first().click();
    assert.equal(await mark.getAttribute('aria-pressed'), 'false');
    assert.equal(await page.locator('.reading-line-jump').count(), 0);
    await page.locator('#preview p').nth(1).scrollIntoViewIfNeeded();
    await clickWrappedLine(1);
    await page.locator('.reading-line-guide[data-direction="ltr"]').waitFor();
    await verifyBookmark('ltr');
    [start, end] = await pixels();
    assert.ok(start > 0.85 && end < 0.15, String([start, end]));
    console.log('Themed RTL/LTR line guide, both toggles, hover bookmarks, reflow and persistence passed.');
  } finally { await browser.close(); }
})().catch(error => { console.error(error); process.exitCode = 1; });
