'use strict';
const assert = require('node:assert/strict');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { chromium } = require('playwright');

(async () => {
  const browser = await chromium.launch({ executablePath: process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH || undefined });
  try {
    const page = await browser.newPage({ viewport: { width: 390, height: 420 } });
    page.setDefaultTimeout(12000);
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    await page.goto(pathToFileURL(path.resolve(__dirname, '../index.html')).href + '?desktop');
    await page.waitForFunction(() => window.RVApp && RVApp.state.ready);
    assert.ok(await page.evaluate(() => RV.Drafts.available()));

    const trigger = page.locator('#btnWorkspaces');
    const panel = page.locator('#workspacePanel');
    const workspacePicker = page.locator('#workspaceSelect');
    const workspaceOptions = page.locator('#workspaceSelectOptions');
    const editor = page.locator('#editor');
    const researchName = 'Café pygmy';
    const renamedResearch = 'Café pygmy lab';
    const dailyName = 'یادداشت‌های پژوهش و برنامه‌ریزی برای کارهای روزانه و پیگیری پروژه‌ها و ایده‌های هفته';
    const emoji = 'emoji:📚';
    const bookmark = 'icon:bookmark';

    async function openPanel() {
      if (!(await panel.isVisible())) await trigger.click();
      await panel.waitFor();
      const bounds = await panel.boundingBox();
      const viewport = page.viewportSize();
      assert.ok(bounds.x >= -1 && bounds.y >= -1
        && bounds.x + bounds.width <= viewport.width + 1
        && bounds.y + bounds.height <= viewport.height + 1,
      `Workspace panel must fit inside ${viewport.width}×${viewport.height}: ${JSON.stringify(bounds)}`);
    }

    async function submitName(button, name, icon) {
      await openPanel();
      await page.locator(button).click();
      await page.locator('#workspaceName').fill(name);
      if (icon) {
        const iconOption = page.locator(`#workspaceIconOptions [data-icon-choice="${icon}"]`);
        await iconOption.click();
        assert.equal(await iconOption.getAttribute('aria-pressed'), 'true');
      }
      await page.locator('#workspaceNameForm [type="submit"]').click();
    }

    async function pickOption(pickerId, name) {
      await openPanel();
      const picker = page.locator(`#${pickerId}`);
      await picker.click();
      assert.equal(await picker.getAttribute('aria-expanded'), 'true');
      const options = page.locator(`#${pickerId}Options`);
      await options.getByRole('option', { name, exact: true }).click();
      await options.waitFor({ state: 'hidden' });
    }

    async function waitForWorkspace(name) {
      await page.waitForFunction(value => {
        const catalog = RV.Reading.workspaces();
        return !catalog.busy && catalog.items.some(item => item.id === catalog.active && item.name === value);
      }, name);
    }

    async function assertToolbarIcon(icon) {
      await page.locator(`#workspaceButtonIcon[data-workspace-icon="${icon}"]`).waitFor();
      const rendered = page.locator('#workspaceButtonIcon');
      if (icon === emoji) assert.match(await rendered.textContent(), /📚/u);
      if (icon === bookmark) assert.equal(await rendered.locator('svg').count(), 1);
    }

    async function assertLabelFits(label, frame) {
      await label.waitFor();
      assert.equal(await label.textContent(), renamedResearch);
      const geometry = await label.evaluate((node, frameSelector) => {
        const style = getComputedStyle(node);
        const canvas = document.createElement('canvas').getContext('2d');
        canvas.font = `${style.fontStyle} ${style.fontWeight} ${style.fontSize} ${style.fontFamily}`;
        const metrics = canvas.measureText(node.textContent);
        // A zero-height inline box locates the baseline without changing the line box.
        const marker = document.createElement('span');
        marker.style.cssText = 'display:inline-block;width:0;height:0;vertical-align:baseline';
        node.append(marker);
        const baseline = marker.getBoundingClientRect().top;
        marker.remove();
        let top = -Infinity;
        let bottom = Infinity;
        for (let ancestor = node; ancestor; ancestor = ancestor.parentElement) {
          if (!ancestor.matches(frameSelector) && getComputedStyle(ancestor).overflowY === 'visible') continue;
          const clipTop = ancestor.getBoundingClientRect().top + ancestor.clientTop;
          top = Math.max(top, clipTop);
          bottom = Math.min(bottom, clipTop + ancestor.clientHeight);
        }
        return {
          inkTop: baseline - metrics.actualBoundingBoxAscent,
          inkBottom: baseline + metrics.actualBoundingBoxDescent,
          descent: metrics.actualBoundingBoxDescent,
          top, bottom,
        };
      }, frame);
      assert.ok(geometry.descent > 0 && geometry.inkTop >= geometry.top - 1
        && geometry.inkBottom <= geometry.bottom + 1,
      `Workspace text in ${frame} must show accents and descenders: ${JSON.stringify(geometry)}`);
    }

    await submitName('#btnNewWorkspace', researchName, emoji);
    await waitForWorkspace(researchName);
    await assertToolbarIcon(emoji);
    await page.setViewportSize({ width: 390, height: 380 });
    await submitName('#btnRenameWorkspace', renamedResearch, bookmark);
    await waitForWorkspace(renamedResearch);
    await assertToolbarIcon(bookmark);
    await page.setViewportSize({ width: 1280, height: 720 });
    await assertLabelFits(page.locator('#workspaceButtonLabel'), '#btnWorkspaces');
    await openPanel();
    await assertLabelFits(page.locator('#workspaceSelectLabel'), '#workspaceSelect');
    await workspacePicker.click();
    const activeOption = workspaceOptions.locator('[aria-selected="true"]');
    await assertLabelFits(activeOption.locator('.workspace-choice-label'), '[role="option"]');
    await trigger.click();
    await page.setViewportSize({ width: 390, height: 420 });
    await page.evaluate(() => {
      RVApp.setDoc('Source article.', 'article.md');
      RVApp.setMode('split');
    });
    await editor.fill('Article with a draft annotation.');
    await submitName('#btnNewSession', 'Sources');
    const sessionId = await page.evaluate(() => RVApp.sessionGroups().items.find(item => item.name === 'Sources').id);
    assert.ok(sessionId);
    await pickOption('sessionSelect', 'All tabs');
    await page.waitForFunction(() => RVApp.sessionGroups().active === '');
    await page.locator('#documentTabs').getByRole('tab', { name: /article\.md/ }).click();
    await pickOption('moveTabSession', 'Sources');
    await pickOption('sessionSelect', 'Sources');
    await page.waitForFunction(id => RVApp.sessionGroups().active === id, sessionId);

    await submitName('#btnNewWorkspace', dailyName, emoji);
    await waitForWorkspace(dailyName);
    assert.equal(await editor.inputValue(), '');
    await page.evaluate(async () => {
      RVApp.setDoc('Daily checklist', 'daily.md');
      await RV.Reading.saveSession();
    });
    await page.reload();
    await page.waitForFunction(() => window.RVApp && RVApp.state.ready);
    await waitForWorkspace(dailyName);
    assert.equal(await editor.inputValue(), 'Daily checklist');
    await assertToolbarIcon(emoji);
    await openPanel();
    await workspacePicker.focus();
    await page.keyboard.press('Enter');
    await workspaceOptions.waitFor();
    const dailyOption = workspaceOptions.getByRole('option', { name: dailyName, exact: true });
    assert.ok(await dailyOption.evaluate(node => document.activeElement === node));
    assert.ok(await dailyOption.locator('.workspace-choice-label').evaluate(node => {
      const bounds = node.getBoundingClientRect();
      const range = document.createRange();
      range.selectNodeContents(node);
      const lines = Array.from(range.getClientRects());
      const lineTops = new Set(lines.map(line => Math.round(line.top)));
      return lineTops.size > 1 && lines.every(line =>
        line.left >= bounds.left - 1 && line.right <= bounds.right + 1
        && line.top >= bounds.top - 1 && line.bottom <= bounds.bottom + 1);
    }), 'The long Persian workspace name must wrap without clipping in the narrow picker');
    await page.keyboard.press('Escape');
    await workspaceOptions.waitFor({ state: 'hidden' });
    assert.ok(await workspacePicker.evaluate(node => document.activeElement === node));
    await page.keyboard.press('Enter');
    await workspaceOptions.waitFor();
    await page.keyboard.press('ArrowUp');
    assert.ok(await workspaceOptions.getByRole('option', { name: renamedResearch, exact: true })
      .evaluate(node => document.activeElement === node));
    await page.keyboard.press('Enter');
    await waitForWorkspace(renamedResearch);
    await assertToolbarIcon(bookmark);
    assert.equal(await editor.inputValue(), 'Article with a draft annotation.');
    assert.equal(await page.evaluate(() => RVApp.sessionGroups().active), sessionId);
    assert.deepEqual(errors, []);
    console.log('Workspace and session pickers, saved icons, desktop and narrow layouts, and IndexedDB relaunch passed.');
  } finally { await browser.close(); }
})().catch(error => { console.error(error); process.exitCode = 1; });
