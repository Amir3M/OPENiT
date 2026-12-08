'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const harness = require('./helpers/dom');

async function load(t, storage = new Map(), options = {}) {
  const instance = await harness.loadApp({ beforeParse(window) {
    window.TextDecoder = TextDecoder;
    if (options.native) window.RV = { Native: options.native };
    Object.defineProperty(window, 'localStorage', {
      value: {
        getItem: key => storage.get(key) ?? null,
        setItem: (key, value) => {
          if (options.failWrites) throw new Error('test storage quota exhausted');
          storage.set(key, String(value));
        },
        removeItem: key => storage.delete(key)
      }
    });
  } });
  t.after(() => instance.window.close());
  return { ...instance, app: instance.window.RVApp, reading: instance.window.RV.Reading };
}

function edit(instance, source) {
  const editor = instance.app.el.editor;
  editor.value = source;
  editor.dispatchEvent(new instance.window.Event('input', { bubbles: true }));
}

function documents(app) {
  return Array.from(app.listTabs()).filter(tab => tab.hasDocument);
}

function documentNames(app) {
  return documents(app).map(tab => tab.name);
}

function visibleTabIds(instance) {
  const ids = new Set(documents(instance.app).map(tab => tab.id));
  return Array.from(instance.document.querySelectorAll('#documentTabs .document-tab'))
    .filter(tab => !tab.hidden)
    .map(tab => Number(tab.dataset.tabId))
    .filter(id => ids.has(id));
}

test('named workspaces reopen independently, including group membership and unsaved edits', { skip: !harness.hasDom }, async t => {
  const storage = new Map();
  const first = await load(t, storage);
  const { app, reading } = first;
  assert.ok(await reading.createWorkspace('Research', 'icon:taskOn'));
  const research = reading.workspaces().active;
  assert.ok(await reading.renameWorkspace('Reference desk'));
  assert.equal(reading.workspaces().items.find(item => item.id === research).name, 'Reference desk');
  assert.equal(reading.workspaces().items.find(item => item.id === research).icon, 'icon:taskOn');
  assert.ok(await reading.updateWorkspace({ name: 'Research desk', icon: 'emoji:👩🏽‍💻' }));

  assert.ok(app.createSession('References'));
  const references = app.sessionGroups().items.find(group => group.name === 'References').id;
  assert.ok(app.selectSession(references));
  assert.ok(app.newTab('Original article', 'article.md'));
  edit(first, 'Article with an unsaved note.');
  assert.equal(app.sessionGroups().tabGroup, references);

  assert.ok(app.createSession('Writing'));
  const writing = app.sessionGroups().items.find(group => group.name === 'Writing').id;
  assert.ok(app.renameSession(writing, 'Drafting'));
  assert.ok(app.selectSession(writing));
  assert.ok(app.newTab('Outline', 'outline.md'));
  assert.equal(app.sessionGroups().tabGroup, writing);
  assert.ok(app.selectSession(references));

  assert.ok(await reading.createWorkspace('Daily'));
  const daily = reading.workspaces().active;
  assert.notEqual(daily, research);
  assert.deepEqual(documentNames(app), []);
  assert.equal(app.sessionGroups().items.length, 0);
  app.setDoc('Today', 'daily.md');
  edit(first, 'Today plus a draft');
  assert.ok(await reading.saveSession());

  const reopened = await load(t, storage);
  assert.equal(reopened.reading.workspaces().active, daily);
  assert.equal(reopened.reading.workspaces().items.find(item => item.id === daily).icon, '');
  const savedResearch = reopened.reading.workspaces().items.find(item => item.id === research);
  assert.equal(savedResearch.name, 'Research desk');
  assert.equal(savedResearch.icon, 'emoji:👩🏽‍💻');
  assert.deepEqual(documentNames(reopened.app), ['daily.md']);
  assert.equal(reopened.app.el.editor.value, 'Today plus a draft');
  assert.ok(await reopened.reading.switchWorkspace(research));
  assert.deepEqual(documentNames(reopened.app), ['article.md', 'outline.md']);
  assert.equal(reopened.app.sessionGroups().active, references);
  const [article, outline] = documents(reopened.app);
  assert.equal(article.group, references);
  assert.equal(outline.group, writing);
  assert.equal(article.source, 'Article with an unsaved note.');
  assert.equal(article.dirty, true);
  assert.equal(reopened.app.el.editor.value, article.source);
  assert.deepEqual(Array.from(reopened.app.sessionGroups().items, group => group.name), ['References', 'Drafting']);
  assert.deepEqual(first.errors, []);
  assert.deepEqual(reopened.errors, []);
});

