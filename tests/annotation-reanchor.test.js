'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { hasDom } = require('./helpers/dom');

function blockKey(text, occurrence = 0) {
  let hash = 2166136261;
  for (let i = 0; i < text.length; i++) hash = Math.imul(hash ^ text.charCodeAt(i), 16777619);
  return 'P:' + text.length + ':' + (hash >>> 0).toString(16) + ':' + occurrence;
}

function preview(t, initial) {
  const { JSDOM } = require('jsdom');
  const dom = new JSDOM('<div id="readingMarks"></div><div id="preview"></div><textarea></textarea>',
    { pretendToBeVisual: true, runScripts: 'outside-only' });
  t.after(() => dom.window.close());
  const { window } = dom, { document } = window;
  window.eval(fs.readFileSync(path.join(__dirname, '../src/annotations.js'), 'utf8'));
  const root = document.getElementById('preview');
  const app = { el: { preview: root, previewScroll: root, editor: document.querySelector('textarea') }, state: {} };
  let key = 'file-a';
  const stored = new Map([[key, initial]]);
  const paint = window.RV.Annotations.init(app, () => stored.get(key) || {}, marks => {
    stored.set(key, marks);
    return true;
  }, () => key);
  return {
    switchFile() {
      app.el.editor = document.createElement('textarea');
      key = 'file-b';
    },
    render(source, caret = source.length, hint) {
      const parts = [];
      let start = 0;
      root.replaceChildren();
      source.split('\n\n').forEach(text => {
        if (text) {
          const el = document.createElement('p');
          el.textContent = text;
          root.append(el);
          parts.push({ el, start, end: start + text.length, exact: true });
        }
        start += text.length + 2;
      });
      app.el.editor.value = source;
      app.el.editor.setSelectionRange(caret, caret);
      paint(stored.get(key) || {}, source, parts, hint);
    },
    marks() {
      return Array.from(root.querySelectorAll('[data-rv-reading-mark]'),
        mark => [mark.parentElement.textContent, mark.textContent, mark.getAttribute('data-rv-reading-mark')]);
    },
    data() { return JSON.parse(JSON.stringify(stored.get(key) || {})); }
  };
}

test('existing marks follow edits before and within a line with combined flags', { skip: !hasDom }, t => {
  const initial = 'One marked word.';
  const app = preview(t, { [blockKey(initial)]: [[4, 10, 3]] });
  app.render(initial);
  app.render('Starting with a marked word.', 16);
  assert.deepEqual(app.marks(), [['Starting with a marked word.', 'marked', 'highlight underline']]);
  app.render('Starting with a n word.', 17, { start: 16, end: 22, replacement: 'n' });
  app.render('Starting with a ne word.', 18, { start: 17, end: 17, replacement: 'e' });
  app.render('Starting with a new word.', 19, { start: 18, end: 18, replacement: 'w' });
  assert.deepEqual(app.marks(), [['Starting with a new word.', 'new', 'highlight underline']]);
  assert.deepEqual(app.data(), { [blockKey('Starting with a new word.')]: [[16, 19, 3]] });
});

test('marks stay on the original duplicate paragraph when a matching paragraph is inserted', { skip: !hasDom }, t => {
  const text = 'Repeated';
  const app = preview(t, { [blockKey(text, 1)]: [[0, text.length, 1]] });
  app.render(text + '\n\n' + text);
  app.render(text + '\n\n' + text + '\n\n' + text, text.length + 2);
  assert.deepEqual(app.data(), { [blockKey(text, 2)]: [[0, text.length, 1]] });
  app.switchFile();
  app.render(text + '\n\n' + text + '\n\n' + text);
  assert.deepEqual(app.marks(), []);
});

test('splitting and undoing a paragraph preserves the marked characters', { skip: !hasDom }, t => {
  const text = 'Two marked words sit here.';
  const app = preview(t, { [blockKey(text)]: [[4, 16, 4]] });
  app.render(text);
  app.render('Two marked\n\nwords sit here.', 12, { start: 10, end: 11, replacement: '\n\n' });
  assert.deepEqual(app.marks(), [['Two marked', 'marked', 'strike'], ['words sit here.', 'words', 'strike']]);
  app.render(text, 11, { start: 10, end: 12, replacement: ' ' });
  assert.deepEqual(app.marks(), [[text, 'marked words', 'strike']]);
});

test('undoing source deletion restores an existing mark even when the marked text disappeared', { skip: !hasDom }, t => {
  const text = 'A marked word.';
  const app = preview(t, { [blockKey(text)]: [[2, 8, 2]] });
  app.render(text);
  app.render('A word.', 2, { start: 2, end: 9, replacement: '' });
  assert.deepEqual(app.marks(), []);
  app.render('A word.');
  app.render(text);
  assert.deepEqual(app.marks(), [[text, 'marked', 'underline']]);
});
