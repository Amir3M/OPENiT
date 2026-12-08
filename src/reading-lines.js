/* Visual reading guides and bookmarks use rendered text positions without editing Markdown. */
(function () {
  'use strict';
  var RV = window.RV = window.RV || {};
  var excluded = 'button, .section-tools, .preview-edit-tools, .heading-anchor, .footnote-back, .code-bar, .diagram-figure, .diagram-message, svg, math';
  var interactive = 'a[href], button, input, textarea, select, summary, label, img, [contenteditable="true"]';

  function element(tag, className) {
    var node = document.createElement(tag);
    node.className = className;
    return node;
  }

  function t(key, variables) { return RV.I18n.t(key, variables); }
  function number(value) { return value.toLocaleString(RV.I18n.getLocale()); }

  function addRows(block, fragments, rows) {
    fragments.sort(function (a, b) { return a.middle - b.middle; });
    fragments.forEach(function (fragment) {
      var row = block.rows[block.rows.length - 1];
      var height = fragment.bottom - fragment.top;
      if (!row || Math.abs(fragment.middle - row.middle) > Math.max(height, row.height) * .52) {
        row = {
          block: block, index: rows.length, first: fragment,
          left: fragment.left, right: fragment.right, top: fragment.top, bottom: fragment.bottom,
          middle: fragment.middle, height: height
        };
        block.rows.push(row);
        rows.push(row);
        return;
      }
      row.left = Math.min(row.left, fragment.left);
      row.right = Math.max(row.right, fragment.right);
      row.top = Math.min(row.top, fragment.top);
      row.bottom = Math.max(row.bottom, fragment.bottom);
      if (height > row.height) { row.middle = fragment.middle; row.height = height; }
      if (fragment.entry.start < row.first.entry.start) row.first = fragment;
    });
  }

  function measure(root, origin, range) {
    var rows = [], byElement = new Map(), byKey = new Map(), occurrences = new Map();
    Array.prototype.forEach.call(root.children, function (node) {
      if (node.matches(excluded)) return;
      var block = { entries: [], rows: [], text: '' };
      var walker = document.createTreeWalker(node, NodeFilter.SHOW_TEXT);
      var fragments = [], hash = 2166136261;
      while (walker.nextNode()) {
        var textNode = walker.currentNode, text = textNode.data;
        if (!text || textNode.parentElement.closest(excluded)) continue;
        var entry = { node: textNode, start: block.text.length };
        block.entries.push(entry);
        block.text += text;
        for (var i = 0; i < text.length; i++) hash = Math.imul(hash ^ text.charCodeAt(i), 16777619);
        range.selectNodeContents(textNode);
        Array.prototype.forEach.call(range.getClientRects(), function (rect) {
          if (!rect.width || !rect.height) return;
          fragments.push({
            entry: entry, left: rect.left - origin.left, right: rect.right - origin.left,
            top: rect.top - origin.top, bottom: rect.bottom - origin.top,
            middle: (rect.top + rect.bottom) / 2 - origin.top
          });
        });
      }
      if (!block.text.trim()) return;
      var signature = node.tagName + ':' + block.text.length + ':' + (hash >>> 0).toString(16);
      var occurrence = occurrences.get(signature) || 0;
      occurrences.set(signature, occurrence + 1);
      block.key = signature + ':' + occurrence;
      byElement.set(node, block);
      byKey.set(block.key, block);
      addRows(block, fragments, rows);
    });
    return { rows: rows, byElement: byElement, byKey: byKey };
  }

  function charRect(range, node, offset) {
    range.setStart(node, offset);
    range.setEnd(node, offset + 1);
    return range.getBoundingClientRect();
  }

  function anchorFor(row, origin, range) {
    // A wrapped text node can span many lines. Its first character on this line is found by binary search.
    var first = row.first, entry = first.entry, node = entry.node;
    var min = 0, max = node.length - 1;
    while (min < max) {
      var midpoint = Math.floor((min + max) / 2);
      if (charRect(range, node, midpoint).top - origin.top < first.top - 1) min = midpoint + 1;
      else max = midpoint;
    }
    var offset = entry.start + min, text = row.block.text;
    return {
      block: row.block.key, offset: offset, line: row.index + 1,
      before: text.slice(Math.max(0, offset - 28), offset),
      after: text.slice(offset, offset + 56)
    };
  }

  function pointFor(model, anchor) {
    var block = model.byKey.get(anchor.block), offset = anchor.offset;
    if (!block) {
      // A nearby edit can change the block hash. Reattach only when its surrounding text is unique.
      var context = anchor.before + anchor.after, repeats = false;
      model.byKey.forEach(function (candidate) {
        var found = candidate.text.indexOf(context);
        if (found < 0) return;
        if (block || candidate.text.indexOf(context, found + 1) >= 0) repeats = true;
        block = candidate;
        offset = found + anchor.before.length;
      });
      if (repeats || !block) return null;
    }
    var entry = block.entries.find(function (item) { return item.start + item.node.length > offset; });
    return entry ? { block: block, node: entry.node, offset: offset - entry.start } : null;
  }

  function findRow(block, y) {
    var nearest = null, distance = Infinity;
    block.rows.forEach(function (row) {
      var delta = Math.abs(row.middle - y);
      if (y >= row.top - 4 && y <= row.bottom + 4 && delta < distance) {
        nearest = row; distance = delta;
      }
    });
    return nearest;
  }

  function rowFor(point, origin, range) {
    if (!point || !point.block.rows.length) return null;
    var rect = charRect(range, point.node, point.offset);
    return rect.height ? findRow(point.block, (rect.top + rect.bottom) / 2 - origin.top) : null;
  }

  function validMark(mark) {
    return mark && typeof mark.block === 'string' && Number.isInteger(mark.offset) && mark.offset >= 0 &&
      Number.isInteger(mark.line) && mark.line > 0 && typeof mark.before === 'string' &&
      typeof mark.after === 'string' && mark.after.length > 0;
  }

  function inlineDirection(row) {
    var element = row.first.entry.node.parentElement;
    var block = element.closest('p, li, td, th, pre, h1, h2, h3, h4, h5, h6, blockquote') || element;
    return getComputedStyle(block).direction;
  }

  function between(value, min, max) { return Math.max(min, Math.min(value, max)); }

  function lineMiddle(row) { return (row.top + row.bottom) / 2; }

  function viewport(origin, scroll) {
    var bounds = scroll.getBoundingClientRect();
    var left = bounds.left + scroll.clientLeft - origin.left;
    var top = bounds.top + scroll.clientTop - origin.top;
    return { left: left, top: top, right: left + scroll.clientWidth, bottom: top + scroll.clientHeight };
  }

  function paintLine(indicator, row, clip) {
    if (!row) { indicator.hidden = true; return; }
    var left = Math.max(clip.left, row.left - 2), right = Math.min(clip.right, row.right + 2);
    var top = Math.max(clip.top, row.top - 1), bottom = Math.min(clip.bottom, row.bottom + 1);
    indicator.hidden = left >= right || top >= bottom;
    if (indicator.hidden) return;
    indicator.style.left = left + 'px'; indicator.style.top = top + 'px';
    indicator.style.width = right - left + 'px'; indicator.style.height = bottom - top + 'px';
  }

  function paintGuide(canvas, row, next, clip) {
    if (!row || !next) { canvas.hidden = true; return; }
    var rtl = inlineDirection(row) === 'rtl';
    var dotSide = rtl ? -1 : 1;
    var dotX = between((rtl ? row.left : row.right) + dotSide * 5, clip.left + 6, clip.right - 6);
    var dotY = lineMiddle(row), arrowY = lineMiddle(next);
    var railY = between((row.bottom + next.top) / 2, dotY, arrowY);
    var arrowSide = inlineDirection(next) === 'rtl' ? 1 : -1;
    var arrowTip = between((arrowSide === 1 ? next.right : next.left) + arrowSide * 2, clip.left + 2, clip.right - 2);
    var arrowTail = between(arrowTip + arrowSide * 5, clip.left + 6, clip.right - 6);
    var railLeft = Math.min(dotX, arrowTail), railRight = Math.max(dotX, arrowTail);
    var left = Math.max(clip.left, Math.floor(railLeft - 12));
    var right = Math.min(clip.right, Math.ceil(railRight + 12));
    var top = Math.max(clip.top, Math.floor(dotY - 5));
    var bottom = Math.min(clip.bottom, Math.ceil(arrowY + 5));
    var width = right - left, height = bottom - top;
    canvas.hidden = width <= 0 || height <= 0;
    if (canvas.hidden) return;

    canvas.dataset.direction = rtl ? 'rtl' : 'ltr';
    canvas.dataset.hasNext = 'true';
    canvas.style.left = left + 'px'; canvas.style.top = top + 'px';
    canvas.style.width = width + 'px'; canvas.style.height = height + 'px';
    var scale = window.devicePixelRatio || 1;
    canvas.width = Math.ceil(width * scale); canvas.height = Math.ceil(height * scale);
    var context = canvas.getContext('2d');
    if (!context) return;
    var accent = getComputedStyle(canvas).color;
    context.setTransform(scale, 0, 0, scale, -left * scale, -top * scale);
    context.lineWidth = 1.5; context.lineCap = 'round'; context.lineJoin = 'round';

    context.strokeStyle = accent; context.fillStyle = accent;
    context.globalAlpha = .38;
    context.beginPath(); context.moveTo(railLeft, railY); context.lineTo(railRight, railY); context.stroke();
    context.globalAlpha = .68;
    var bend = between((railY - dotY) * .72, 4, 9);
    context.beginPath();
    context.moveTo(dotX, dotY);
    context.bezierCurveTo(dotX + dotSide * bend, dotY, dotX + dotSide * bend, railY, dotX, railY);
    context.stroke();
    context.beginPath(); context.arc(dotX, dotY, 2.5, 0, 2 * Math.PI); context.fill();

    bend = between((arrowY - railY) * .72, 4, 9);
    context.beginPath();
    context.moveTo(arrowTail, railY);
    context.bezierCurveTo(arrowTail + arrowSide * bend, railY, arrowTail + arrowSide * bend, arrowY, arrowTail, arrowY);
    context.stroke();
    context.beginPath();
    context.moveTo(arrowTip, arrowY);
    context.lineTo(arrowTail + arrowSide * 1.5, arrowY - 3);
    context.lineTo(arrowTail + arrowSide * 1.5, arrowY + 3);
    context.closePath(); context.fill();
  }
  function init(app, options) {
    var root = app.el.preview, scroll = app.el.previewScroll, range = document.createRange();
    var overlay = element('div', 'reading-line-overlay');
    var indicator = element('div', 'reading-line-current');
    var guide = element('canvas', 'reading-line-guide');
    indicator.setAttribute('aria-hidden', 'true');
    guide.setAttribute('aria-hidden', 'true');
    indicator.hidden = guide.hidden = true;
    overlay.append(indicator, guide);
    scroll.appendChild(overlay);

    var controls = element('div', 'reading-line-controls');
    var status = element('span', 'reading-line-status');
    status.setAttribute('role', 'status');
    var currentLabel = element('span', 'reading-line-label is-current');
    var nextLabel = element('span', 'reading-line-label is-next');
    status.append(currentLabel, nextLabel);
    var bookmark = element('button', 'btn reading-line-bookmark');
    bookmark.type = 'button'; bookmark.innerHTML = RV.Icons.svg('bookmark', 14);
    controls.appendChild(status);
    overlay.appendChild(bookmark);
    controls.hidden = bookmark.hidden = true;
    scroll.parentElement.appendChild(controls);

    var selected = null, selectedRow = null, hover = null, pointerRow = null, bookmarkRow = null, model = null, frame = 0;
    var key = '', documentId = null;
    var canMeasure = typeof range.getClientRects === 'function';
    function enabled() {
      return canMeasure && app.state.hasDocument && app.state.format === 'markdown' &&
        !(app.state.editPreview && !app.state.readingFocus) && app.state.mode !== 'write' && !!options.getKey();
    }
    function marks() {
      var value = options.getBookmarks();
      return Array.isArray(value) ? value.filter(validMark) : [];
    }
    function layout(origin) { return model || (model = measure(root, origin, range)); }

    function onBookmarkRow(mark, origin) {
      return bookmarkRow && rowFor(pointFor(model, mark), origin, range) === bookmarkRow;
    }
    function paintBookmark(row, origin, clip) {
      bookmarkRow = row;
      var middle = row && lineMiddle(row);
      bookmark.hidden = !row || middle < clip.top || middle > clip.bottom;
      if (bookmark.hidden) return;
      var rtl = inlineDirection(row) === 'rtl';
      var edge = rtl ? row.right : row.left;
      var gutter = rtl ? clip.right - edge : edge - clip.left;
      var width = between(gutter - 3, 12, 22);
      var left = rtl ? edge + 2 : edge - width - 2;
      bookmark.style.width = width + 'px';
      bookmark.style.left = between(left, clip.left + 1, clip.right - width - 1) + 'px';
      bookmark.style.top = between(middle - 11, clip.top + 1, clip.bottom - 23) + 'px';
      var marked = marks().some(function (mark) { return onBookmarkRow(mark, origin); });
      bookmark.setAttribute('aria-pressed', String(marked));
      bookmark.title = t(marked ? 'reading.lineUnbookmark' : 'reading.lineBookmark');
      bookmark.setAttribute('aria-label', bookmark.title);
    }
    function paint() {
      var origin = overlay.getBoundingClientRect();
      var clip = viewport(origin, scroll);
      var active = enabled();
      selectedRow = active && selected ? rowFor(pointFor(layout(origin), selected), origin, range) : null;
      pointerRow = active && hover ? rowFor(pointFor(layout(origin), hover), origin, range) : null;
      var next = selectedRow && model.rows[selectedRow.index + 1];
      var showGuide = options.isGuideEnabled && options.isGuideEnabled();
      paintGuide(guide, showGuide ? selectedRow : null, next, clip);
      paintLine(indicator, selectedRow, clip);
      paintBookmark(pointerRow || selectedRow, origin, clip);
      controls.hidden = !selectedRow;
      if (!selectedRow) return;
      var label = t('reading.lineCurrent', { line: number(selectedRow.index + 1) });
      var nextText = next ? t('reading.lineNext', { line: number(next.index + 1) }) : t('reading.lineLast');
      nextLabel.hidden = !showGuide;
      if (currentLabel.textContent !== label) currentLabel.textContent = label;
      if (showGuide && nextLabel.textContent !== nextText) nextLabel.textContent = nextText;
    }

    function schedule() {
      if (frame) return;
      frame = requestAnimationFrame(function () { frame = 0; paint(); });
    }
    function refresh() {
      var nextKey = options.getKey();
      if (!enabled() || key !== nextKey || documentId !== app.state.documentId) selected = hover = null;
      key = nextKey; documentId = app.state.documentId;
      model = pointerRow = null;
      if (selected || hover) schedule();
      else { controls.hidden = indicator.hidden = guide.hidden = bookmark.hidden = true; selectedRow = bookmarkRow = null; }
    }

    function rowAt(target, y, origin) {
      if (!root.contains(target)) return null;
      var element = target;
      while (element.parentElement && element.parentElement !== root && element !== root) element = element.parentElement;
      var block = layout(origin).byElement.get(element);
      return block && findRow(block, y - origin.top);
    }

    root.addEventListener('click', function (event) {
      if (!enabled() || event.defaultPrevented || event.button !== 0 || event.detail > 1 ||
          event.altKey || event.ctrlKey || event.metaKey || event.shiftKey || !event.target.closest ||
          event.target.closest(interactive)) return;
      var selection = window.getSelection();
      if (selection && !selection.isCollapsed && root.contains(selection.anchorNode)) return;
      var origin = overlay.getBoundingClientRect();
      var row = rowAt(event.target, event.clientY, origin);
      if (!row) return;
      selected = anchorFor(row, origin, range);
      hover = pointerRow = null;
      paint();
    });

    scroll.addEventListener('pointermove', function (event) {
      if (event.pointerType !== 'mouse' || event.buttons || !enabled() || bookmark.contains(event.target) ||
          document.activeElement === bookmark) return;
      var origin = overlay.getBoundingClientRect();
      var row = rowAt(event.target, event.clientY, origin);
      if (row) {
        if (row === pointerRow) return;
        pointerRow = row;
        hover = anchorFor(row, origin, range);
      } else {
        if (!hover) return;
        // Preserve the hover target while the pointer crosses its line gutter on the way to the button.
        var box = bookmark.getBoundingClientRect();
        if (event.clientY >= box.top && event.clientY <= box.bottom) return;
        hover = pointerRow = null;
      }
      schedule();
    });
    scroll.addEventListener('pointerleave', function () {
      if (hover && document.activeElement !== bookmark) { hover = pointerRow = null; schedule(); }
    });
    bookmark.addEventListener('blur', function () { if (hover) { hover = pointerRow = null; schedule(); } });
    bookmark.addEventListener('click', function () {
      if (!bookmarkRow || !enabled()) return;
      var origin = overlay.getBoundingClientRect(), saved = marks();
      var current = anchorFor(bookmarkRow, origin, range);
      var remaining = saved.filter(function (mark) { return !onBookmarkRow(mark, origin); });
      if (remaining.length === saved.length) remaining.push(current);
      if (options.saveBookmarks(remaining)) {
        selected = current; hover = pointerRow = null;
        paint();
      }
    });

    function jump(mark) {
      if (!enabled()) return;
      var origin = overlay.getBoundingClientRect(), point = pointFor(layout(origin), mark);
      if (point) {
        options.reveal(point.node.parentElement);
        model = null;
        origin = overlay.getBoundingClientRect();
        var row = rowFor(pointFor(layout(origin), mark), origin, range);
        if (row) {
          selected = mark;
          var clip = scroll.getBoundingClientRect();
          scroll.scrollTop += row.top + origin.top - clip.top - Math.min(90, scroll.clientHeight / 4);
          if (innerWidth <= 900 && app.el.sidebar && !app.el.sidebar.hidden) app.el.btnToc.click();
          scroll.focus({ preventScroll: true });
          paint();
          return;
        }
      }
      app.toast(t('reading.lineBookmarkMissing'), 'info');
    }

    function appendBookmarks(list) {
      if (!enabled()) return;
      marks().forEach(function (mark, index) {
        var row = element('div', 'reading-line-entry');
        var open = element('button', 'reading-line-jump');
        open.type = 'button';
        open.textContent = t('reading.lineBookmarkLabel', {
          line: number(mark.line), text: mark.after.replace(/\s+/g, ' ').trim()
        });
        open.title = open.textContent;
        open.addEventListener('click', function () { jump(mark); });
        var remove = element('button', 'reading-line-remove');
        remove.type = 'button'; remove.innerHTML = RV.Icons.svg('close', 12);
        remove.title = t('reading.lineUnbookmark');
        remove.setAttribute('aria-label', remove.title + ' ' + open.textContent);
        remove.addEventListener('click', function () {
          var remaining = marks();
          remaining.splice(index, 1);
          if (options.saveBookmarks(remaining)) {
            paint();
            var focus = list.querySelectorAll('.reading-line-remove');
            if (focus.length) focus[Math.min(index, focus.length - 1)].focus();
            else if (!bookmark.hidden) bookmark.focus();
            else scroll.focus({ preventScroll: true });
          }
        });
        row.append(open, remove);
        list.appendChild(row);
      });
    }

    scroll.addEventListener('scroll', function (event) {
      if (event.target !== scroll) refresh();
      else if (selected || hover) schedule();
    }, true);
    window.addEventListener('resize', refresh);
    document.addEventListener('rv:fonts-layout', refresh);
    root.addEventListener('load', refresh, true);
    if (canMeasure && typeof ResizeObserver === 'function') {
      var resize = new ResizeObserver(refresh);
      resize.observe(root); resize.observe(scroll);
    }
    if (canMeasure && typeof MutationObserver === 'function') {
      var mutations = new MutationObserver(refresh);
      mutations.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme', 'style'] });
      mutations.observe(root, {
        subtree: true, childList: true, characterData: true, attributes: true,
        attributeFilter: ['class', 'dir', 'hidden', 'open']
      });
    }
    return { refresh: refresh, appendBookmarks: appendBookmarks };
  }

  RV.ReadingLines = { init: init };
}());