test('default workspace icons persist without enabling recovery and legacy icons normalize safely', { skip: !harness.hasDom }, async t => {
  const storage = new Map([
    ['rv.workspace.catalog', JSON.stringify({
      catalog: { active: 'default', items: [
        { id: 'default', name: '' },
        { id: 'workspace-legacy', name: 'Legacy desk' },
        { id: 'workspace-invalid', name: 'Other desk', icon: 'emoji:<svg>' }
      ] },
      snapshots: {
        'workspace-legacy': { active: -1, documents: [] },
        'workspace-invalid': { active: -1, documents: [] }
      }
    })]
  ]);
  const first = await load(t, storage);
  const { reading } = first;
  const icons = workspaces => Array.from(workspaces.items, item => item.icon);
  assert.deepEqual(icons(reading.workspaces()), ['', '', '']);
  for (const invalid of ['emoji:text', 'emoji:📚📌', 'emoji:1', 'icon:<svg>', 1]) {
    assert.equal(await reading.updateWorkspace({ icon: invalid }), false);
    assert.equal(await reading.createWorkspace('Invalid', invalid), false);
  }
  assert.equal(await reading.updateWorkspace({ name: 'Renamed', icon: 'icon:book' }), false);
  assert.deepEqual(icons(reading.workspaces()), ['', '', '']);
  assert.ok(await reading.updateWorkspace({ icon: 'emoji:🇮🇷' }));
  first.app.setDoc('Private default document', 'private.md');
  assert.equal(await reading.saveSession(), false);

  const reopened = await load(t, storage);
  assert.equal(reopened.reading.workspaces().active, 'default');
  assert.equal(reopened.reading.workspaces().items[0].name, '');
  assert.deepEqual(icons(reopened.reading.workspaces()), ['emoji:🇮🇷', '', '']);
  assert.deepEqual(documentNames(reopened.app), []);
  assert.ok(await reopened.reading.updateWorkspace({ icon: '' }));
  assert.equal(JSON.parse(storage.get('rv.workspace.catalog')).catalog.items[0].icon, '');
});

test('session filtering and moving a tab leave all workspace documents open', { skip: !harness.hasDom }, async t => {
  const instance = await load(t);
  const { app } = instance;
  app.setDoc('First', 'first.md');
  const one = documents(app)[0].id;
  const two = app.newTab('Second', 'second.md');
  const three = app.newTab('Third', 'third.md');
  assert.ok(app.createSession('One'));
  assert.ok(app.createSession('Two'));
  const [groupOne, groupTwo] = Array.from(app.sessionGroups().items, group => group.id);
  assert.ok(app.selectSession(''));
  assert.ok(app.switchTab(one));
  assert.ok(app.moveTabToSession(groupOne));
  assert.ok(app.selectSession(''));
  assert.ok(app.switchTab(two));
  assert.ok(app.moveTabToSession(groupTwo));
  assert.ok(app.selectSession(groupOne));
  assert.deepEqual(visibleTabIds(instance), [one]);
  assert.equal(app.el.editor.value, 'First');
  assert.ok(app.selectSession(groupTwo));
  assert.deepEqual(visibleTabIds(instance), [two]);
  assert.equal(app.el.editor.value, 'Second');
  assert.ok(app.moveTabToSession(''));
  assert.ok(app.selectSession(''));
  assert.deepEqual(visibleTabIds(instance).sort((a, b) => a - b), [one, two, three]);
  assert.deepEqual(documentNames(app).sort(), ['first.md', 'second.md', 'third.md']);
  assert.equal(documents(app).find(tab => tab.id === two).group || '', '');
  assert.deepEqual(instance.errors, []);
});

