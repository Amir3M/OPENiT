/* Map the rendered text back to Markdown so typing preserves the surrounding source. */
(function () {
  'use strict';
  var RV = window.RV = window.RV || {};
  var marker = 'data-preview-text-editor';
  var ignored = '.heading-anchor, .section-tools, .code-bar, .footnote-label, .footnote-ref, .footnote-back, button, svg';
  var entityDecoder = document.createElement('textarea');

  function view(text, first) {
    return { text: text, positions: Array.from({ length: text.length }, function (_, i) { return first + i; }), empty: first };
  }

  function slice(source, start, end) {
    return { text: source.text.slice(start, end), positions: source.positions.slice(start, end),
      ends: source.ends && source.ends.slice(start, end),
      empty: start < source.positions.length ? source.positions[start] :
        (start ? (source.ends ? source.ends[start - 1] : source.positions[start - 1] + 1) : source.empty) };
  }

  // Marked removes the list/quote prefixes from nested tokens. Keep their remaining characters mapped to disk offsets.
  function locate(source, text, from) {
    if (!text) return { part: slice(source, from, from), end: from };
    var direct = source.text.indexOf(text, from);
    if (direct === from || text.indexOf('\n') < 0) {
      return direct < 0 ? null : { part: slice(source, direct, direct + text.length), end: direct + text.length };
    }
    var lines = text.split('\n'), start = source.text.indexOf(lines[0], from);
    while (start >= 0 && (direct < 0 || start < direct)) {
      var cursor = start, positions = [], valid = true;
      for (var row = 0; row < lines.length; row++) {
        var line = lines[row];
        if (row && !source.text.startsWith(line, cursor)) {
          var prefix = /^[ \t]*(?:>[ \t]?)*[ \t]*/.exec(source.text.slice(cursor))[0];
          for (var skip = 1; skip <= prefix.length; skip++) {
            if (source.text.startsWith(line, cursor + skip)) { cursor += skip; break; }
          }
        }
        var expected = line + (row + 1 < lines.length ? '\n' : '');
        if (!source.text.startsWith(expected, cursor)) { valid = false; break; }
        for (var i = 0; i < expected.length; i++) positions.push(source.positions[cursor + i]);
        cursor += expected.length;
      }
      if (valid) return { part: { text: text, positions: positions, empty: source.positions[start] }, end: cursor };
      start = lines[0] ? source.text.indexOf(lines[0], start + 1) : -1;
    }
    return direct < 0 ? null : { part: slice(source, direct, direct + text.length), end: direct + text.length };
  }

  function decoded(raw, offset, html) {
    if (!html) return null;
    var entity = /^&(?:#x[0-9a-f]+|#\d+|[a-z][a-z0-9]+);/i.exec(raw.slice(offset));
    if (!entity) return null;
    entityDecoder.innerHTML = entity[0];
    return { text: entityDecoder.value, width: entity[0].length };
  }

  function literal(projected, source, options) {
    options = options || {};
    var raw = source.text;
    for (var i = 0; i < raw.length;) {
      var tag = options.tags && /^(?:<!--[\s\S]*?-->|<\/?[a-z](?:[^>"']|"[^"]*"|'[^']*')*>)/i.exec(raw.slice(i));
      if (tag) { i += tag[0].length; continue; }
      var character = decoded(raw, i, options.entities);
      var text = character ? character.text : raw[i], width = character ? character.width : 1;
      if (!character && options.escapes && raw[i] === '\\' && /[^\s\w]/.test(raw[i + 1] || '')) {
        text = raw[i + 1]; width = 2;
      }
      for (var j = 0; j < text.length; j++) {
        projected.push({ char: text[j], start: source.positions[i], end: source.ends ? source.ends[i + width - 1] : source.positions[i + width - 1] + 1 });
      }
      i += width;
    }
  }

  function children(tokens, source, projected) {
    var cursor = 0;
    (tokens || []).forEach(function (token) {
      var found = locate(source, token.raw, cursor);
      if (!found) return;
      cursor = found.end;
      collect(token, found.part, projected);
    });
  }

  function collect(token, source, projected) {
    if (['checkbox', 'space', 'image', 'hr', 'br', 'def', 'table'].indexOf(token.type) >= 0) return;
    if (token.type === 'html') {
      literal(projected, source, { tags: true, entities: true });
      return;
    }
    if (token.type === 'escape') { literal(projected, source, { escapes: true }); return; }
    if (token.type === 'footnoteRef' && projected.notes.has(token.label)) return;
    if (token.type === 'list') { children(token.items, source, projected); return; }
    if (token.type === 'list_item' || token.type === 'blockquote') { children(token.tokens, source, projected); return; }
    var from = 0;
    if (token.type === 'code' && /^[ \t]*(?:`{3,}|~{3,})/.test(source.text)) from = source.text.indexOf('\n') + 1;
    else if (token.type === 'heading') from = (/^[ \t]*#{1,6}[ \t]+/.exec(source.text) || [''])[0].length;
    else if (token.type === 'link' && /^[\[<]/.test(source.text)) from = 1;
    else if (token.type === 'strong' || token.type === 'del') from = 2;
    else if (token.type === 'em') from = 1;
    else if (token.type === 'codespan') from = (/^`+/.exec(source.text) || [''])[0].length;
    else if (token.type === 'footnote') from = source.text.indexOf(']:') + 2;
    var found = typeof token.text === 'string' && locate(source, token.text, from);
    var content = found ? found.part : source;
    var first = projected.length;
    if (token.tokens) children(token.tokens, content, projected);
    else if (token.type === 'codespan' && !found) {
      var raw = source.text.slice(from, -from);
      var left = /^ .+ $/s.test(raw) ? from + 1 : from;
      var right = source.text.length - from - (left > from ? 1 : 0);
      content = slice(source, left, right);
      content.text = content.text.replace(/\n/g, ' ');
      literal(projected, content);
    } else literal(projected, content, { entities: !/^(code|codespan|escape)$/.test(token.type) });
    if (/^(strong|em|del|link|codespan)$/.test(token.type) && projected.length > first) {
      var end = source.positions.length - 1;
      projected.wrappers.push({ first: projected[first].start, last: projected[projected.length - 1].end,
        start: source.positions[0], end: source.ends ? source.ends[end] : source.positions[end] + 1 });
    }
  }

  function tableCells(token, source) {
    var cells = [], offset = 0, rowIndex = -1;
    source.text.split('\n').forEach(function (line, index) {
      var first = /^\s*\|/.test(line) ? line.indexOf('|') + 1 : 0;
      var last = /(^|[^\\])\|[ \t]*$/.test(line) ? line.lastIndexOf('|') : line.length;
      var row = index === 0 ? token.header : index === 1 ? null : token.rows[++rowIndex];
      if (row) {
        var cursor = first;
        row.forEach(function (cell) {
          var i = cursor;
          for (; i < last; i++) {
            if (line[i] === '\\' && line[i + 1] === '|') { i++; continue; }
            if (line[i] === '|') break;
          }
          var raw = line.slice(cursor, i), start = offset + cursor + raw.length - raw.trimStart().length;
          var cellView = slice(source, start, start + raw.trim().length);
          var rawText = [], indexes = [], ends = [];
          for (var j = 0; j < cellView.text.length; j++) {
            indexes.push(cellView.positions[j]);
            if (cellView.text[j] === '\\' && cellView.text[j + 1] === '|') j++;
            rawText.push(cellView.text[j]); ends.push(cellView.positions[j] + 1);
          }
          cells.push({ token: cell, view: { text: rawText.join(''), positions: indexes, ends: ends, empty: cellView.empty } });
          cursor = Math.min(last, i + 1);
        });
      }
      offset += line.length + 1;
    });
    return cells;
  }

  function textMap(host, token, source) {
    var projected = [], entries = [], cursor = 0;
    projected.wrappers = [];
    projected.notes = new Set(Array.from(host.querySelectorAll('.footnote-ref')).map(function (node) { return node.textContent; }));
    collect(token, source, projected);
    var walker = document.createTreeWalker(host, NodeFilter.SHOW_TEXT);
    while (walker.nextNode()) {
      var node = walker.currentNode;
      if (node.parentElement.closest(ignored)) continue;
      for (var i = 0; i < node.length; i++) {
        var char = node.data[i], item = projected[cursor];
        if (/\s/.test(char) && (!item || !/\s/.test(item.char))) continue;
        while (item && /\s/.test(item.char) && !/\s/.test(char)) item = projected[++cursor];
        if (!item || (item.char !== char && !(/\s/.test(char) && /\s/.test(item.char)))) return null;
        entries.push({ node: node, offset: i, start: item.start, end: item.end });
        cursor++;
      }
    }
    if (projected.slice(cursor).some(function (item) { return !/\s/.test(item.char); })) return null;
    return { entries: entries, wrappers: projected.wrappers };
  }

  function blockView(part, source) {
    return view(source.slice(part.start, part.end), part.start);
  }

  function mapText(part, source) {
    var raw = blockView(part, source);
    if (part.token.type !== 'table') return textMap(part.el, part.token, raw);
    var cells = tableCells(part.token, raw);
    var mapped = { entries: [], wrappers: [] };
    var hosts = part.el.querySelectorAll('th, td');
    if (hosts.length !== cells.length) return null;
    for (var i = 0; i < cells.length; i++) {
      var map = textMap(hosts[i], cells[i].token, cells[i].view);
      if (!map) return null;
      map.entries.forEach(function (entry) { mapped.entries.push(entry); });
      map.wrappers.forEach(function (wrapper) { mapped.wrappers.push(wrapper); });
    }
    return mapped;
  }

  function create(api) {
    var root = api.preview, hosts = [], models = new WeakMap(), composition = null, mountedSource = '', logicalCaret = null;
    var tools = RV.PreviewEditorTools.create(api);

    function model(host) {
      var data = models.get(host);
      var map = data && textMap(host, data.token, data.view);
      if (!map) return null;
      map.empty = data.view.empty; map.kind = data.kind;
      return map;
    }

    function boundary(map, node, offset, end) {
      if (!map || !map.entries) return null;
      if (!map.entries.length) return map.empty;
      var point = document.createRange(), before = null, after = null;
      point.setStart(node, offset); point.collapse(true);
      for (var i = 0; i < map.entries.length; i++) {
        var item = map.entries[i];
        if (point.comparePoint(item.node, item.offset) >= 0) { after = item.start; break; }
        before = item.end;
      }
      return end && before !== null ? before : (after === null ? before : after);
    }

    function sourceRange(host, range) {
      if (mountedSource !== api.readSource()) return null;
      if (!range) {
        var selection = window.getSelection();
        range = selection.rangeCount && selection.getRangeAt(0);
      }
      if (!range || !host.contains(range.startContainer) || !host.contains(range.endContainer)) return null;
      var map = model(host);
      var start = boundary(map, range.startContainer, range.startOffset, false);
      var collapsed = range.startContainer === range.endContainer && range.startOffset === range.endOffset;
      if (collapsed && map && map.entries) {
        var previous = map.entries.find(function (item) { return item.node === range.startContainer && item.offset === range.startOffset - 1; });
        var next = map.entries.find(function (item) { return item.node === range.startContainer && item.offset === range.startOffset; });
        if (previous && !next) start = previous.end;
        if (logicalCaret && logicalCaret.node === range.startContainer && logicalCaret.offset === range.startOffset) start = logicalCaret.source;
      }
      var end = collapsed ? start : boundary(map, range.endContainer, range.endOffset, true);
      if (start === null || end === null || start > end) return null;
      var data = models.get(host);
      return { start: start, end: end, map: map, blockStart: data.start, blockEnd: data.end, literal: data.kind === 'code',
        listPrefix: data.listPrefix,
        text: !collapsed && typeof range.cloneContents === 'function' ? range.toString() : '' };
    }

    function focus(offset) {
      var best = null;
      hosts.forEach(function (host) {
        var data = models.get(host);
        if (best && best.distance === 0) return;
        if (offset < data.start - 4 || offset > data.end + 4) return;
        var map = model(host);
        if (!map || !map.entries) return;
        if (!map.entries.length && offset === map.empty) { best = { host: host, node: host, at: 0, distance: 0 }; return; }
        map.entries.forEach(function (item) {
          var distance = Math.min(Math.abs(item.start - offset), Math.abs(item.end - offset));
          if (!best || distance < best.distance) best = { host: host, node: item.node,
            at: item.offset + (Math.abs(item.end - offset) < Math.abs(item.start - offset) ? 1 : 0), distance: distance };
        });
      });
      if (!best) return false;
      best.host.focus({ preventScroll: true });
      var selection = window.getSelection(), range = document.createRange();
      range.setStart(best.node, best.at); range.collapse(true);
      selection.removeAllRanges(); selection.addRange(range);
      logicalCaret = { node: best.node, offset: best.at, source: offset };
      return true;
    }

    function mount(parts, source, caret) {
      var prior = hosts;
      hosts = []; models = new WeakMap(); mountedSource = source; logicalCaret = null;
      var deletable = new Set();
      function add(host, info, token, source, kind, listPrefix) {
        if (!host) return;
        host.setAttribute(marker, '');
        host.setAttribute('contenteditable', 'plaintext-only');
        hosts.push(host); models.set(host, {
          token: token, view: source, start: info.start, end: info.end, kind: kind, listPrefix: listPrefix
        });
        host.querySelectorAll(ignored + ', input').forEach(function (node) { node.setAttribute('contenteditable', 'false'); });
      }
      parts.forEach(function (part) {
        var element = part.el, token = part.token;
        var raw = blockView(part, source);
        if (token.type === 'table') {
          var cells = tableCells(token, raw);
          element.querySelectorAll('th, td').forEach(function (cell, i) {
            if (cells[i]) add(cell, part, cells[i].token, cells[i].view, 'table');
          });
          tools.decorate(token, element, part.start, part.end);
        } else if (token.type === 'code') {
          if (!token.text && raw.text.includes('\n')) raw.empty = part.start + raw.text.indexOf('\n') + 1;
          if (element.getAttribute('data-lang') !== 'mermaid') add(element.querySelector('pre > code'), part, token, raw, 'code');
        } else if (token.type !== 'hr') {
          if (token.type === 'heading' && !token.text) raw.empty = part.end;
          var list = token.type === 'list' && /^( {0,3})([-*+]|\d{1,9}[.)])[ \t]+/.exec(raw.text);
          var prefix;
          if (list) {
            var bullet = token.ordered ? (token.start + token.items.length) + list[2].slice(-1) : list[2];
            prefix = list[1] + bullet + ' ';
          }
          add(element, part, token, raw, 'text', prefix);
        }
        if (part.end > part.start) {
          tools.decorateBlock(element, part.start, part.end);
          deletable.add(element);
        }
      });
      tools.retainBlocks(deletable);
      prior.forEach(function (host) {
        if (models.has(host)) return;
        host.removeAttribute(marker); host.removeAttribute('contenteditable');
      });
      if (!parts.length) tools.reset();
      if (caret !== undefined && caret !== null) focus(caret);
    }

    function target(event) { return event.target.closest && event.target.closest('[' + marker + ']'); }
    root.addEventListener('pointerdown', function () { logicalCaret = null; });

    function removeTaskMarker(host) {
      var selection = window.getSelection();
      if (!api.getTasks || !selection || !selection.isCollapsed || !selection.anchorNode) return false;
      var anchor = selection.anchorNode;
      var item = (anchor.nodeType === 1 ? anchor : anchor.parentElement).closest('.task-list-item');
      if (!item || !host.contains(item)) return false;
      var box = item.querySelector('input[data-rv-task]');
      if (!box || box.closest('li') !== item) return false;
      var task = api.getTasks()[Number(box.getAttribute('data-rv-task'))];
      var source = api.readSource();
      if (!task || !RV.Tasks.isMarker(source.slice(task.start, task.end))) return false;
      var range = sourceRange(host);
      if (!range) return false;
      var first = range.map.entries.find(function (entry) {
        return entry.node.parentElement.closest('li') === item && /\S/.test(entry.node.data[entry.offset]);
      });
      var end = task.end + (/[ \t]/.test(source.charAt(task.end)) ? 1 : 0);
      if (range.start < end || range.start > (first ? first.start : end)) return false;
      return api.replace(task.start, end, '', task.start, 'deleteContentBackward');
    }
    function insert(host, range, text, inputType) {
      if (!range) { api.unmapped(); return; }
      text = text.replace(/\r\n?/g, '\n');
      if (range.map.kind === 'table') text = text.replace(/\n/g, ' ').replace(/\|/g, '\\|');
      var offset = range.start + text.length;
      return api.replace(range.start, range.end, text, offset, inputType);
    }

    root.addEventListener('keydown', function (event) {
      var host = target(event);
      if (!host || event.isComposing || event.keyCode === 229) return;
      if ((event.ctrlKey || event.metaKey) && !event.altKey && api.undoKey(event)) return;
      if (/^(Arrow|Page|Home|End)/.test(event.key)) logicalCaret = null;
      var range = sourceRange(host);
      if (tools.key(event, range, function () {
        var selection = window.getSelection();
        var rect = selection.rangeCount && selection.getRangeAt(0).getBoundingClientRect();
        return rect && rect.height ? rect : host.getBoundingClientRect();
      })) return;
      if (event.key === 'Enter' && !event.ctrlKey && !event.metaKey && !event.altKey && range) {
        event.preventDefault();
        if (range.map.kind === 'table') {
          var table = host.closest('table'), next = hosts[hosts.indexOf(host) + 1];
          if (next && table.contains(next)) next.focus();
        } else {
          var newline = range.map.kind === 'code' ? '\n' : (event.shiftKey ? '  \n' : '\n\n');
          insert(host, range, newline, 'insertParagraph');
        }
      }
    });

    root.addEventListener('beforeinput', function (event) {
      var host = target(event);
      if (!host || event.isComposing || composition || !event.cancelable) return;
      event.preventDefault();
      var type = event.inputType || 'insertText';
      if (type === 'historyUndo' || type === 'historyRedo') { api.undo(type === 'historyRedo'); return; }
      if (type === 'deleteContentBackward' && removeTaskMarker(host)) return;
      var ranges = event.getTargetRanges && event.getTargetRanges();
      var range = sourceRange(host, ranges && ranges[0]) || sourceRange(host);
      if (!range) { api.unmapped(); return; }
      if (/^delete/.test(type)) {
        if (range.start === range.end) {
          var items = range.map.entries;
          var previous = items.filter(function (item) { return item.end <= range.start; }).pop();
          var following = items.find(function (item) { return item.start >= range.end; });
          if (/backward/i.test(type) && previous) range.start = previous.start;
          else if (/forward/i.test(type) && following) range.end = following.end;
        }
        if (range.start !== range.end) {
          range.map.wrappers.forEach(function (wrapper) {
            if (range.start <= wrapper.first && range.end >= wrapper.last) {
              range.start = Math.min(range.start, wrapper.start);
              range.end = Math.max(range.end, wrapper.end);
            }
          });
          insert(host, range, '', type);
        }
      } else if (type === 'insertParagraph' || type === 'insertLineBreak') {
        var newline = range.map.kind === 'code' ? '\n' : '\n\n';
        insert(host, range, newline, type);
      } else if (typeof event.data === 'string') insert(host, range, event.data, type);
    });

    root.addEventListener('paste', function (event) {
      var host = target(event);
      if (!host || !event.clipboardData) return;
      var range = sourceRange(host);
      if (range && range.map.kind !== 'code' && api.pasteImages && api.pasteImages(event, function () {
        var current = models.has(host) && sourceRange(host);
        return current && range.start === current.start && range.end === current.end;
      }, function (text) {
        return insert(host, range, text, 'insertFromPaste');
      })) return;
      event.preventDefault();
      insert(host, range, event.clipboardData.getData('text/plain'), 'insertFromPaste');
    });

    root.addEventListener('compositionstart', function (event) {
      var host = target(event);
      if (host) composition = { range: sourceRange(host), host: host, source: mountedSource };
    });
    root.addEventListener('compositionend', function (event) {
      var prior = composition;
      composition = null;
      if (!prior || !models.has(prior.host) || prior.source !== api.readSource()) return;
      api.invalidate();
      if (event.data && prior.range) insert(prior.host, prior.range, event.data, 'insertCompositionText');
      else api.render(prior.range && prior.range.start);
    });

    return { mount: mount, focus: focus, resetTools: tools.reset, ownsTools: tools.owns,
      caret: function () {
        var host = document.activeElement;
        var range = models.has(host) && !composition && sourceRange(host);
        return range ? range.start : null;
      },
      hasFocus: function () { return models.has(document.activeElement); }
    };
  }

  RV.PreviewEditor = { create: create, mapText: mapText };
}());
