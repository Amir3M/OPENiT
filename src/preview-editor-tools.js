/* Slash commands and source-preserving table controls for the Markdown preview editor. */
(function () {
  'use strict';
  var RV = window.RV = window.RV || {};
  var maxRows = 100;
  var maxColumns = 30;
  var commands = [
    { id: 'table', icon: 'columns', keywords: 'table grid' },
    { id: 'customTable', icon: 'columns', keywords: 'table grid custom rows columns' },
    { id: 'task', icon: 'taskOn', keywords: 'task todo checkbox' },
    { id: 'code', icon: 'code', keywords: 'code fence' },
    { id: 'link', icon: 'globe', keywords: 'link url address' }
  ];

  function tableRow(cells) { return '| ' + cells.join(' | ') + ' |'; }

  function makeTable(rows, columns) {
    var blank = tableRow(Array(columns).fill(''));
    var separator = tableRow(Array(columns).fill('---'));
    return [blank, separator].concat(Array(rows - 1).fill(blank)).join('\n');
  }

  function splitRow(row) {
    var text = row.trim(), cells = [], start = 0, escapes = 0;
    for (var i = 0; i < text.length; i++) {
      var ch = text[i];
      if (ch === '|' && escapes % 2 === 0) {
        cells.push(text.slice(start, i).trim());
        start = i + 1;
      }
      escapes = ch === '\\' ? escapes + 1 : 0;
    }
    if (start < text.length || !cells.length) cells.push(text.slice(start).trim());
    if (text.charAt(0) === '|') cells.shift();
    return cells;
  }

  function makeLink(label, value) {
    var address = value.trim();
    if (!address || /[\u0000-\u001f\u007f<>\\]/.test(address)) return '';
    var scheme = /^[a-z][a-z\d+.-]*:/i.exec(address);
    if (scheme && !/^(https?|mailto|tel):$/i.test(scheme[0])) return '';
    if (/^https?:/i.test(address)) {
      try { if (!new URL(address).hostname) return ''; }
      catch (error) { return ''; }
    }
    label = label.trim().replace(/\s+/g, ' ').replace(/[\\\[\]*_`~<>]/g, '\\$&');
    address = address.replace(/&(?=(?:#\d+|#x[\da-f]+|[a-z][a-z\d]*);)/gi, '%26').replace(/ /g, '%20');
    return label ? '[' + label + '](<' + address + '>)' : '';
  }

  function create(options) {
    var preview = options.preview, readSource = options.readSource, replace = options.replace;
    var t = options.t, doc = preview.ownerDocument, view = doc.defaultView;
    var panel = doc.createElement('div');
    panel.id = 'previewInsertTools';
    panel.className = 'preview-insert-tools';
    panel.hidden = true;
    panel.setAttribute('role', 'region');
    doc.body.appendChild(panel);
    var context = null, tableData = new WeakMap(), blockData = new Map();

    function label(key) { return t('previewTools.' + key); }
    function element(tag, className, text) {
      var node = doc.createElement(tag);
      if (className) node.className = className;
      if (text) node.textContent = text;
      return node;
    }
    function button(className, text, icon) {
      var node = element('button', className);
      node.type = 'button';
      if (icon && RV.Icons) node.innerHTML = RV.Icons.svg(icon);
      node.appendChild(doc.createTextNode(text));
      return node;
    }
    function owns(target) { return !!target && panel.contains(target); }

    function close(restore) {
      var previous = context;
      context = null;
      panel.hidden = true;
      if (!restore || !previous || !previous.opener || !previous.opener.isConnected) return;
      previous.opener.focus({ preventScroll: true });
      if (previous.selection && previous.selection.startContainer.isConnected) {
        var selection = view.getSelection();
        selection.removeAllRanges();
        selection.addRange(previous.selection);
      }
    }

    function position() {
      var rect = context.rect, margin = 8, space = 6;
      var width = panel.offsetWidth, height = panel.offsetHeight;
      var x = Math.min(view.innerWidth - width - margin, rect.left);
      var y = rect.bottom + space;
      if (y + height > view.innerHeight - margin) y = rect.top - height - space;
      panel.style.left = Math.max(margin, x) + 'px';
      panel.style.top = Math.max(margin, y) + 'px';
    }

    function commit(value, caret, block) {
      if (!context) return false;
      var src = context.source, range = context.range, start = range.start, end = range.end;
      if (src !== readSource()) { close(false); return false; }
      if (block) {
        if (Number.isInteger(range.blockEnd) && range.blockEnd >= end && range.blockEnd <= src.length) {
          start = end = range.blockEnd;
        }
        var left = src.slice(0, start), right = src.slice(end);
        // Separate adjacent Markdown blocks without consuming their original whitespace.
        var leading = !left || /\n\n$/.test(left) ? '' : /\n$/.test(left) ? '\n' : '\n\n';
        var trailing = !right || /^\n\n/.test(right) ? '' : /^\n/.test(right) ? '\n' : '\n\n';
        value = leading + value + trailing;
        caret += leading.length;
      }
      close(true);
      return replace(start, end, value, start + caret);
    }

    function addTable(rows, columns) {
      commit(makeTable(rows, columns), 3, true);
    }

    function addTask() {
      var range = context.range, text = label('taskText');
      if (range.listPrefix && range.blockEnd >= range.end && context.source === readSource()) {
        var at = range.blockEnd;
        var item = '\n' + range.listPrefix + '[ ] ' + text;
        close(true);
        replace(at, at, item, at + item.length);
        return;
      }
      var value = '- [ ] ' + text;
      commit(value, value.length, true);
    }

    function setting(form, key, type, value) {
      var field = element('label', 'preview-insert-field', label(key));
      var input = element('input');
      input.type = type;
      input.required = true;
      input.value = value;
      field.appendChild(input);
      form.appendChild(field);
      return input;
    }

    function showForm(command) {
      panel.textContent = '';
      var form = element('form', 'preview-insert-form');
      form.appendChild(element('strong', '', label(command)));
      var fields = element('div', command === 'customTable' ? 'preview-table-size' : '');
      form.appendChild(fields);
      var first, second;
      if (command === 'customTable') {
        first = setting(fields, 'rows', 'number', '2');
        first.min = '1'; first.max = String(maxRows);
        second = setting(fields, 'columns', 'number', '2');
        second.min = '1'; second.max = String(maxColumns);
      } else {
        var selected = context.range.text;
        if (selected == null) selected = context.source.slice(context.range.start, context.range.end);
        first = setting(fields, 'linkText', 'text', selected);
        second = setting(fields, 'linkUrl', 'text', '');
        second.inputMode = 'url';
        second.dir = 'ltr';
        [first, second].forEach(function (input) {
          input.addEventListener('input', function () { second.setCustomValidity(''); });
        });
      }
      var actions = element('div', 'preview-insert-actions');
      var cancel = button('btn', t('action.cancel'));
      var submit = button('btn btn-primary', label('insert'));
      submit.type = 'submit';
      actions.append(cancel, submit);
      form.appendChild(actions);
      panel.appendChild(form);
      cancel.addEventListener('click', function () { close(true); });
      form.addEventListener('submit', function (event) {
        event.preventDefault();
        if (!form.reportValidity()) return;
        if (command === 'customTable') {
          addTable(first.valueAsNumber, second.valueAsNumber);
        } else {
          var value = makeLink(first.value, second.value);
          if (value) commit(value, value.length, false);
          else {
            second.setCustomValidity(label('invalidLink'));
            second.reportValidity();
          }
        }
      });
      position();
      (command === 'link' && first.value ? second : first).focus();
    }

    function choose(command) {
      if (command === 'table') addTable(2, 2);
      else if (command === 'task') addTask();
      else if (command === 'code') commit('~~~\n\n~~~', 4, true);
      else showForm(command);
    }

    function showCommands() {
      panel.textContent = '';
      var search = element('input', 'preview-insert-search');
      search.type = 'text';
      search.autocomplete = 'off';
      search.spellcheck = false;
      search.placeholder = label('search');
      search.setAttribute('aria-label', search.placeholder);
      search.setAttribute('role', 'combobox');
      search.setAttribute('aria-autocomplete', 'list');
      search.setAttribute('aria-expanded', 'true');
      search.setAttribute('aria-controls', 'previewInsertChoices');
      var choices = element('div', 'preview-insert-choices');
      choices.id = 'previewInsertChoices';
      choices.setAttribute('role', 'listbox');
      panel.append(search, choices);
      var visible = [], active = 0;

      function highlight(next) {
        if (!visible.length) { search.removeAttribute('aria-activedescendant'); return; }
        active = (next + visible.length) % visible.length;
        Array.prototype.forEach.call(choices.children, function (node, i) {
          node.setAttribute('aria-selected', String(i === active));
        });
        search.setAttribute('aria-activedescendant', choices.children[active].id);
        if (choices.children[active].scrollIntoView) choices.children[active].scrollIntoView({ block: 'nearest' });
      }

      function filter() {
        var query = search.value.trim().toLocaleLowerCase();
        visible = commands.filter(function (command) {
          return (label(command.id) + ' ' + command.keywords).toLocaleLowerCase().includes(query);
        });
        choices.textContent = '';
        visible.forEach(function (command) {
          var option = button('preview-insert-option', label(command.id), command.icon);
          option.id = 'previewInsert-' + command.id;
          option.tabIndex = -1;
          option.setAttribute('role', 'option');
          if (command.id === 'table') option.appendChild(element('small', '', '2 × 2'));
          option.addEventListener('mousedown', function (event) { event.preventDefault(); });
          option.addEventListener('click', function () { choose(command.id); });
          choices.appendChild(option);
        });
        highlight(0);
      }

      search.addEventListener('input', function () { filter(); position(); });
      search.addEventListener('keydown', function (event) {
        if (event.isComposing) return;
        if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
          event.preventDefault();
          highlight(active + (event.key === 'ArrowDown' ? 1 : -1));
        } else if (event.key === 'Enter') {
          event.preventDefault();
          if (visible.length) choose(visible[active].id);
          else commit('/' + search.value, search.value.length + 1, false);
        } else if (event.key === '/' && !search.value) {
          event.preventDefault(); commit('/', 1, false);
        }
      });
      filter();
      position();
      search.focus({ preventScroll: true });
    }

    function key(event, range, getRect) {
      if (!range || range.literal || event.key !== '/' || event.ctrlKey || event.metaKey || event.altKey || event.isComposing) return false;
      var source = readSource();
      var selection = view.getSelection();
      var opener = doc.activeElement;
      var rect = getRect() || opener.getBoundingClientRect();
      event.preventDefault();
      event.stopPropagation();
      context = { source: source, range: range, rect: rect, opener: opener,
        selection: selection && selection.rangeCount ? selection.getRangeAt(0).cloneRange() : null };
      panel.setAttribute('aria-label', label('commands'));
      panel.hidden = false;
      showCommands();
      return true;
    }

    function expand(controls, row) {
      var data = tableData.get(controls);
      var source = readSource();
      if (!data || data.source !== source) return;
      var columns = data.columns;
      var lines = source.slice(data.start, data.end).split('\n');
      var expected = data.rows + 2;
      if (lines.length < expected) return;
      var indent = lines[0].match(/^ */)[0];
      var caret;
      if (row) {
        if (data.rows + 1 >= maxRows) return;
        var nextRow = indent + tableRow(Array(columns).fill(''));
        caret = lines.slice(0, expected).join('\n').length + 4 + indent.length;
        lines.splice(expected, 0, nextRow);
      } else {
        if (columns >= maxColumns) return;
        for (var i = 0; i < expected; i++) {
          var cells = splitRow(lines[i]);
          while (cells.length < columns) cells.push('');
          cells.splice(columns, 0, i === 1 ? '---' : '');
          lines[i] = (lines[i].match(/^ */) || [''])[0] + tableRow(cells);
          if (i === 0) caret = lines[i].indexOf('|') + tableRow(cells.slice(0, columns)).length + 2;
        }
      }
      replace(data.start, data.end, lines.join('\n'), data.start + caret);
    }

    function decorate(token, container, start, end) {
      var table = container.tagName === 'TABLE' ? container : container.querySelector('table');
      if (!table) return;
      var controls = table.nextElementSibling;
      if (!controls || !tableData.has(controls)) {
        controls = element('div', 'preview-edit-tools preview-table-tools');
        controls.setAttribute('contenteditable', 'false');
        var row = button('btn preview-edit-control', label('addRow'), 'plus');
        var column = button('btn preview-edit-control', label('addColumn'), 'plus');
        row.addEventListener('click', function () { expand(controls, true); });
        column.addEventListener('click', function () { expand(controls, false); });
        controls.append(row, column);
        table.after(controls);
      }
      tableData.set(controls, { start: start, end: end, source: readSource(), rows: token.rows.length, columns: token.header.length });
      controls.children[0].disabled = token.rows.length + 1 >= maxRows;
      controls.children[1].disabled = token.header.length >= maxColumns;
    }

    function decorateBlock(block, start, end) {
      if (start === end) return;
      var tool = blockData.get(block);
      if (!tool) {
        var list = block.matches('ul, ol');
        var diagram = block.matches('.code-block[data-lang="mermaid"]');
        var toolbar = !diagram && block.querySelector(':scope > .code-bar, :scope > .preview-table-tools');
        var anchor = toolbar || (list ? block.firstElementChild : block);
        var control = button('preview-delete-block', '', 'trash');
        control.setAttribute('contenteditable', 'false');
        tool = { anchor: anchor, button: control };
        blockData.set(block, tool);
        block.setAttribute('data-preview-deletable', '');
        // A thematic break has no children, so its action sits just after it in the gutter.
        if (!anchor || block.matches('hr, img')) {
          control.classList.add('preview-delete-detached');
          block.after(control);
        } else {
          anchor.setAttribute('data-preview-block-actions', toolbar ? 'toolbar' : '');
          anchor.appendChild(control);
        }
        control.addEventListener('mousedown', function (event) { event.preventDefault(); });
        control.addEventListener('click', function (event) {
          event.stopPropagation();
          var source = readSource();
          if (!block.isConnected || tool.source !== source) return;
          var separator = /^[ \t]*\n(?:[ \t]*\n)?/.exec(source.slice(tool.end));
          var end = tool.end + (separator ? separator[0].length : 0);
          replace(tool.start, end, '', tool.start, 'deleteContent');
        });
      }
      tool.source = readSource();
      tool.start = start;
      tool.end = end;
      tool.button.title = label('deleteBlock');
      tool.button.setAttribute('aria-label', tool.button.title);
      // Reconciliation can detach an out-of-flow sibling without replacing its block.
      if (tool.button.classList.contains('preview-delete-detached') && tool.button.previousElementSibling !== block) block.after(tool.button);
    }

    function retainBlocks(blocks) {
      blockData.forEach(function (tool, block) {
        if (blocks.has(block)) return;
        tool.button.remove();
        block.removeAttribute('data-preview-deletable');
        if (tool.anchor) tool.anchor.removeAttribute('data-preview-block-actions');
        blockData.delete(block);
      });
    }

    panel.addEventListener('keydown', function (event) {
      if (event.key === 'Escape' && !event.isComposing) { event.preventDefault(); close(true); }
      event.stopPropagation();
    });
    doc.addEventListener('pointerdown', function (event) {
      if (context && !owns(event.target)) close(false);
    });
    doc.addEventListener('focusin', function (event) {
      if (context && !owns(event.target)) close(false);
    });
    view.addEventListener('resize', function () { if (context) position(); });
    return { key: key, decorate: decorate, decorateBlock: decorateBlock, retainBlocks: retainBlocks,
      reset: function () { close(false); }, owns: owns };
  }

  RV.PreviewEditorTools = { create: create };
}());
