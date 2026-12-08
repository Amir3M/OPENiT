'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const harness = require('./helpers/dom');

const png = 'iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAIAAAB7QOjdAAAAD0lEQVR4nGNgSHP5/24mAAiHAzGfzqkuAAAAAElFTkSuQmCC';
const imageUrl = 'data:image/png;base64,' + png;
const before = 'این توضیح پیش از شکل است.';
const after = 'توضیح بعد از شکل';
const plain = before + '\n\n' + after;
const rich = '<p>' + before + '</p><p><img src="' + imageUrl +
  '" alt="نمودار" onerror="unsafeHandler()"></p><p><strong>' + after + '</strong></p>';

async function load(t) {
  if (!harness.hasDom) { t.skip('jsdom unavailable'); return; }
  const instance = await harness.loadApp({ beforeParse(window) { window.TextDecoder = TextDecoder; } });
  t.after(() => instance.window.close());
  return { ...instance, api: instance.window.RVApp };
}

function paste(window, target, formats, files = []) {
  const event = new window.Event('paste', { bubbles: true, cancelable: true });
  Object.defineProperty(event, 'clipboardData', { value: {
    types: Object.keys(formats).concat(files.length ? ['Files'] : []),
    files,
    items: files.map(file => ({ kind: 'file', type: file.type, getAsFile: () => file })),
    getData: type => formats[type] || ''
  } });
  target.dispatchEvent(event);
  return event;
}

function undo(window, editor, redo = false) {
  editor.dispatchEvent(new window.KeyboardEvent('keydown', {
    key: redo ? 'y' : 'z', ctrlKey: true, bubbles: true, cancelable: true
  }));
}

function readBytes(window, blob) {
  return new Promise((resolve, reject) => {
    const reader = new window.FileReader();
    reader.onload = () => resolve(reader.result);
    reader.onerror = () => reject(reader.error);
    reader.readAsArrayBuffer(blob);
  });
}

function selectPreview(window, preview) {
  const host = preview.querySelector('p[data-preview-text-editor]');
  assert.ok(host, 'editable Markdown paragraph is mounted');
  host.focus();
  const range = window.document.createRange();
  range.selectNodeContents(host);
  const selection = window.getSelection();
  selection.removeAllRanges();
  selection.addRange(range);
  return host;
}

async function assertRichPaste(api) {
  await harness.waitFor(() => api.el.preview.querySelector('img')?.getAttribute('src') === imageUrl, 2000);
  const source = api.el.editor.value;
  const imagePosition = source.indexOf(imageUrl);
  assert.ok(source.includes(before) && source.indexOf(before) < imagePosition);
  assert.ok(source.includes(after) && imagePosition < source.indexOf(after));
  assert.equal(api.el.preview.querySelector('img').getAttribute('alt'), 'نمودار');
  assert.equal(api.el.preview.querySelector('img').hasAttribute('onerror'), false);
  assert.equal(api.el.preview.querySelector('strong').textContent, after);
  return source;
}

