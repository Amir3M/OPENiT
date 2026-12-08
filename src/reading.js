/* Local reading tools and workspace recovery. */
(function () {
  'use strict';
  var RV = window.RV = window.RV || {};
  var app, paintAnnotations, lineTools, current = '', lastTop = 0, restoring = false, sessionTimer = 0, positionTimer = 0;
  var records = read('rv.reading', {}), prefs = read('rv.reading.options', {});
  var nativeFiles;
  var refreshing = false, documentKeys = new WeakMap(), tabKeys = Object.create(null);
  var loadingSession = false, readFailed = false, saving = null, saveAgain = false, generation = 0, lastSnapshot = null, failed = false;
  var defaultId = 'default', catalog = { active: 'default', items: [{ id: 'default', name: '', icon: '', paths: [] }] };
  var workspaceBusy = false, catalogReadFailed = false, localCatalogOnly = false, defaultPaths = [], defaultInMemory = null;
  var liveHandles = new Map(), missingDocuments = [];
  var emojiPattern = workspaceEmojiPattern();
  function workspaceEmojiPattern() {
    try { return new RegExp('^(?:\\p{RGI_Emoji}|[\\p{Emoji}--\\p{Emoji_Component}])$', 'v'); }
    catch (_) {
      // Older webviews support the character properties but lack the emoji sequence property.
      var glyph = '(?:(?!\\p{Emoji_Component})\\p{Emoji}\\uFE0F?|\\p{Emoji_Modifier_Base}\\p{Emoji_Modifier})';
      return new RegExp('^(?:' + glyph + '(?:\\u200D' + glyph + ')*|\\p{Regional_Indicator}{2}|' +
        '[0-9#*]\\uFE0F?\\u20E3|\\u{1F3F4}[\\u{E0061}-\\u{E007A}]{2,6}\\u{E007F})$', 'u');
    }
  }
  function validWorkspaceIcon(icon) {
    return typeof icon === 'string' && (icon === '' || /^icon:[A-Za-z][A-Za-z0-9-]{0,31}$/.test(icon) ||
      icon.startsWith('emoji:') && icon.length <= 70 && emojiPattern.test(icon.slice(6)));
  }
  function read(key, fallback) {
    try { var value = JSON.parse(localStorage.getItem(key)); return value && typeof value === 'object' && !Array.isArray(value) ? value : fallback; }
    catch (e) { return fallback; }
  }
  function write(key, value) { try { localStorage.setItem(key, JSON.stringify(value)); return true; } catch (e) { return false; } }
  function t(key) { return RV.I18n.t(key); }
  function byId(id) { return document.getElementById(id); }
  function keyForDocument(saved) {
    if (!app.state.hasDocument) return '';
    var editor = app.el.editor, previous = documentKeys.get(editor);
    var key = app.state.handle && app.state.handle.path ? 'path:' + app.state.handle.path
      : app.state.folder ? 'folder:' + app.state.folder.root.fullPath + '/' + app.state.folder.path : '';
    if (!key) {
      if (previous && !saved) return previous;
      var text = saved ? app.state.saved : app.state.saved || editor.value;
      var hash = 2166136261;
      for (var i = 0; i < text.length; i++) hash = Math.imul(hash ^ text.charCodeAt(i), 16777619);
      key = 'copy:' + app.state.name + ':' + (hash >>> 0).toString(16);
    }
    if (previous && previous !== key) {
      if (records[previous] && !records[key]) records[key] = Object.assign({}, records[previous]);
      var marks = readAnnotations(previous);
      if (Object.keys(marks).length && !read(annotationKey(key), null) && !write(annotationKey(key), marks)) {
        app.toast(t('reading.markStorageError'), 'warning');
      }
      var lineBookmarks = readLineBookmarks(previous);
      if (lineBookmarks.length && !read(lineBookmarksKey(key), null) && !write(lineBookmarksKey(key), { bookmarks: lineBookmarks })) {
        app.toast(t('reading.lineBookmarkStorageError'), 'warning');
      }
    }
    documentKeys.set(editor, key); return key;
  }
  function record() {
    if (!records[current] || typeof records[current] !== 'object' || Array.isArray(records[current])) records[current] = {};
    var value = records[current];
    if (!Array.isArray(value.bookmarks)) value.bookmarks = [];
    if (!Array.isArray(value.folded)) value.folded = [];
    return value;
  }
  function persistRecords() {
    var keys = Object.keys(records);
    if (keys.length > 80) keys.slice(0, keys.length - 80).forEach(function (key) { if (key !== current) delete records[key]; });
    write('rv.reading', records);
  }
  function annotationKey(key) { return 'rv.reading.marks:' + key; }
  function readAnnotations(key) { return key ? read(annotationKey(key), {}) : {}; }
  function lineBookmarksKey(key) { return 'rv.reading.lines:' + key; }
  function readLineBookmarks(key) {
    var data = key && read(lineBookmarksKey(key), {});
    return data && Array.isArray(data.bookmarks) ? data.bookmarks : [];
  }
  function saveLineBookmarks(bookmarks) {
    if (!current) return false;
    if (!write(lineBookmarksKey(current), { bookmarks: bookmarks })) {
      app.toast(t('reading.lineBookmarkStorageError'), 'warning');
      return false;
    }
    renderBookmarks();
    workspaceChanged();
    return true;
  }
  function refreshAnnotations(renderedSource, anchors, editHint) {
    if (paintAnnotations) paintAnnotations(app.state.format === 'markdown' ? readAnnotations(current) : {}, renderedSource, anchors, editHint);
  }
  function saveAnnotations(marks) {
    if (!current) return false;
    if (!write(annotationKey(current), marks)) {
      app.toast(t('reading.markStorageError'), 'warning');
      return false;
    }
    workspaceChanged();
    return true;
  }
  function savePosition() {
    if (!current || restoring) return;
    record().top = lastTop;
    persistRecords();
  }
  function guideEnabled() { return prefs.lineGuide === true; }
  function updateGuideButtons() {
    ['btnNextLineGuide', 'btnNextLineGuideFocus'].forEach(function (id) {
      byId(id).setAttribute('aria-pressed', String(guideEnabled()));
    });
  }
  function applyPreferences() {
    document.documentElement.setAttribute('data-reading-width', ['auto', 'comfortable'].indexOf(prefs.width) >= 0 ? prefs.width : 'full');
    document.documentElement.setAttribute('data-reading-spacing', prefs.spacing === 'relaxed' ? 'relaxed' : 'normal');
    app.el.preview.classList.toggle('hide-completed', !!prefs.hideDone);
    byId('readingWidth').value = ['auto', 'comfortable'].indexOf(prefs.width) >= 0 ? prefs.width : 'full';
    byId('readingSpacing').value = prefs.spacing === 'relaxed' ? 'relaxed' : 'normal';
    byId('hideCompleted').checked = !!prefs.hideDone;
    byId('restoreSession').checked = !!prefs.session;
  }
  function applyFolds() {
    if (!current) return;
    var folded = record().folded, stack = [];
    Array.prototype.forEach.call(app.el.preview.children, function (node) {
      var depth = /^H[1-6]$/.test(node.tagName) ? Number(node.tagName.slice(1)) : 0;
      if (depth) while (stack.length && stack[stack.length - 1] >= depth) stack.pop();
      node.classList.toggle('section-folded', !!stack.length);
      if (depth && folded.indexOf(node.id) >= 0) stack.push(depth);
    });
  }
  function toggle(list, value) { var i = list.indexOf(value); if (i < 0) list.push(value); else list.splice(i, 1); }
  function clearFindVisibility() {
    if (!app) return;
    Array.prototype.forEach.call(app.el.preview.querySelectorAll('.find-visible'), function (node) { node.classList.remove('find-visible'); });
  }
  function reveal(target) {
    if (!current || !target || !app.el.preview.contains(target)) return;
    if (target.closest('.section-folded')) {
      record().folded = []; applyFolds(); headingButtons(); persistRecords();
    }
    var task = target.closest('.task-list-item');
    if (task && prefs.hideDone) task.classList.add('find-visible');
  }
  function headingButtons() {
    if (!current || app.state.format !== 'markdown') return;
    var data = record();
    app.state.toc.forEach(function (heading) {
      var node = byId(heading.id);
      if (!node || !app.el.preview.contains(node)) return;
      var controls = node.querySelector('.section-tools');
      if (!controls) {
        controls = document.createElement('span'); controls.className = 'section-tools';
        var fold = document.createElement('button'); fold.type = 'button'; fold.className = 'section-fold';
        fold.innerHTML = RV.Icons.svg('chevronDown', 14);
        fold.addEventListener('click', function () { toggle(record().folded, heading.id); persistRecords(); refresh(); });
        var bookmark = document.createElement('button'); bookmark.type = 'button'; bookmark.className = 'section-bookmark';
        bookmark.innerHTML = RV.Icons.svg('bookmark', 14);
        bookmark.addEventListener('click', function () { toggle(record().bookmarks, heading.id); persistRecords(); refresh(); });
        controls.appendChild(fold); controls.appendChild(bookmark); node.appendChild(controls);
      }
      var folded = data.folded.indexOf(heading.id) >= 0, marked = data.bookmarks.indexOf(heading.id) >= 0;
      controls.children[0].setAttribute('aria-expanded', folded ? 'false' : 'true');
      controls.children[0].setAttribute('aria-label', t(folded ? 'reading.expand' : 'reading.collapse') + ': ' + heading.text);
      controls.children[0].title = t(folded ? 'reading.expand' : 'reading.collapse');
      controls.children[1].setAttribute('aria-pressed', marked ? 'true' : 'false');
      controls.children[1].setAttribute('aria-label', t('reading.bookmark') + ': ' + heading.text);
      controls.children[1].title = t('reading.bookmark');
    });
  }
  function renderBookmarks() {
    var list = byId('bookmarkList'); list.textContent = '';
    var bookmarks = current ? record().bookmarks : [];
    app.state.toc.forEach(function (heading) {
      if (bookmarks.indexOf(heading.id) < 0) return;
      var button = document.createElement('button'); button.type = 'button'; button.textContent = heading.text;
      button.addEventListener('click', function () {
        record().folded = []; persistRecords(); refresh();
        var target = byId(heading.id); if (target) target.scrollIntoView({ block: 'start' });
      });
      list.appendChild(button);
    });
    if (lineTools) lineTools.appendBookmarks(list);
    byId('bookmarkSection').hidden = !list.children.length;
  }
  function sessionFailure(key) {
    var message = t(key || 'reading.storageError');
    byId('sessionStatus').textContent = message;
    if (!failed) app.toast(message, 'warning');
    failed = true;
  }
  function snapshot(keepNativeDrafts, keepSavedPdf) {
    if (!restoring) lastTop = app.el.previewScroll.scrollTop;
    savePosition();
    function savedPath(tab) {
      var path = nativeFiles && (keepNativeDrafts || !tab.dirty || keepSavedPdf && tab.format === 'pdf') && tab.handle && tab.handle.path;
      return path && !/^content:/i.test(path) ? path : '';
    }
    var tabs = app.listTabs().filter(function (tab) {
      return (tab.hasDocument || tab.customTitle) && (tab.format !== 'pdf' || savedPath(tab));
    });
    var documents = tabs.map(function (tab) {
      var path = savedPath(tab);
      if (path) liveHandles.set(path, tab.handle);
      var hasDraft = !path || tab.dirty && tab.format !== 'pdf';
      var key = tabKeys[tab.id], reading = Object.assign({}, records[key]);
      var marks = hasDraft && tab.format === 'markdown' ? readAnnotations(key) : {};
      if (Object.keys(marks).length) reading.annotations = marks;
      var lineBookmarks = hasDraft && tab.format === 'markdown' ? readLineBookmarks(key) : [];
      if (lineBookmarks.length) reading.lineBookmarks = lineBookmarks;
      return { source: hasDraft ? tab.source : undefined, path: path || undefined, saved: path && hasDraft ? tab.saved : undefined, name: tab.name,
        customTitle: tab.customTitle || undefined, empty: !tab.hasDocument || undefined,
        bom: tab.bom, eol: tab.eol, encoding: tab.encoding,
        format: tab.format, formatOverride: tab.formatOverride, draftName: tab.draftName, showSource: !!tab.showSource,
        group: tab.group || undefined,
        reading: JSON.parse(JSON.stringify(reading)) };
    });
    if (keepNativeDrafts && missingDocuments.length) {
      var openPaths = new Set(pathsFor({ documents: documents }));
      documents = documents.concat(missingDocuments.filter(function (item) { return !openPaths.has(item.path); }));
    }
    var groups = app.sessionGroups();
    return { active: tabs.findIndex(function (tab) { return tab.active; }), groups: { active: groups.active, items: groups.items }, documents: documents };
  }
  function sameSnapshot(a, b) {
    return a && b && a.active === b.active && a.documents.length === b.documents.length &&
      JSON.stringify(a.groups) === JSON.stringify(b.groups) &&
      a.documents.every(function (doc, i) {
        var other = b.documents[i];
        return ['source', 'path', 'saved', 'name', 'customTitle', 'empty', 'bom', 'eol', 'encoding', 'format', 'formatOverride', 'draftName', 'showSource', 'group'].every(function (key) { return doc[key] === other[key]; }) &&
          JSON.stringify(doc.reading) === JSON.stringify(other.reading);
      });
  }
  function durableStorage() { return RV.Drafts && RV.Drafts.available(); }
  function pathsFor(session) {
    if (!session || !Array.isArray(session.documents)) return [];
    return Array.from(new Set(session.documents.map(function (item) { return item && item.path; }).filter(function (path) {
      return typeof path === 'string' && path && !/^content:/i.test(path);
    })));
  }
  function allPaths(value, defaultFilePaths) {
    var paths = new Set(defaultFilePaths);
    value.items.forEach(function (item) { item.paths.forEach(function (path) { paths.add(path); }); });
    return Array.from(paths);
  }
  function rememberPaths(paths) {
    return nativeFiles ? nativeFiles.rememberSessionFiles(paths) : Promise.resolve();
  }
  function canSaveSession() { return catalog.active !== defaultId || prefs.session; }
  function catalogWithPaths(id, paths) {
    return { active: catalog.active, items: catalog.items.map(function (item) {
      return item.id === id ? Object.assign({}, item, { paths: paths }) : item;
    }) };
  }
  function localCatalog() {
    var value = localStorage.getItem('rv.workspace.catalog');
    return value == null ? {} : JSON.parse(value);
  }
  function readCatalog() {
    if (!durableStorage()) return Promise.resolve().then(function () { return localCatalog().catalog; });
    if (!RV.Drafts.readCatalog) return Promise.resolve(null);
    return RV.Drafts.readCatalog().then(function (value) {
      if (value) return value;
      var raw;
      try { raw = localStorage.getItem('rv.workspace.catalog'); } catch (_) { return null; }
      if (raw == null) return null;
      // Keep reading an established fallback catalog when IndexedDB becomes available.
      localCatalogOnly = true;
      return JSON.parse(raw).catalog;
    });
  }
  function readWorkspace(id) {
    if (!localCatalogOnly && durableStorage()) return RV.Drafts.readWorkspace(id);
    return Promise.resolve().then(function () {
      var stored = localCatalog();
      return stored.snapshots && stored.snapshots[id];
    });
  }
  function writeCatalog(value, id, session) {
    if (!localCatalogOnly && durableStorage()) return RV.Drafts.writeCatalog(value, id, session);
    var stored = localCatalog();
    var snapshots = Object.assign({}, stored.snapshots);
    if (id) snapshots[id] = session;
    return write('rv.workspace.catalog', { catalog: value, snapshots: snapshots }) ? Promise.resolve() :
      Promise.reject(new Error('Workspace storage unavailable'));
  }
  function normalizeCatalog(value) {
    if (value == null) return catalog;
    if (!Array.isArray(value.items)) throw new Error('Unreadable workspace catalog');
    var savedDefault = value.items.find(function (item) { return item && item.id === defaultId; });
    var defaultIcon = savedDefault && validWorkspaceIcon(savedDefault.icon) ? savedDefault.icon : '';
    var items = [{ id: defaultId, name: '', icon: defaultIcon, paths: [] }], ids = new Set([defaultId]);
    value.items.forEach(function (item) {
      if (!item || typeof item.id !== 'string' || !/^workspace-[a-z0-9-]+$/.test(item.id) ||
          typeof item.name !== 'string' || !item.name.trim() || ids.has(item.id)) return;
      ids.add(item.id);
      items.push({ id: item.id, name: item.name, icon: validWorkspaceIcon(item.icon) ? item.icon : '', paths: Array.isArray(item.paths) ?
        item.paths.filter(function (path) { return typeof path === 'string'; }) : [] });
    });
    return { items: items, active: ids.has(value.active) ? value.active : defaultId };
  }
  function persistNamedSnapshot(id, value) {
    var next = catalogWithPaths(id, pathsFor(value));
    var paths = allPaths(next, defaultPaths), previousPaths = allPaths(catalog, defaultPaths);
    var grants = paths.concat(previousPaths.filter(function (path) { return paths.indexOf(path) < 0; }));
    return Promise.resolve(rememberPaths(grants)).then(function () {
      return writeCatalog(next, id, value);
    }).then(function () {
      catalog = next;
      if (grants.length !== paths.length) return rememberPaths(paths);
    });
  }
  function workspaces() {
    return { active: catalog.active, items: catalog.items.map(function (item) {
      return { id: item.id, name: item.name, icon: item.icon };
    }),
      busy: workspaceBusy || loadingSession };
  }
  function notifyWorkspaces() { document.dispatchEvent(new CustomEvent('rv:workspaces')); }
  function saveSession(duringSwitch) {
    if (!app || !canSaveSession() || loadingSession || workspaceBusy && !duringSwitch ||
        (catalog.active === defaultId ? readFailed : catalogReadFailed)) return Promise.resolve(false);
    clearTimeout(sessionTimer); sessionTimer = 0;
    if (saving) { saveAgain = true; return saving; }
    var version = generation, id = catalog.active, named = id !== defaultId;
    function next() {
      saveAgain = false;
      if (!canSaveSession() || id !== catalog.active || version !== generation) return Promise.resolve(false);
      var value, operation;
      try {
        value = snapshot(named, duringSwitch);
        if (sameSnapshot(value, lastSnapshot)) {
          failed = false; byId('sessionStatus').textContent = t('reading.saved'); return Promise.resolve(true);
        }
        var size = value.documents.reduce(function (sum, doc) {
          return sum + ((doc.source || '').length + (doc.saved || '').length + (doc.customTitle || '').length) * 2;
        }, 0);
        if (size > 32 * 1024 * 1024) throw new Error('Draft limit exceeded');
        byId('sessionStatus').textContent = t('reading.saving');
        if (named) operation = persistNamedSnapshot(id, value);
        else if (durableStorage()) operation = RV.Drafts.write(value);
        else {
          // shortcut: older WebViews retain the small localStorage fallback until IndexedDB is available.
          if (JSON.stringify(value).length > 2000000 || !write('rv.workspace.session', value)) throw new Error('Draft storage unavailable');
          operation = Promise.resolve();
        }
      } catch (error) { sessionFailure(); return Promise.resolve(false); }
      return operation.then(function () {
        if (version === generation && !named) {
          defaultPaths = pathsFor(value);
          return rememberPaths(allPaths(catalog, defaultPaths));
        }
      }).then(function () {
        if (version !== generation) return false;
        lastSnapshot = value; failed = false;
        if (!named && durableStorage()) { try { localStorage.removeItem('rv.workspace.session'); } catch (_) { void 0; } }
        byId('sessionStatus').textContent = t('reading.saved');
        return saveAgain ? next() : true;
      }).catch(function () { if (version === generation) sessionFailure(); return false; });
    }
    saving = next().finally(function () {
      saving = null;
      if (version !== generation && canSaveSession()) workspaceChanged();
    });
    return saving;
  }
  function clearSession() {
    prefs.session = false;
    if (catalog.active === defaultId) {
      generation++; lastSnapshot = null;
      clearTimeout(sessionTimer); sessionTimer = 0;
    }
    byId('restoreSession').checked = false;
    var optionsSaved = write('rv.reading.options', prefs);
    var operation;
    try {
      localStorage.removeItem('rv.workspace.session');
      operation = durableStorage() ? RV.Drafts.clear() : Promise.resolve();
    } catch (error) { operation = Promise.reject(error); }
    return operation.then(function () {
      defaultPaths = [];
      return nativeFiles && Promise.resolve(saving).then(function () { return rememberPaths(allPaths(catalog, defaultPaths)); });
    }).then(function () {
      if (!optionsSaved) throw new Error('Recovery preference could not be cleared');
      byId('sessionStatus').textContent = ''; failed = false; readFailed = false;
      app.toast(t('reading.sessionCleared'), 'info'); return true;
    }).catch(function () {
      byId('sessionStatus').textContent = t('reading.clearError');
      app.toast(t('reading.clearError'), 'warning'); return false;
    });
  }
  function workspaceChanged() {
    if (!app || !canSaveSession() || loadingSession || workspaceBusy ||
        (catalog.active === defaultId ? readFailed : catalogReadFailed) || sessionTimer) return;
    byId('sessionStatus').textContent = t('reading.pending');
    // A bounded delay also saves during continuous typing, rather than waiting for idle.
    sessionTimer = setTimeout(function () { sessionTimer = 0; saveSession(); }, 1000);
  }
  function readDefaultWorkspace() {
    var saved = durableStorage() ? RV.Drafts.read() : Promise.resolve();
    return saved.then(function (session) { return session || read('rv.workspace.session', {}); });
  }
  function loadNativeHandles() {
    if (!nativeFiles) return Promise.resolve();
    return Promise.resolve().then(function () { return nativeFiles.restoreSessionFiles(); }).then(function (files) {
      files.forEach(function (entry) { if (entry[1]) liveHandles.set(entry[0], entry[1]); });
    }).catch(function () { /* Missing originals are reported when the workspace is opened. */ });
  }
  function readOriginals(session) {
    return Promise.all(pathsFor(session).map(function (path) {
      var handle = liveHandles.get(path);
      if (!handle) return null;
      return app.readSessionFile(handle).then(function (file) { return file ? [path, file] : null; }).catch(function () { return null; });
    })).then(function (files) { return new Map(files.filter(Boolean)); });
  }
  function restore(session, originals) {
    var restored = [], hasCopies = false;
    missingDocuments = [];
    app.restoreSessionGroups(session.groups);
    if (Array.isArray(session.documents)) session.documents.forEach(function (item, index) {
      if (!item || typeof item.name !== 'string') return;
      var original = originals && originals.get(item.path);
      if (original && typeof item.source === 'string' && original.decoded.text !== item.saved) original = null;
      if (!original && typeof item.source !== 'string') {
        if (typeof item.path === 'string') missingDocuments.push(item);
        return;
      }
      var id = app.restoreTab(item, original);
      if (!id) return;
      restored.push({ id: id, index: index });
      if (!original && !item.empty) hasCopies = true;
      if (!item.reading || typeof item.reading !== 'object') return;
      var originalKey = keyForDocument();
      var key = original ? originalKey : 'restored:' + id + ':' + originalKey;
      records[key] = {
        top: Number.isFinite(item.reading.top) ? Math.max(0, item.reading.top) : 0,
        bookmarks: Array.isArray(item.reading.bookmarks) ? item.reading.bookmarks.filter(function (id) { return typeof id === 'string'; }) : [],
        folded: Array.isArray(item.reading.folded) ? item.reading.folded.filter(function (id) { return typeof id === 'string'; }) : []
      };
      var marks = item.reading.annotations;
      if (!marks || typeof marks !== 'object' || Array.isArray(marks)) marks = {};
      if (!original && (Object.keys(marks).length || Object.keys(readAnnotations(key)).length)) {
        if (!write(annotationKey(key), marks)) app.toast(t('reading.markStorageError'), 'warning');
      }
      var lineBookmarks = Array.isArray(item.reading.lineBookmarks) ? item.reading.lineBookmarks : [];
      if (!original && (lineBookmarks.length || readLineBookmarks(key).length)) {
        if (!write(lineBookmarksKey(key), { bookmarks: lineBookmarks })) app.toast(t('reading.lineBookmarkStorageError'), 'warning');
      }
      documentKeys.set(app.el.editor, key); current = ''; refresh();
    });
    if (restored.length) {
      var active = restored.find(function (tab) { return tab.index === session.active; }) || restored[0];
      app.switchTab(active.id);
      if (hasCopies) app.toast(t('reading.sessionRestored'), 'info');
    }
    if (session.groups && session.groups.active) app.selectSession(session.groups.active);
    if (missingDocuments.length) app.toast(t('reading.sessionMissing'), 'warning');
  }
  function performWorkspaceOperation(action) {
    if (!app || loadingSession || workspaceBusy || catalogReadFailed) return Promise.resolve(false);
    workspaceBusy = true; notifyWorkspaces();
    return Promise.resolve(saving).then(action).catch(function () {
      app.toast(t('workspace.storageError'), 'warning');
      return false;
    }).finally(function () {
      workspaceBusy = false; notifyWorkspaces(); workspaceChanged();
    });
  }
  function jumpToWorkspace(item, create) {
    return performWorkspaceOperation(function () {
      return app.runWorkspaceOperation(function () {
        var target;
        if (create) target = Promise.resolve({ active: -1, documents: [] });
        else if (item.id !== defaultId) target = readWorkspace(item.id);
        else if (defaultInMemory) target = Promise.resolve(defaultInMemory);
        else target = prefs.session ? readDefaultWorkspace() : Promise.resolve({});
        return target.then(function (session) {
          if (!session || item.id !== defaultId && !Array.isArray(session.documents)) throw new Error('Workspace snapshot missing');
          return readOriginals(session).then(function (originals) {
            var leavingPrivateDefault = catalog.active === defaultId && !prefs.session;
            var outgoing = leavingPrivateDefault ? Promise.resolve(true) : saveSession(true);
            return outgoing.then(function (ok) {
              if (!ok) return false;
              if (leavingPrivateDefault) defaultInMemory = snapshot(true);
              else if (catalog.active === defaultId) defaultInMemory = null;
              var previous = catalog, previousMissing = missingDocuments;
              var next = { active: item.id, items: create ? previous.items.concat(item) : previous.items };
              return writeCatalog(next, create ? item.id : null, session).then(function () {
                catalog = next;
                function rollback() {
                  catalog = previous; missingDocuments = previousMissing;
                  return writeCatalog(previous).then(function () { return false; });
                }
                try {
                  if (app.replaceWorkspace(function () { restore(session, originals); })) { lastSnapshot = null; return true; }
                } catch (error) {
                  return rollback().then(function () { throw error; });
                }
                return rollback();
              });
            });
          });
        });
      });
    });
  }
  function switchWorkspace(id) {
    var item = catalog.items.find(function (candidate) { return candidate.id === id; });
    if (!item || id === catalog.active) return Promise.resolve(!!item);
    return jumpToWorkspace(item, false);
  }
  function workspaceName(name) { return typeof name === 'string' ? name.trim() : ''; }
  function createWorkspace(name, icon) {
    name = workspaceName(name);
    if (icon === undefined) icon = '';
    if (!name || !validWorkspaceIcon(icon)) return Promise.resolve(false);
    var id = 'workspace-' + Date.now().toString(36) + '-' + Math.random().toString(36).slice(2);
    return jumpToWorkspace({ id: id, name: name, icon: icon, paths: [] }, true);
  }
  function renameWorkspace(name) {
    if (catalog.active === defaultId) return Promise.resolve(false);
    return updateWorkspace({ name: name });
  }
  function updateWorkspace(changes) {
    if (!changes || (changes.name === undefined && changes.icon === undefined)) return Promise.resolve(false);
    var current = catalog.items.find(function (item) { return item.id === catalog.active; });
    var name = changes.name === undefined ? current.name : workspaceName(changes.name);
    var icon = changes.icon === undefined ? current.icon : changes.icon;
    if ((changes.name !== undefined && typeof changes.name !== 'string') ||
        (current.id === defaultId ? name !== '' : !name) || !validWorkspaceIcon(icon)) return Promise.resolve(false);
    if (name === current.name && icon === current.icon) return Promise.resolve(true);
    return performWorkspaceOperation(function () {
      var next = { active: catalog.active, items: catalog.items.map(function (item) {
        return item.id === current.id ? Object.assign({}, item, { name: name, icon: icon }) : item;
      }) };
      return writeCatalog(next).then(function () { catalog = next; return true; });
    });
  }
  function refresh(renderedSource, anchors, editHint) {
    if (!app || refreshing) return;
    refreshing = true;
    var key = keyForDocument();
    if (key !== current) {
      savePosition(); current = key; restoring = true;
      var top = key && Number(record().top) || 0;
      requestAnimationFrame(function () {
        if (current === key) {
          app.el.previewScroll.scrollTop = Math.max(0, top); lastTop = app.el.previewScroll.scrollTop;
          restoring = false;
        }
      });
    }
    app.listTabs().forEach(function (tab) { if (tab.active) tabKeys[tab.id] = key; });
    applyPreferences(); headingButtons(); applyFolds(); renderBookmarks(); refreshAnnotations(renderedSource, anchors, editHint);
    reveal(app.el.preview.querySelector('mark.rv-find.current'));
    if (lineTools) lineTools.refresh();
    refreshing = false; workspaceChanged();
  }
  function init(api) {
    if (app) return; app = api;
    paintAnnotations = RV.Annotations.init(app, function () { return readAnnotations(current); }, saveAnnotations,
      function () { return current; });
    lineTools = RV.ReadingLines.init(app, { getKey: function () { return current; },
      getBookmarks: function () { return readLineBookmarks(current); }, saveBookmarks: saveLineBookmarks,
      reveal: reveal, isGuideEnabled: guideEnabled });
    updateGuideButtons();
    ['btnNextLineGuide', 'btnNextLineGuideFocus'].forEach(function (id) {
      byId(id).addEventListener('click', function () {
        prefs.lineGuide = !guideEnabled();
        write('rv.reading.options', prefs);
        updateGuideButtons();
        lineTools.refresh();
        if (RV.Shell) RV.Shell.refresh();
      });
    });
    window.addEventListener('storage', function (event) {
      if (current && event.key === annotationKey(current)) refreshAnnotations();
      if (current && event.key === lineBookmarksKey(current)) { renderBookmarks(); lineTools.refresh(); }
    });
    nativeFiles = RV.Native.available() && RV.Native.canRestoreSessionFiles && RV.Native.canRestoreSessionFiles() ? RV.Native : null;
    if (nativeFiles && prefs.session === undefined) prefs.session = true;
    ['readingWidth', 'readingSpacing', 'hideCompleted'].forEach(function (id) {
      byId(id).addEventListener('change', function () {
        prefs.width = byId('readingWidth').value; prefs.spacing = byId('readingSpacing').value;
        prefs.hideDone = byId('hideCompleted').checked; write('rv.reading.options', prefs); refresh();
      });
    });
    byId('restoreSession').addEventListener('change', function () {
      prefs.session = byId('restoreSession').checked;
      if (!prefs.session) { clearSession(); return; }
      if (!write('rv.reading.options', prefs)) {
        prefs.session = false; byId('restoreSession').checked = false; sessionFailure(); return;
      }
      if (prefs.session) saveSession();
    });
    byId('clearSession').addEventListener('click', clearSession);
    app.el.previewScroll.addEventListener('scroll', function () {
      if (restoring) return; lastTop = app.el.previewScroll.scrollTop;
      clearTimeout(positionTimer); positionTimer = setTimeout(savePosition, 180);
      workspaceChanged();
    }, { passive: true });
    window.addEventListener('pagehide', function () { savePosition(); saveSession(); });
    document.addEventListener('visibilitychange', function () { if (document.hidden) saveSession(); });
    document.addEventListener('pointerdown', function (event) {
      ['readingOptions'].forEach(function (id) {
        var panel = byId(id); if (panel.open && !panel.contains(event.target)) panel.open = false;
      });
    });
    document.addEventListener('keydown', function (event) {
      ['readingOptions'].forEach(function (id) {
        var panel = byId(id);
        if (event.key === 'Escape' && panel.open) { event.preventDefault(); panel.open = false; panel.querySelector('summary').focus(); }
      });
    });
    var initial = app.state.documentId, version = generation;
    loadingSession = true;
    var catalogLoad = readCatalog().then(function (value) {
      catalog = normalizeCatalog(value);
    }).catch(function () {
      catalogReadFailed = true; app.toast(t('workspace.storageError'), 'warning');
    });
    var defaultLoad = prefs.session ? readDefaultWorkspace().catch(function () {
      if (prefs.session && version === generation) {
        readFailed = true; sessionFailure('reading.readError');
      }
      return read('rv.workspace.session', {});
    }) : Promise.resolve({});
    return Promise.all([catalogLoad, defaultLoad]).then(function (loaded) {
      var legacy = loaded[1], named = catalog.active !== defaultId;
      if (prefs.session && version === generation) defaultPaths = pathsFor(legacy);
      var handles = nativeFiles && (prefs.session || catalog.items.length > 1) ? loadNativeHandles() : Promise.resolve();
      return handles.then(function () {
        return named ? readWorkspace(catalog.active) : legacy;
      }).then(function (session) {
        if (named && (!session || !Array.isArray(session.documents))) throw new Error('Workspace snapshot missing');
        if (!named && (!prefs.session || version !== generation)) return;
        return readOriginals(session).then(function (originals) {
          return app.whenDocumentsReady().then(function () {
            if (!named && (!prefs.session || version !== generation)) return;
            var active = app.listTabs().find(function (tab) { return tab.active; });
            var interacted = app.state.documentId !== initial || !!app.el.editor.value || !!(active && active.customTitle);
            restore(session, originals);
            if (interacted && active) app.switchTab(active.id);
          });
        });
      }).catch(function () {
        if (named) { catalogReadFailed = true; app.toast(t('workspace.storageError'), 'warning'); }
        else if (prefs.session && version === generation) { readFailed = true; sessionFailure('reading.readError'); }
      });
    }).finally(function () {
      loadingSession = false; refresh(); notifyWorkspaces();
    });
  }
  function appearance(value, persist) {
    if (value) {
      prefs.width = ['full', 'comfortable', 'auto'].indexOf(value.width) >= 0 ? value.width : 'full';
      prefs.spacing = value.spacing === 'relaxed' ? 'relaxed' : 'normal';
      applyPreferences();
      if (persist) return write('rv.reading.options', prefs);
    }
    return { width: ['auto', 'comfortable'].indexOf(prefs.width) >= 0 ? prefs.width : 'full', spacing: prefs.spacing === 'relaxed' ? 'relaxed' : 'normal' };
  }
  function documentSaved() { if (app && app.state.format === 'markdown' && keyForDocument(true) !== current) refresh(); }
  RV.Reading = { appearance: appearance, init: init, refresh: refresh, workspaceChanged: workspaceChanged, saveSession: saveSession, clearSession: clearSession,
    workspaces: workspaces, switchWorkspace: switchWorkspace, createWorkspace: createWorkspace, renameWorkspace: renameWorkspace,
    updateWorkspace: updateWorkspace, validWorkspaceIcon: validWorkspaceIcon,
    reveal: reveal, clearFindVisibility: clearFindVisibility, refreshAnnotations: refreshAnnotations, documentSaved: documentSaved };
}());
