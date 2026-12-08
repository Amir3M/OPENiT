'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { JSDOM } = require('jsdom');
const marked = require('../vendor/marked.umd.js');

const script = fs.readFileSync(path.join(__dirname, '../src/preview-editor-tools.js'), 'utf8');

function setup(source = '') {
  const dom = new JSDOM('<article><p contenteditable="true" tabindex="0">Preview</p></article>', { runScripts: 'outside-only' });
  const { window } = dom;
  const { document } = window;
  const preview = document.querySelector('article');
  const opener = preview.firstElementChild;
  let caret;
  window.eval(script);
  const tools = window.RV.PreviewEditorTools.create({
    preview, t: key => key, readSource: () => source,
    replace(start, end, value, at) {
      source = source.slice(0, start) + value + source.slice(end);
      caret = at;
      return true;
    }
  });
  const panel = document.querySelector('.preview-insert-tools');
  const keyboard = key => new window.KeyboardEvent('keydown', { key, bubbles: true, cancelable: true });
  return {
    tools, panel, preview,
    get source() { return source; },
    get caret() { return caret; },
    press(key) { document.activeElement.dispatchEvent(keyboard(key)); },
    open(range = { start: source.length, end: source.length }) {
      opener.focus();
      return tools.key(keyboard('/'), range, () => null);
    },
    close() { window.close(); }
  };
}

test('slash opens a keyboard-navigable picker and inserts blank default and custom tables', () => {
  const app = setup();
  try {
    assert.equal(app.open(), true);
    assert.equal(app.panel.hidden, false);
    app.press('Enter');
    let table = marked.lexer(app.source)[0];
    assert.equal(table.type, 'table');
    assert.deepEqual(table.header.map(cell => cell.text), ['', '']);
    assert.equal(table.rows.length, 1);
    assert.equal(app.caret, 3);

    assert.equal(app.open({ start: app.source.length, end: app.source.length, blockStart: app.source.length }), true);
    app.press('ArrowDown');
    app.press('Enter');
    const [row, column] = app.panel.querySelectorAll('input');
    row.value = '4';
    column.value = '3';
    app.panel.querySelector('[type="submit"]').click();
    table = marked.lexer(app.source).filter(token => token.type === 'table')[1];
    assert.equal(table.header.length, 3);
    assert.equal(table.rows.length, 3);
  } finally { app.close(); }
});

test('table controls preserve escapes and alignment and append one row or column', () => {
  const app = setup('Intro\n\n| A | B |\n| :--- | ---: |\n| a \\| b | value |\n\nAfter');
  try {
    const mount = () => {
      const token = marked.lexer(app.source).find(item => item.type === 'table');
      const table = app.preview.ownerDocument.createElement('div');
      table.innerHTML = marked.parse(token.raw);
      app.preview.append(table);
      const start = app.source.indexOf(token.raw);
      app.tools.decorate(token, table, start, start + token.raw.length);
      app.tools.decorate(token, table, start, start + token.raw.length);
      assert.equal(table.querySelectorAll('.preview-table-tools').length, 1);
      return table.querySelectorAll('button');
    };
    mount()[0].click();
    mount()[1].click();
    const table = marked.lexer(app.source).find(item => item.type === 'table');
    assert.deepEqual(table.align, ['left', 'right', null]);
    assert.equal(table.header.length, 3);
    assert.equal(table.rows.length, 2);
    assert.deepEqual(table.rows[0].map(cell => cell.text), ['a | b', 'value', '']);
    assert.match(app.source, /^Intro\n\n[\s\S]*\n\nAfter$/);
  } finally { app.close(); }
});

test('task and code insert valid Markdown and the picker allows a literal slash', () => {
  const app = setup('Existing');
  try {
    assert.equal(app.open({ start: 3, end: 3, literal: true }), false, 'slash inside a code body is literal');
    app.open({ start: 0, end: 0, blockEnd: app.source.length });
    app.press('ArrowDown');
    app.press('ArrowDown');
    app.press('Enter');
    let last = marked.lexer(app.source).at(-1);
    assert.equal(last.type, 'list');
    assert.equal(last.items[0].task, true);

    app.open({ start: app.source.length, end: app.source.length, blockStart: app.source.length });
    app.press('ArrowUp');
    app.press('ArrowUp');
    app.press('Enter');
    last = marked.lexer(app.source).at(-1);
    assert.equal(last.type, 'code');
    assert.equal(last.text, '');
    assert.equal(app.source.slice(app.caret, app.caret + 4), '\n~~~');

    app.open({ start: 0, end: 0 });
    app.press('/');
    assert.match(app.source, /^\/Existing/);
  } finally { app.close(); }
});

test('a new task joins the existing list without adding a blank row', () => {
  const app = setup('* [x] First\n\nNext paragraph');
  try {
    const end = '* [x] First'.length;
    app.open({ start: end, end: end, blockEnd: end, listPrefix: '* ' });
    app.press('ArrowDown');
    app.press('ArrowDown');
    app.press('Enter');
    assert.equal(app.source, '* [x] First\n* [ ] previewTools.taskText\n\nNext paragraph');
    const list = marked.lexer(app.source)[0];
    assert.equal(list.loose, false);
    assert.equal(list.items.length, 2);
  } finally { app.close(); }
});

test('the block trash deletes only its mapped block and leaves neighboring text alone', () => {
  const app = setup('Intro\n\n**Middle**\n\nOutro');
  try {
    const block = app.preview.ownerDocument.createElement('p');
    app.preview.append(block);
    const start = app.source.indexOf('**Middle**');
    app.tools.decorateBlock(block, start, start + '**Middle**'.length);
    app.tools.decorateBlock(block, start, start + '**Middle**'.length);
    const buttons = block.querySelectorAll('.preview-delete-block');
    assert.equal(buttons.length, 1);
    assert.equal(buttons[0].getAttribute('aria-label'), 'previewTools.deleteBlock');
    buttons[0].click();
    assert.equal(app.source, 'Intro\n\nOutro');
    assert.equal(app.caret, start);
    app.tools.retainBlocks(new Set());
    assert.equal(block.querySelector('.preview-delete-block'), null);
    assert.equal(block.hasAttribute('data-preview-deletable'), false);
  } finally { app.close(); }
});

test('link command uses selected text and validates its address', () => {
  const app = setup('Read me');
  try {
    app.open({ start: 0, end: 7, text: 'Read me' });
    app.press('ArrowUp');
    app.press('Enter');
    const [label, address] = app.panel.querySelectorAll('input');
    assert.equal(label.value, 'Read me');
    address.value = 'javascript:alert(1)';
    app.panel.querySelector('[type="submit"]').click();
    assert.equal(app.source, 'Read me');
    address.value = './my notes.md#start';
    address.dispatchEvent(new address.ownerDocument.defaultView.Event('input', { bubbles: true }));
    app.panel.querySelector('[type="submit"]').click();
    assert.equal(app.source, '[Read me](<./my%20notes.md#start>)');
    assert.equal(marked.lexer(app.source)[0].tokens[0].type, 'link');
  } finally { app.close(); }
});
