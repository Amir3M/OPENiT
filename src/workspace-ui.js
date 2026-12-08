/* Workspace and session controls share the document tab state. */
(function () {
  'use strict';
  var RV = window.RV = window.RV || {};
  var closePanel, refreshPanel, openChoice;
  var icons = [
    ['', 'folder'], ['icon:logo', 'book'], ['icon:bookmark', 'bookmark'],
    ['icon:documents', 'documents'], ['icon:code', 'code'], ['icon:taskOn', 'tasks'],
    ['emoji:📚', 'books'], ['emoji:🧪', 'science'], ['emoji:💻', 'computer'], ['emoji:🎯', 'target'],
    ['emoji:💡', 'idea'], ['emoji:🚀', 'rocket'], ['emoji:🎨', 'palette'], ['emoji:📌', 'pin']
  ];

  function byId(id) { return document.getElementById(id); }
  function t(key, vars) { return RV.I18n.t(key, vars); }
  function workspaceName(item) { return item && item.name || t('workspace.default'); }

  function paintIcon(element, value, size) {
    if (element.dataset.workspaceIcon === value) return;
    element.dataset.workspaceIcon = value;
    if (value.startsWith('emoji:')) {
      element.textContent = value.slice(6);
      return;
    }
    var name = value.slice(5);
    element.innerHTML = RV.Icons.svg(RV.Icons.has(name) ? name : 'open', size);
  }

  function choice(id, onSelect) {
    var button = byId(id), list = byId(id + 'Options');
    var label = button.querySelector('.workspace-choice-label');
    var icon = button.querySelector('.workspace-choice-icon');
    var signature, current = '', options = [], search = '', searchedAt = 0;
    var control = { button: button, close: close, render: render, contains: function (target) {
      return button.contains(target) || list.contains(target);
    } };

    function close(focus) {
      if (openChoice !== control) return;
      openChoice = null;
      list.hidden = true;
      button.setAttribute('aria-expanded', 'false');
      if (focus) button.focus();
    }
    function open(last) {
      if (button.disabled || !options.length) return;
      if (openChoice) openChoice.close(false);
      openChoice = control;
      search = '';
      list.hidden = false;
      button.setAttribute('aria-expanded', 'true');
      var selected = options.find(function (option) { return option.dataset.value === current; });
      (selected || options[last ? options.length - 1 : 0]).focus();
    }
    function makeOption(item) {
      var option = document.createElement('button');
      option.type = 'button'; option.tabIndex = -1;
      option.className = 'workspace-choice-option';
      option.dataset.value = item.id;
      option.setAttribute('role', 'option');
      var glyph = document.createElement('span');
      glyph.className = 'workspace-choice-icon';
      glyph.setAttribute('aria-hidden', 'true');
      paintIcon(glyph, item.icon, 16);
      var text = document.createElement('bdi');
      text.className = 'workspace-choice-label';
      text.textContent = item.name;
      var check = document.createElement('span');
      check.className = 'workspace-choice-check';
      check.innerHTML = RV.Icons.svg('checkCircle', 15);
      option.append(glyph, text, check);
      option.addEventListener('click', function () {
        close(true);
        if (item.id !== current) onSelect(item.id);
      });
      return option;
    }
    function render(items, selected, disabled) {
      var next = JSON.stringify(items);
      if (signature !== next) {
        close(list.contains(document.activeElement));
        options = items.map(makeOption);
        list.replaceChildren.apply(list, options);
        signature = next;
      }
      var selectedItem = items.find(function (item) { return item.id === selected; }) || items[0];
      current = selectedItem.id;
      if (label.textContent !== selectedItem.name) label.textContent = selectedItem.name;
      paintIcon(icon, selectedItem.icon, 16);
      options.forEach(function (option) {
        option.setAttribute('aria-selected', String(option.dataset.value === current));
      });
      button.disabled = disabled;
      if (disabled) close(false);
    }

    button.addEventListener('click', function () {
      if (openChoice === control) close(true);
      else open(false);
    });
    button.addEventListener('keydown', function (event) {
      if (event.key !== 'ArrowDown' && event.key !== 'ArrowUp') return;
      event.preventDefault();
      open(event.key === 'ArrowUp');
    });
    list.addEventListener('keydown', function (event) {
      var index = options.indexOf(event.target), end = options.length - 1;
      if (event.key === 'Tab') {
        close(true);
        return;
      }
      if (event.key === 'ArrowDown') index = Math.min(end, index + 1);
      else if (event.key === 'ArrowUp') index = Math.max(0, index - 1);
      else if (event.key === 'Home') index = 0;
      else if (event.key === 'End') index = end;
      else if (!event.isComposing && !event.ctrlKey && !event.metaKey && !event.altKey &&
          event.key.length === 1 && event.key !== ' ') {
        var now = Date.now();
        search = (now - searchedAt < 700 ? search : '') + event.key.toLocaleLowerCase();
        searchedAt = now;
        index = options.findIndex(function (option) { return option.textContent.toLocaleLowerCase().startsWith(search); });
      } else return;
      event.preventDefault();
      if (options[index]) options[index].focus();
    });
    return control;
  }

  function init(actions) {
    if (refreshPanel) return RV.WorkspaceUI;
    var trigger = byId('btnWorkspaces'), panel = byId('workspacePanel');
    var closeButton = byId('btnCloseWorkspaces');
    var workspaceLabel = byId('workspaceButtonLabel'), sessionLabel = byId('workspaceButtonSession');
    var workspaceIcon = byId('workspaceButtonIcon');
    var newWorkspace = byId('btnNewWorkspace'), editWorkspace = byId('btnRenameWorkspace');
    var editLabel = byId('workspaceEditLabel'), newSession = byId('btnNewSession'), renameSession = byId('btnRenameSession');
    var form = byId('workspaceNameForm'), input = byId('workspaceName');
    var formLabel = byId('workspaceNameLabel'), formError = byId('workspaceNameError');
    var iconField = byId('workspaceIconField'), iconOptions = byId('workspaceIconOptions');
    var submit = byId('workspaceNameSubmit'), status = byId('workspaceBusy');
    var nameRequest = null, pending = false, pickedIcon = '';

    var iconButtons = icons.map(function (entry) {
      var button = document.createElement('button');
      button.type = 'button'; button.className = 'workspace-icon-option';
      button.dataset.iconChoice = entry[0];
      var glyph = document.createElement('span');
      glyph.setAttribute('aria-hidden', 'true');
      paintIcon(glyph, entry[0], 19);
      button.appendChild(glyph);
      iconOptions.appendChild(button);
      button.addEventListener('click', function () { selectIcon(entry[0]); });
      return button;
    });
    function selectIcon(value) {
      pickedIcon = value;
      var selectedButton = iconButtons.find(function (button) { return button.dataset.iconChoice === value; });
      iconButtons.forEach(function (button) {
        button.setAttribute('aria-pressed', String(button === selectedButton));
        button.tabIndex = button === (selectedButton || iconButtons[0]) ? 0 : -1;
      });
    }
    function iconKeys(event) {
      var index = iconButtons.indexOf(event.target);
      if (index < 0) return;
      var rtl = document.documentElement.dir === 'rtl';
      var columns = getComputedStyle(iconOptions).gridTemplateColumns.split(' ').length;
      if (event.key === 'ArrowRight') index += rtl ? -1 : 1;
      else if (event.key === 'ArrowLeft') index += rtl ? 1 : -1;
      else if (event.key === 'ArrowDown') index += columns;
      else if (event.key === 'ArrowUp') index -= columns;
      else if (event.key === 'Home') index = 0;
      else if (event.key === 'End') index = iconButtons.length - 1;
      else return;
      event.preventDefault();
      var button = iconButtons[Math.max(0, Math.min(index, iconButtons.length - 1))];
      selectIcon(button.dataset.iconChoice);
      button.focus();
    }
    iconOptions.addEventListener('keydown', iconKeys);
    selectIcon('');

    var picker = choice('workspaceSelect', function (id) {
      closeName(false);
      run(function () { return actions.switchWorkspace(id); }, 'workspace.switchError').then(function () {
        if (!panel.hidden && !picker.button.disabled && document.activeElement === document.body) {
          picker.button.focus({ preventScroll: true });
        }
      });
    });
    var sessions = choice('sessionSelect', function (id) {
      closeName(false);
      actions.selectSession(id);
      refresh();
    });
    var move = choice('moveTabSession', function (id) {
      actions.moveTabToSession(id);
      refresh();
    });

    function activeItem(group) {
      return group.items.find(function (item) { return item.id === group.active; });
    }
    function refresh() {
      var catalog = actions.workspaces(), groups = actions.sessions();
      var workspace = activeItem(catalog), session = activeItem(groups);
      var busy = pending || catalog.busy === true;
      var name = workspaceName(workspace);
      if (workspaceLabel.textContent !== name) workspaceLabel.textContent = name;
      paintIcon(workspaceIcon, workspace && workspace.icon || '', 16);
      sessionLabel.hidden = !session;
      if (session) sessionLabel.querySelector('bdi').textContent = session.name;
      trigger.title = t('workspace.context', { selection: session ? name + ' · ' + session.name : name });
      trigger.setAttribute('aria-label', trigger.title);

      picker.render(catalog.items.map(function (item) {
        return { id: item.id, name: workspaceName(item), icon: item.icon || '' };
      }), catalog.active, busy || catalog.items.length < 2);
      var tabGroups = groups.items.map(function (item) {
        return { id: item.id, name: item.name, icon: 'icon:tabsHorizontal' };
      });
      sessions.render([{ id: '', name: t('workspace.all'), icon: 'icon:documents' }].concat(tabGroups),
        groups.active || '', busy || !tabGroups.length);
      move.render([{ id: '', name: t('workspace.ungrouped'), icon: 'icon:file' }].concat(tabGroups),
        groups.tabGroup || '', busy || !groups.hasTab || !tabGroups.length);

      editWorkspace.disabled = busy || !workspace;
      editLabel.textContent = t(workspace && workspace.id !== 'default' ? 'workspace.edit' : 'workspace.chooseIcon');
      newWorkspace.disabled = newSession.disabled = busy;
      renameSession.disabled = busy || !session;
      submit.disabled = input.disabled = iconField.disabled = busy;
      panel.setAttribute('aria-busy', String(busy));
      status.hidden = !busy;
      if (nameRequest && nameRequest.label) formLabel.textContent = t(nameRequest.label);
    }
    refreshPanel = refresh;

    function localize() {
      iconButtons.forEach(function (button, index) {
        button.title = t('workspace.icon.' + icons[index][1]);
        button.setAttribute('aria-label', button.title);
      });
      refresh();
    }
    function setFormError(key) {
      formError.hidden = !key;
      formError.textContent = key ? t(key) : '';
      if (key) input.setAttribute('aria-invalid', 'true');
      else input.removeAttribute('aria-invalid');
    }
    function closeName(restoreFocus) {
      if (!nameRequest) return;
      var button = nameRequest.button;
      nameRequest = null;
      form.hidden = true;
      setFormError('');
      if (restoreFocus && !button.disabled) button.focus({ preventScroll: true });
    }
    function focusName() {
      if (input.hidden) iconOptions.querySelector('[tabindex="0"]').focus();
      else { input.focus(); input.select(); }
    }
    function askName(button, label, existing, icon, save) {
      closeName(false);
      nameRequest = { button: button, label: label, save: save };
      formLabel.hidden = input.hidden = !label;
      input.required = !!label;
      if (label) formLabel.textContent = t(label);
      input.value = existing;
      iconField.hidden = icon === null;
      if (!iconField.hidden) selectIcon(icon);
      form.hidden = false;
      focusName();
    }
    function positionPanel() {
      RV.Shell.setPopup(trigger, panel, true);
      var minimum = Math.min(256, Math.max(0, innerHeight - 16));
      var top = Math.max(8, Math.min(parseFloat(panel.style.top), innerHeight - minimum - 8));
      panel.style.top = top + 'px';
      panel.style.maxHeight = Math.max(0, innerHeight - top - 8) + 'px';
    }
    function close(restoreFocus) {
      if (panel.hidden) return;
      if (openChoice) openChoice.close(false);
      RV.Shell.setPopup(trigger, panel, false);
      closeName(false);
      if (restoreFocus && trigger.getClientRects().length) trigger.focus({ preventScroll: true });
    }
    closePanel = close;

    async function run(operation, failed) {
      if (pending) return false;
      pending = true;
      refresh();
      try {
        return await operation();
      } catch (_) {
        if (failed && actions.toast) actions.toast(t(failed), 'warning');
        return false;
      } finally {
        pending = false;
        refresh();
      }
    }

    trigger.addEventListener('click', function () {
      if (!panel.hidden) { close(true); return; }
      RV.Shell.close();
      refresh();
      positionPanel();
      panel.scrollTop = 0;
      (picker.button.disabled ? newWorkspace.disabled ? closeButton : newWorkspace : picker.button).focus({ preventScroll: true });
    });
    closeButton.addEventListener('click', function () { close(true); });
    newWorkspace.addEventListener('click', function () {
      askName(newWorkspace, 'workspace.name', '', '', actions.createWorkspace);
    });
    editWorkspace.addEventListener('click', function () {
      var current = activeItem(actions.workspaces());
      if (!current) return;
      var label = current.id === 'default' ? '' : 'workspace.name';
      askName(editWorkspace, label, current.name, current.icon || '', function (name, icon) {
        return actions.updateWorkspace(label ? { name: name, icon: icon } : { icon: icon });
      });
    });
    newSession.addEventListener('click', function () {
      askName(newSession, 'workspace.sessionName', '', null, actions.createSession);
    });
    renameSession.addEventListener('click', function () {
      var current = activeItem(actions.sessions());
      if (current) askName(renameSession, 'workspace.sessionName', current.name, null, function (name) {
        return actions.renameSession(current.id, name);
      });
    });
    byId('workspaceNameCancel').addEventListener('click', function () { closeName(true); });
    input.addEventListener('input', function () { setFormError(''); });
    form.addEventListener('submit', async function (event) {
      event.preventDefault();
      if (!nameRequest || pending) return;
      var name = input.value.trim(), request = nameRequest;
      if (request.label && !name) { setFormError('workspace.nameRequired'); focusName(); return; }
      var saved = await run(function () { return request.save(name, pickedIcon); });
      if (nameRequest !== request) return;
      if (saved) closeName(true);
      else { setFormError('workspace.saveError'); focusName(); }
    });
    panel.addEventListener('keydown', function (event) {
      if (event.key === 'Escape' && !event.isComposing) {
        event.preventDefault(); event.stopPropagation();
        if (openChoice) openChoice.close(true);
        else if (nameRequest) closeName(true);
        else close(true);
      } else if (event.target === input && (event.ctrlKey || event.metaKey)) event.stopPropagation();
    });
    function closeOutside(event) {
      if (!panel.contains(event.target) && !trigger.contains(event.target)) close(false);
      else if (openChoice && !openChoice.contains(event.target)) openChoice.close(false);
    }
    document.addEventListener('pointerdown', closeOutside);
    document.addEventListener('focusin', closeOutside);
    document.addEventListener('rv:workspaces', refresh);
    window.addEventListener('resize', function () { if (!panel.hidden) positionPanel(); });
    RV.I18n.onChange(localize);
    localize();
    return RV.WorkspaceUI;
  }

  RV.WorkspaceUI = {
    init: init,
    refresh: function () { if (refreshPanel) refreshPanel(); },
    close: function () { if (closePanel) closePanel(false); }
  };
}());