test('a failed workspace save keeps the current workspace and its unsaved text open', { skip: !harness.hasDom }, async t => {
  const access = {};
  const instance = await load(t, new Map(), access);
  const { app, reading } = instance;
  assert.ok(await reading.createWorkspace('Destination'));
  const destination = reading.workspaces().active;
  assert.ok(await reading.createWorkspace('Working'));
  const working = reading.workspaces().active;
  app.setDoc('Saved text', 'working.md');
  edit(instance, 'Newest unsaved text');
  access.failWrites = true;
  assert.equal(await reading.updateWorkspace({ name: 'Changed', icon: 'icon:book' }), false);
  const workspace = reading.workspaces().items.find(item => item.id === working);
  assert.equal(workspace.name, 'Working');
  assert.equal(workspace.icon, '');
  assert.equal(await reading.switchWorkspace(destination), false);
  assert.equal(reading.workspaces().active, working);
  assert.deepEqual(documentNames(app), ['working.md']);
  assert.equal(app.el.editor.value, 'Newest unsaved text');
  access.failWrites = false;
  assert.equal(await reading.switchWorkspace(destination), true);
  assert.equal(await reading.switchWorkspace(working), true);
  assert.equal(app.el.editor.value, 'Newest unsaved text');
});

test('legacy recovery tabs remain available from the default workspace after creating a named one', { skip: !harness.hasDom }, async t => {
  const storage = new Map([
    ['rv.reading.options', JSON.stringify({ session: true })],
    ['rv.workspace.session', JSON.stringify({
      active: 0,
      documents: [{ name: 'recovered.md', source: 'Existing recovery text' }]
    })]
  ]);
  const first = await load(t, storage);
  const original = first.reading.workspaces().active;
  assert.deepEqual(documentNames(first.app), ['recovered.md']);
  assert.ok(await first.reading.createWorkspace('Another desk'));
  const created = first.reading.workspaces().active;
  assert.notEqual(created, original);

  const reopened = await load(t, storage);
  assert.equal(reopened.reading.workspaces().active, created);
  assert.ok(await reopened.reading.switchWorkspace(original));
  assert.deepEqual(documentNames(reopened.app), ['recovered.md']);
  assert.equal(reopened.app.el.editor.value, 'Existing recovery text');
});

test('desktop restores files and unsaved changes in inactive workspaces after relaunch', { skip: !harness.hasDom }, async t => {
  const storage = new Map();
  const files = new Map();
  let granted = [];
  function file(path, name, source) {
    const handle = {
      name, path,
      getFile: async () => ({ name, arrayBuffer: async () => new TextEncoder().encode(source).buffer })
    };
    files.set(path, handle);
    return handle;
  }
  const one = file('/docs/research.md', 'research.md', 'Research on disk');
  const two = file('/docs/daily.md', 'daily.md', 'Daily on disk');
  const native = {
    available: () => true,
    canRestoreSessionFiles: () => true,
    initialize: async () => {},
    rememberSessionFiles: async paths => { granted = Array.from(paths); },
    restoreSessionFiles: async () => granted.map(path => [path, files.get(path)])
  };
  const first = await load(t, storage, { native });
  assert.ok(await first.reading.createWorkspace('Research'));
  const research = first.reading.workspaces().active;
  first.app.setDoc('Research on disk', one.name, one);
  edit(first, 'Research draft');
  assert.ok(await first.reading.createWorkspace('Daily'));
  const daily = first.reading.workspaces().active;
  first.app.setDoc('Daily on disk', two.name, two);
  assert.ok(await first.reading.saveSession());
  assert.deepEqual(Array.from(granted).sort(), [two.path, one.path]);

  const reopened = await load(t, storage, { native });
  assert.equal(reopened.reading.workspaces().active, daily);
  assert.equal(documents(reopened.app)[0].handle.path, two.path);
  assert.equal(reopened.app.state.dirty, false);
  assert.ok(await reopened.reading.switchWorkspace(research));
  assert.equal(documents(reopened.app)[0].handle.path, one.path);
  assert.equal(reopened.app.el.editor.value, 'Research draft');
  assert.equal(reopened.app.state.saved, 'Research on disk');
  assert.equal(reopened.app.state.dirty, true);
});