test('pasting rich text in Markdown Source keeps the embedded diagram in order through undo, save and reopen', async t => {
  const app = await load(t); if (!app) return;
  const { api, window } = app;
  const original = '## یادداشت\n\n';
  let saved;
  const handle = {
    name: 'notes.md',
    createWritable: async () => ({ write: async blob => { saved = await readBytes(window, blob); }, close: async () => {} })
  };
  api.setDoc(original, 'notes.md', handle);
  api.setMode('split');
  const editor = api.el.editor;
  editor.focus(); editor.setSelectionRange(original.length, original.length);
  const html = rich + '<script>unsafeScript()</script><img src="file:///outside/diagram.png" alt="Unavailable">';
  const event = paste(window, editor, { 'text/plain': plain, 'text/html': html });
  assert.equal(event.defaultPrevented, true);
  const source = await assertRichPaste(api);
  assert.doesNotMatch(source, /unsafeHandler|unsafeScript|file:\/\/\//);
  assert.equal(api.el.preview.querySelectorAll('img').length, 1);
  assert.equal(api.state.dirty, true);

  undo(window, editor);
  assert.equal(editor.value, original, 'one undo restores the entire previous source');
  undo(window, editor, true);
  assert.equal(editor.value, source);

  assert.equal(await api.save(false), true);
  assert.equal(new TextDecoder().decode(saved), source);
  assert.equal(await api.openFileTab({ name: 'saved.md', arrayBuffer: async () => saved }, null), true);
  assert.equal(api.el.editor.value, source);
  await assertRichPaste(api);
  assert.deepEqual(app.errors, []);
});

test('pasting only a clipboard PNG file embeds one Markdown image', async t => {
  const app = await load(t); if (!app) return;
  const { api, window } = app;
  api.setDoc('', 'diagram.md');
  api.setMode('split');
  const editor = api.el.editor;
  editor.focus(); editor.setSelectionRange(0, 0);
  const file = new window.File([Buffer.from(png, 'base64')], 'diagram.png', { type: 'image/png' });
  const event = paste(window, editor, {}, [file]);
  assert.equal(event.defaultPrevented, true);
  await harness.waitFor(() => api.el.preview.querySelector('img')?.getAttribute('src') === imageUrl, 2000);
  assert.match(editor.value, /!\[[^\]]*\]\(<?data:image\/png;base64,/);
  assert.equal(api.el.preview.querySelectorAll('img').length, 1, 'files and items describe the same image');
  undo(window, editor);
  assert.equal(editor.value, '');
  assert.deepEqual(app.errors, []);
});

test('a clipboard file replaces a temporary image reference and missing image data keeps the surrounding text', async t => {
  const app = await load(t); if (!app) return;
  const { api, window } = app;
  const markdown = before + '\n\n![نمودار](sandbox:/mnt/data/diagram.png)\n\n' + after;
  const file = new window.File([Buffer.from(png, 'base64')], 'diagram.png', { type: 'image/png' });
  api.setDoc('', 'linked-diagram.md');
  api.setMode('split');
  let editor = api.el.editor;
  editor.focus(); editor.setSelectionRange(0, 0);
  assert.equal(paste(window, editor, { 'text/plain': markdown }, [file]).defaultPrevented, true);
  await harness.waitFor(() => api.el.preview.querySelector('img')?.getAttribute('src') === imageUrl, 2000);
  assert.equal(editor.value, markdown.replace('sandbox:/mnt/data/diagram.png', imageUrl));

  api.setDoc('', 'missing-image.md');
  editor = api.el.editor;
  editor.focus(); editor.setSelectionRange(0, 0);
  assert.equal(paste(window, editor, { 'text/plain': markdown }).defaultPrevented, true);
  await harness.waitFor(() => editor.value.includes(after), 2000);
  assert.ok(editor.value.includes(before));
  assert.doesNotMatch(editor.value, /sandbox:/);
  assert.equal(api.el.preview.querySelector('img'), null);
  assert.ok(api.el.toasts.textContent.includes(window.RV.I18n.t('clipboard.skippedImages')));
  assert.deepEqual(app.errors, []);
});

test('pasting rich clipboard content into Edit in Preview replaces the selection and remains undoable', async t => {
  const app = await load(t); if (!app) return;
  const { api, window } = app;
  const original = 'replace this paragraph';
  api.setDoc(original, 'preview.md');
  api.setMode('split');
  api.setEditPreview(true);

  let host = selectPreview(window, api.el.preview);
  const event = paste(window, host, { 'text/plain': plain, 'text/html': rich });
  assert.equal(event.defaultPrevented, true);
  const source = await assertRichPaste(api);
  assert.doesNotMatch(source, /replace this paragraph/);
  undo(window, api.el.editor);
  assert.equal(api.el.editor.value, original);

  host = selectPreview(window, api.el.preview);
  const markdown = '**متن ساده** و [پیوند](https://example.com)';
  assert.equal(paste(window, host, { 'text/plain': markdown }).defaultPrevented, true);
  assert.equal(api.el.editor.value, markdown);
  assert.equal(api.el.preview.querySelector('strong').textContent, 'متن ساده');
  assert.equal(api.el.preview.querySelector('a').getAttribute('href'), 'https://example.com');
  assert.deepEqual(app.errors, []);
});
