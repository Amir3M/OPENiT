/* Text marks in the reading pane. Ranges are local to a rendered Markdown block. */
(function () {
  'use strict';
  var RV = window.RV = window.RV || {};
  var markAttribute = 'data-rv-reading-mark';
  var types = { highlight: 1, underline: 2, strike: 4, clear: 0 };
  var excluded = 'button, math, .heading-anchor, .footnote-back, .code-bar, .diagram-figure, .diagram-message';

  function clear(root) {
    var parents = new Set();
    Array.prototype.forEach.call(root.querySelectorAll('[' + markAttribute + ']'), function (mark) {
      var parent = mark.parentNode;
      parents.add(parent);
      parent.replaceChild(mark.firstChild, mark);
    });
    parents.forEach(function (parent) { parent.normalize(); });
  }

  function blocks(root) {
    var occurrences = new Map();
    return Array.prototype.map.call(root.children, function (block) {
      var nodes = [], length = 0, hash = 2166136261;
      var walker = document.createTreeWalker(block, NodeFilter.SHOW_TEXT);
      for (var node = walker.nextNode(); node; node = walker.nextNode()) {
        var value = node.data;
        if (!value || node.parentElement.closest(excluded)) continue;
        nodes.push({ node: node, start: length, end: length + value.length });
        length += value.length;
        for (var i = 0; i < value.length; i++) hash = Math.imul(hash ^ value.charCodeAt(i), 16777619);
      }
      var signature = block.nodeName + ':' + length + ':' + (hash >>> 0).toString(16);
      var occurrence = occurrences.get(signature) || 0;
      occurrences.set(signature, occurrence + 1);
      return { key: signature + ':' + occurrence, element: block, nodes: nodes, length: length };
    });
  }

  function ranges(data, block) {
    var list = data[block.key];
    if (!Array.isArray(list)) return [];
    return list.filter(function (item) {
      return Array.isArray(item) && item.every(Number.isInteger) && item.length === 3 &&
        item[0] >= 0 && item[0] < item[1] && item[1] <= block.length && item[2] >= 1 && item[2] <= 7;
    });
  }

  function updateRanges(list, start, end, type) {
    var boundaries = new Set([start, end]);
    list.forEach(function (item) { boundaries.add(item[0]); boundaries.add(item[1]); });
    var points = Array.from(boundaries).sort(function (a, b) { return a - b; });
    var result = [], index = 0;
    for (var i = 0; i + 1 < points.length; i++) {
      var from = points[i], to = points[i + 1];
      while (index < list.length && list[index][1] <= from) index++;
      var flags = index < list.length && list[index][0] <= from ? list[index][2] : 0;
      if (from >= start && to <= end) flags = type ? flags | type : 0;
      if (!flags) continue;
      var last = result[result.length - 1];
      if (last && last[1] === from && last[2] === flags) last[1] = to;
      else result.push([from, to, flags]);
    }
    return result;
  }

  function wrap(node, start, end, flags) {
    var marked = start ? node.splitText(start) : node;
    if (end - start < marked.length) marked.splitText(end - start);
    var span = document.createElement('span');
    span.setAttribute(markAttribute, Object.keys(types).filter(function (type) { return flags & types[type]; }).join(' '));
    marked.parentNode.replaceChild(span, marked);
    span.appendChild(marked);
  }

  function paint(root, data, renderedBlocks) {
    if (!renderedBlocks) clear(root);
    if (!Object.keys(data).length) return;
    (renderedBlocks || blocks(root)).forEach(function (block) {
      var list = ranges(data, block), index = list.length - 1;
      // Work backwards so splitting a text node preserves the earlier offsets.
      for (var i = block.nodes.length - 1; i >= 0 && index >= 0; i--) {
        var text = block.nodes[i];
        while (index >= 0 && list[index][0] >= text.end) index--;
        for (; index >= 0 && list[index][1] > text.start; index--) {
          var item = list[index];
          wrap(text.node, Math.max(0, item[0] - text.start), Math.min(text.end, item[1]) - text.start, item[2]);
          if (item[0] < text.start) break;
        }
      }
    });
  }

  function apply(root, selection, data, type) {
    var updated = Object.assign({}, data);
    blocks(root).forEach(function (block) {
      var list = ranges(data, block), start = null, end = null;
      function commit() {
        if (start !== null) list = updateRanges(list, start, end, type);
        start = null;
      }
      block.nodes.forEach(function (text) {
        var node = text.node;
        if (!selection.intersectsNode(node) || !node.parentElement.getClientRects().length) { commit(); return; }
        var from = node === selection.startContainer ? selection.startOffset : 0;
        var to = node === selection.endContainer ? selection.endOffset : node.length;
        if (from >= to) return;
        if (end !== text.start + from) commit();
        if (start === null) start = text.start + from;
        end = text.start + to;
      });
      commit();
      if (list.length) updated[block.key] = list;
      else delete updated[block.key];
    });
    return updated;
  }

  function sameRanges(a, b) { return JSON.stringify(a) === JSON.stringify(b); }

  function layout(renderedBlocks, source, parts) {
    var byElement = new Map(parts.map(function (part) { return [part.el, part]; }));
    var ordered = [], byKey = new Map(), offset = 0;
    renderedBlocks.forEach(function (block) {
      if (!block.length) return;
      var text = block.nodes.map(function (entry) { return entry.node.data; }).join('');
      var item = { key: block.key, length: block.length, text: text, start: offset, end: offset + text.length,
        part: byElement.get(block.element) };
      offset = item.end + 2;
      ordered.push(item); byKey.set(item.key, item);
    });
    return { source: source, text: ordered.map(function (item) { return item.text; }).join('\n\n'), ordered: ordered, byKey: byKey };
  }

  function diff(before, after) {
    var start = 0, oldEnd = before.length, newEnd = after.length;
    while (start < oldEnd && start < newEnd && before[start] === after[start]) start++;
    while (oldEnd > start && newEnd > start && before[oldEnd - 1] === after[newEnd - 1]) { oldEnd--; newEnd--; }
    return { start: start, oldEnd: oldEnd, newEnd: newEnd };
  }

  function exactEdit(before, after, start, oldEnd, newEnd) {
    return Number.isInteger(start) && start >= 0 && oldEnd >= start && newEnd >= start &&
      oldEnd <= before.length && newEnd <= after.length && before.slice(0, start) === after.slice(0, start) &&
      before.slice(oldEnd) === after.slice(newEnd);
  }

  function sourceDiff(before, after, hint, caret) {
    if (hint && typeof hint.replacement === 'string') {
      var end = hint.start + hint.replacement.length;
      if (after.slice(hint.start, end) === hint.replacement && exactEdit(before, after, hint.start, hint.end, end)) {
        return { start: hint.start, oldEnd: hint.end, newEnd: end };
      }
    }
    var result = diff(before, after), delta = after.length - before.length;
    // In Source mode a collapsed editor caret distinguishes insert/delete positions in runs of repeated text.
    if (delta > 0 && result.start === result.oldEnd && exactEdit(before, after, caret - delta, caret - delta, caret)) {
      return { start: caret - delta, oldEnd: caret - delta, newEnd: caret };
    }
    if (delta < 0 && result.start === result.newEnd && exactEdit(before, after, caret, caret - delta, caret)) {
      return { start: caret, oldEnd: caret - delta, newEnd: caret };
    }
    return result;
  }

  function visibleOffset(render, offset) {
    if (offset === 0) return 0;
    if (offset === render.source.length) return render.text.length;
    var block = render.ordered.find(function (item) {
      return item.part && item.part.exact && offset >= item.part.start && offset <= item.part.end;
    });
    if (!block) return null;
    var part = block.part, raw = render.source.slice(part.start, part.end);
    var direct = raw.indexOf(block.text);
    if (direct >= 0 && raw.indexOf(block.text, direct + 1) < 0) {
      return block.start + Math.max(0, Math.min(block.length, offset - part.start - direct));
    }
    // Reuse the preview editor's Markdown projection for formatting, entities, tables, and nested lists.
    var map = RV.PreviewEditor && RV.PreviewEditor.mapText && RV.PreviewEditor.mapText(part, render.source);
    if (!map) return null;
    var walker = document.createTreeWalker(part.el, NodeFilter.SHOW_TEXT), offsets = new Map(), text = [];
    var length = 0;
    while (walker.nextNode()) {
      var node = walker.currentNode;
      if (!node.data || node.parentElement.closest(excluded)) continue;
      offsets.set(node, length); text.push(node.data); length += node.length;
    }
    if (text.join('') !== block.text) return null;
    for (var i = 0; i < map.entries.length; i++) {
      var entry = map.entries[i], nodeOffset = offsets.get(entry.node);
      if (nodeOffset != null && entry.start >= offset) return block.start + nodeOffset + entry.offset;
    }
    return block.end;
  }

  function visibleDiff(before, after, hint, caret) {
    var raw = sourceDiff(before.source, after.source, hint, caret);
    var start = visibleOffset(before, raw.start), nextStart = visibleOffset(after, raw.start);
    var oldEnd = visibleOffset(before, raw.oldEnd), newEnd = visibleOffset(after, raw.newEnd);
    if (start !== null && start === nextStart && oldEnd !== null && newEnd !== null &&
        exactEdit(before.text, after.text, start, oldEnd, newEnd)) {
      return { start: start, oldEnd: oldEnd, newEnd: newEnd };
    }
    return diff(before.text, after.text);
  }

  function wordCharacter(value) {
    return !!value && /[\p{L}\p{M}\p{N}_\u200c\u200d]/u.test(value);
  }

  function updatedRange(start, end, edit, before, after) {
    var left = edit.start, right = edit.oldEnd, next = edit.newEnd, delta = next - right;
    if (left === right && delta > 0) {
      // At the edge of a marked word, continuous typing inherits the mark until a word boundary.
      if (end === left && wordCharacter(before.charAt(left - 1))) {
        var cursor = left;
        while (cursor < next && wordCharacter(after.charAt(cursor))) cursor++;
        return [start, cursor];
      }
      if (start === left && wordCharacter(before.charAt(left))) {
        var cursor = next;
        while (cursor > left && wordCharacter(after.charAt(cursor - 1))) cursor--;
        return [cursor, end + delta];
      }
    }
    if (end <= left) return [start, end];
    if (start >= right) return [start + delta, end + delta];
    return [Math.min(start, left), end > right ? end + delta : next];
  }

  function remapper(before, after, hint, caret) {
    var edit = visibleDiff(before, after, hint, caret);
    return function (data) {
      var next = Object.assign({}, data);
      before.ordered.forEach(function (block) { delete next[block.key]; });
      Object.keys(data).forEach(function (key) {
        var block = before.byKey.get(key);
        if (!block) return;
        ranges(data, block).forEach(function (range) {
          var offsets = updatedRange(block.start + range[0], block.start + range[1], edit, before.text, after.text);
          var start = offsets[0], end = offsets[1], low = 0, high = after.ordered.length;
          while (low < high) {
            var mid = (low + high) >>> 1;
            if (after.ordered[mid].end <= start) low = mid + 1;
            else high = mid;
          }
          for (var i = low; i < after.ordered.length && after.ordered[i].start < end; i++) {
            var item = after.ordered[i], from = Math.max(0, start - item.start), to = Math.min(item.length, end - item.start);
            if (from < to) next[item.key] = updateRanges(ranges(next, item), from, to, range[2]);
          }
        });
      });
      return next;
    };
  }

  function changes(before, after) {
    var keys = new Set(Object.keys(before).concat(Object.keys(after)));
    var patch = [];
    keys.forEach(function (key) {
      if (!sameRanges(before[key], after[key])) patch.push({ key: key, before: before[key], after: after[key] });
    });
    return patch;
  }

  function historyState(data, patch, field) {
    var next = Object.assign({}, data);
    patch.forEach(function (entry) {
      if (entry[field]) next[entry.key] = entry[field];
      else delete next[entry.key];
    });
    return next;
  }

  function remapHistory(stack, data, mapped, remap, redo) {
    var result = [], expected = redo ? 'before' : 'after', destination = redo ? 'after' : 'before';
    for (var i = stack.length - 1; i >= 0; i--) {
      var patch = stack[i];
      if (patch.some(function (entry) { return !sameRanges(data[entry.key], entry[expected]); })) break;
      data = historyState(data, patch, destination);
      var next = remap(data);
      var rebased = redo ? changes(mapped, next) : changes(next, mapped);
      if (rebased.length) result.push(rebased);
      mapped = next;
    }
    return result.reverse();
  }

  function pushHistory(stack, patch) {
    stack.push(patch);
    if (stack.length > 100) stack.shift();
  }

  function init(app, getMarks, saveMarks, documentKey) {
    var root = app.el.preview, scroll = app.el.previewScroll;
    var menu = document.getElementById('readingMarks');
    var active = null, frame = 0, selecting = false;
    var histories = new Map(), renders = new WeakMap();

    function reading() {
      return app.state.hasDocument && app.state.mode !== 'write' && app.state.format === 'markdown' &&
        (!app.state.editPreview || app.state.readingFocus);
    }
    function refreshHistory() { if (RV.Shell) RV.Shell.refresh(); }
    function historyStack(redo) {
      var history = reading() && histories.get(documentKey());
      return history && (redo ? history.redo : history.undo);
    }
    RV.Annotations.canUndo = function (redo) {
      var stack = historyStack(redo);
      return !!(stack && stack.length);
    };
    RV.Annotations.undo = function (redo) {
      var from = historyStack(redo);
      if (!from || !from.length) return false;
      var key = documentKey(), history = histories.get(key);
      var expected = redo ? 'before' : 'after', destination = redo ? 'after' : 'before';
      var patch = from[from.length - 1], marks = getMarks();
      // Keep marks changed in another window when undoing a local action.
      if (patch.some(function (edit) { return !sameRanges(marks[edit.key], edit[expected]); })) {
        histories.delete(key); refreshHistory();
        return true;
      }
      var next = historyState(marks, patch, destination);
      if (saveMarks(next)) {
        from.pop();
        pushHistory(redo ? history.undo : history.redo, patch);
        history.version++;
        dismiss(); paint(root, next); refreshHistory();
      }
      return true;
    };

    function hide() { menu.hidden = true; active = null; }
    function dismiss() {
      var focused = menu.contains(document.activeElement);
      hide();
      if (focused) scroll.focus({ preventScroll: true });
    }
    function position() {
      frame = 0;
      if (selecting || !reading()) { hide(); return; }
      var selection = window.getSelection();
      if (!selection || selection.isCollapsed || !selection.rangeCount ||
          !root.contains(selection.anchorNode) || !root.contains(selection.focusNode)) {
        if (!menu.contains(document.activeElement)) hide();
        return;
      }
      var range = selection.getRangeAt(0);
      if (!range.toString().trim() || !range.getClientRects) { hide(); return; }
      var clip = scroll.getBoundingClientRect();
      var visible = Array.prototype.filter.call(range.getClientRects(), function (rect) {
        return rect.width && rect.height && rect.bottom > Math.max(0, clip.top) &&
          rect.top < Math.min(innerHeight, clip.bottom) && rect.right > clip.left && rect.left < clip.right;
      });
      if (!visible.length) { hide(); return; }
      var first = visible[0], last = visible[visible.length - 1];
      active = { range: range.cloneRange(), documentId: app.state.documentId };
      menu.hidden = false;
      var width = menu.offsetWidth, height = menu.offsetHeight;
      var below = last.bottom + 8, fitsBelow = below + height <= innerHeight - 8;
      var anchor = fitsBelow ? last : first;
      var top = fitsBelow ? below : first.top - height - 8;
      menu.style.left = Math.max(8, Math.min(innerWidth - width - 8, (anchor.left + anchor.right - width) / 2)) + 'px';
      menu.style.top = Math.max(8, top) + 'px';
    }
    function schedule() { if (!frame) frame = requestAnimationFrame(position); }

    document.addEventListener('selectionchange', schedule);
    document.addEventListener('scroll', function () { if (active) schedule(); }, true);
    window.addEventListener('resize', schedule);
    document.addEventListener('pointerdown', function (event) {
      if (!menu.contains(event.target)) hide();
      selecting = event.pointerType === 'mouse' && event.button === 0 && root.contains(event.target);
    });
    document.addEventListener('focusin', function (event) {
      if (active && !menu.contains(event.target) && !scroll.contains(event.target)) hide();
    });
    window.addEventListener('pointerup', function () { if (selecting) { selecting = false; schedule(); } });
    window.addEventListener('pointercancel', function () { selecting = false; });
    window.addEventListener('blur', function () { selecting = false; hide(); });
    menu.addEventListener('pointerdown', function (event) { event.preventDefault(); });
    menu.addEventListener('click', function (event) {
      var button = event.target.closest('[data-reading-mark]');
      if (!button || !active || !reading() || active.documentId !== app.state.documentId) return;
      var type = types[button.getAttribute('data-reading-mark')];
      var data = getMarks(), next = apply(root, active.range, data, type);
      window.getSelection().removeAllRanges();
      dismiss();
      var patch = changes(data, next);
      if (!patch.length || !saveMarks(next)) return;
      var key = documentKey();
      var history = histories.get(key) || { undo: [], redo: [], version: 0 };
      pushHistory(history.undo, patch);
      history.redo.length = 0;
      history.version++;
      histories.set(key, history);
      var rendered = renders.get(app.el.editor);
      if (rendered && !rendered.layout && rendered.key === key) {
        rendered.layout = layout(blocks(root), rendered.source, rendered.parts);
      }
      paint(root, next); refreshHistory();
    });
    document.addEventListener('keydown', function (event) {
      if (!active || event.defaultPrevented || event.isComposing) return;
      if (event.key === 'Escape') {
        event.preventDefault(); event.stopPropagation();
        window.getSelection().removeAllRanges(); dismiss();
      } else if (scroll.contains(event.target) && (event.key === 'ContextMenu' || (event.shiftKey && event.key === 'F10'))) {
        event.preventDefault(); event.stopPropagation(); menu.querySelector('button').focus();
      }
    }, true);
    return function (data, renderedSource, parts, editHint) {
      dismiss();
      if (typeof renderedSource !== 'string' || !Array.isArray(parts)) { paint(root, data); return; }
      var editor = app.el.editor, key = documentKey(), previous = renders.get(editor), history = histories.get(key);
      var rendered = { key: key, source: renderedSource, parts: parts, layout: null };
      var renderedBlocks = null;
      var inverse = previous && previous.key === key && previous.inverse;
      if (key && (Object.keys(data).length || history || inverse)) {
        clear(root);
        renderedBlocks = blocks(root);
        rendered.layout = layout(renderedBlocks, renderedSource, parts);
        if (previous && previous.key === key && previous.layout && previous.source !== renderedSource) {
          var caret = editor.selectionStart === editor.selectionEnd ? editor.selectionEnd : null;
          var remap = remapper(previous.layout, rendered.layout, editHint, caret);
          // Undoing a source edit can restore a mark whose entire text was deleted.
          var undoSource = inverse && inverse.source === renderedSource && inverse.patch.every(function (entry) {
            return sameRanges(data[entry.key], entry.after);
          });
          var next = undoSource ? historyState(data, inverse.patch, 'before') : remap(data);
          var patch = changes(data, next);
          if (patch.length && !saveMarks(next)) {
            paint(root, data, renderedBlocks);
            return;
          }
          if (patch.length || history) rendered.inverse = { source: previous.source, patch: patch,
            history: history && { undo: history.undo, redo: history.redo, version: history.version } };
          if (history) {
            var original = undoSource && inverse.history;
            if (original && original.version === history.version) {
              history.undo = original.undo; history.redo = original.redo;
            } else {
              history.undo = remapHistory(history.undo, data, next, remap, false);
              history.redo = remapHistory(history.redo, data, next, remap, true);
            }
            refreshHistory();
          }
          data = next;
        } else if (inverse && previous.source === renderedSource) {
          rendered.inverse = inverse;
        }
      }
      renders.set(editor, rendered);
      paint(root, data, renderedBlocks);
    };
  }

  RV.Annotations = { init: init, clear: clear };
}());
