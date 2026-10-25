/* Local-only shared UI. No service worker, framework, fonts or CDN required. */
(function () {
  'use strict';
  var memory = {};
  window.uiStorage = {
    get: function (key) {
      try { return localStorage.getItem(key) || memory[key] || null; }
      catch (e) { return memory[key] || null; }
    },
    set: function (key, value) {
      memory[key] = value;
      try { localStorage.setItem(key, value); } catch (e) { /* Private browsing. */ }
    }
  };
  var media = window.matchMedia ? window.matchMedia('(prefers-color-scheme: dark)') : null;
  var preference = uiStorage.get('ui-theme') || 'system';
  function applyTheme() {
    if (['system', 'light', 'dark'].indexOf(preference) < 0) preference = 'system';
    document.documentElement.setAttribute('data-theme', preference === 'system' ? (media && media.matches ? 'dark' : 'light') : preference);
    document.querySelectorAll('[data-theme-select]').forEach(function (el) { el.value = preference; el.disabled = false; });
    if (window.refreshSelectControls) window.refreshSelectControls();
  }
  window.setTheme = function (value) { preference = value; uiStorage.set('ui-theme', value); applyTheme(); };
  applyTheme();
  if (media) {
    if (media.addEventListener) media.addEventListener('change', applyTheme);
    else if (media.addListener) media.addListener(applyTheme);
  }
  window.addEventListener('storage', function (event) {
    if (event.key === 'ui-theme' || event.key === null) { preference = event.newValue || 'system'; applyTheme(); }
  });
  document.addEventListener('DOMContentLoaded', function () {
    applyTheme();
    document.querySelectorAll('[onclick^="copyLocalAddress"]').forEach(function (control) { control.disabled = false; });
    document.querySelectorAll('[data-product-name]').forEach(function (element) { element.textContent = window.DEVICE_MODEL_DISP || ''; });
    var nav = document.querySelector('.main-nav');
    if (nav && window.matchMedia) {
      var wide = window.matchMedia('(min-width: 1024px)');
      function orientation() { nav.setAttribute('aria-orientation', wide.matches ? 'vertical' : 'horizontal'); }
      orientation();
      if (wide.addEventListener) wide.addEventListener('change', orientation);
    }
  });

  window.copyLocalAddress = async function (fieldId) {
    var field = document.getElementById(fieldId), copied = false;
    if (!field || !field.value) return;
    try {
      if (navigator.clipboard && navigator.clipboard.writeText) {
        await navigator.clipboard.writeText(field.value); copied = true;
      }
    } catch (e) { /* HTTP pages usually need the selection fallback. */ }
    if (!copied) {
      field.focus(); field.select(); field.setSelectionRange(0, field.value.length);
      try { copied = !!document.execCommand('copy'); } catch (e) { /* Keep selected. */ }
    }
    var target = document.getElementById('hostname-msg');
    if (target) { target.textContent = t(copied ? 'address_copied' : 'address_copy_manual'); target.className = 'msg info'; }
  };

  window.confirmLocalChange = function (options) {
    return new Promise(function (resolve) {
      var dialog = document.getElementById('hostname-dialog');
      var previous = document.activeElement;
      if (!dialog || !dialog.showModal) { resolve(window.confirm([options.message, options.url, options.help].filter(Boolean).join('\n\n'))); return; }
      document.getElementById('hostname-dialog-title').textContent = options.title;
      document.getElementById('hostname-dialog-message').textContent = options.message;
      var url = document.getElementById('hostname-dialog-url');
      url.textContent = options.url || ''; url.hidden = !options.url;
      var help = document.getElementById('hostname-dialog-help');
      help.textContent = options.help || ''; help.hidden = !options.help;
      var confirmButton = dialog.querySelector('[value="confirm"]');
      var cancelButton = document.getElementById('hostname-dialog-cancel');
      if (confirmButton) confirmButton.textContent = t(options.confirmKey || 'dialog_confirm');
      if (cancelButton) cancelButton.textContent = t(options.cancelKey || 'dialog_cancel');
      dialog.returnValue = 'cancel';
      function closed() {
        dialog.removeEventListener('close', closed);
        if (previous && previous.focus) previous.focus();
        resolve(dialog.returnValue === 'confirm');
      }
      dialog.addEventListener('close', closed);
      dialog.showModal();
      document.getElementById('hostname-dialog-cancel').focus();
    });
  };
})();

/* Native selects remain the form/API source of truth. Their visible controls and
 * option menus share the page theme, including on mobile browsers. */
(function () {
  'use strict';
  var controls = [], opened = null, serial = 0;
  function translation(key, fallback) {
    var value = typeof window.t === 'function' ? window.t(key) : '';
    return value && value !== key ? value : fallback;
  }
  function labelFor(select) {
    var direct = select.getAttribute('aria-label');
    if (direct) return direct;
    var sourceLabel = select.labels && select.labels.length ? select.labels[0] : null;
    var group = select.closest('.form-group');
    if (!sourceLabel && group) sourceLabel = group.querySelector('label');
    if (sourceLabel) {
      var label = sourceLabel.cloneNode(true);
      label.querySelectorAll('select, .ui-select').forEach(function (node) { node.remove(); });
      return label.textContent.trim();
    }
    return select.getAttribute('title') || select.id;
  }
  function close(restoreFocus) {
    if (!opened) return;
    var control = opened;
    opened = null;
    control.menu.hidden = true;
    control.button.setAttribute('aria-expanded', 'false');
    control.button.removeAttribute('aria-activedescendant');
    if (restoreFocus && !control.button.disabled) control.button.focus();
  }
  function optionsFor(control) {
    return Array.from(control.select.options).filter(function (option) {
      return !option.hidden && option.style.display !== 'none';
    });
  }
  function enabled(option) {
    return !option.disabled && !(option.parentElement && option.parentElement.tagName === 'OPTGROUP' && option.parentElement.disabled);
  }
  function position(control) {
    var rect = control.button.getBoundingClientRect();
    var viewport = window.visualViewport;
    var leftEdge = viewport ? viewport.offsetLeft : 0;
    var topEdge = viewport ? viewport.offsetTop : 0;
    var width = viewport ? viewport.width : window.innerWidth;
    var height = viewport ? viewport.height : window.innerHeight;
    var menuWidth = Math.min(Math.max(rect.width, 200), width - 24);
    var below = topEdge + height - rect.bottom - 16, above = rect.top - topEdge - 16;
    var useAbove = below < Math.min(control.menu.scrollHeight, 240) && above > below;
    var available = Math.max(44, useAbove ? above : below);
    control.menu.style.width = menuWidth + 'px';
    control.menu.style.maxHeight = Math.min(320, available) + 'px';
    control.menu.style.left = Math.max(leftEdge + 12, Math.min(rect.left, leftEdge + width - menuWidth - 12)) + 'px';
    control.menu.style.top = (useAbove ? Math.max(topEdge + 12, rect.top - 6 - Math.min(control.menu.scrollHeight, available, 320)) : rect.bottom + 6) + 'px';
  }
  function highlight(control, index) {
    control.active = index;
    control.menu.querySelectorAll('[role="option"]').forEach(function (node, current) {
      node.classList.toggle('is-active', current === index);
    });
    var option = control.menu.children[index];
    if (option) {
      control.button.setAttribute('aria-activedescendant', option.id);
      option.scrollIntoView({ block: 'nearest' });
    }
  }
  function commit(control, index) {
    var option = control.options[index];
    if (!option || !enabled(option) || control.select.disabled) return;
    var changed = control.select.value !== option.value;
    control.select.value = option.value;
    close(true);
    if (changed) {
      control.select.dispatchEvent(new Event('input', { bubbles: true }));
      control.select.dispatchEvent(new Event('change', { bubbles: true }));
    }
    sync(control);
  }
  function renderOptions(control) {
    control.options = optionsFor(control);
    control.menu.replaceChildren();
    control.options.forEach(function (option, index) {
      var row = document.createElement('div');
      row.id = control.menu.id + '-option-' + index;
      row.className = 'ui-select-option';
      row.setAttribute('role', 'option');
      row.setAttribute('aria-selected', String(option.selected));
      row.setAttribute('aria-disabled', String(!enabled(option)));
      row.dataset.value = option.value;
      var label = document.createElement('span');
      label.textContent = option.textContent;
      var check = document.createElement('span');
      check.className = 'ui-select-check';
      check.setAttribute('aria-hidden', 'true');
      check.textContent = option.selected ? '\u2713' : '';
      row.append(label, check);
      row.addEventListener('pointerdown', function (event) { event.preventDefault(); });
      row.addEventListener('click', function () { commit(control, index); });
      row.addEventListener('pointermove', function () { if (enabled(option)) highlight(control, index); });
      control.menu.appendChild(row);
    });
  }
  function sync(control) {
    var select = control.select, button = control.button;
    var option = select.options[select.selectedIndex];
    control.value.textContent = option ? option.textContent : '';
    var name = labelFor(select);
    if (name) button.setAttribute('aria-label', name);
    if (select.getAttribute('aria-describedby')) button.setAttribute('aria-describedby', select.getAttribute('aria-describedby'));
    else button.removeAttribute('aria-describedby');
    button.disabled = select.disabled;
    button.setAttribute('aria-invalid', select.getAttribute('aria-invalid') || 'false');
    control.wrapper.hidden = select.hidden || select.style.display === 'none';
    if (select.id === 'theme-select' || select.hasAttribute('data-theme-select')) {
      control.wrapper.classList.add('ui-select-theme');
      control.compact.textContent = '';
      control.compact.className = 'ui-select-compact theme-symbol';
      button.title = translation('theme_label', 'Appearance') + ': ' + (option ? option.textContent : '');
    } else if (select.id === 'lang-select') {
      control.wrapper.classList.add('ui-select-language');
      control.compact.textContent = select.value === 'zh' ? '\u4e2d' : 'EN';
      button.title = translation('language_label', 'Language') + ': ' + (option ? option.textContent : '');
    }
    if (opened === control) {
      if (button.disabled || control.wrapper.hidden || !button.getClientRects().length) close(false);
      else {
        var oldValue = control.options[control.active] && control.options[control.active].value;
        renderOptions(control);
        var index = control.options.findIndex(function (entry) { return entry.value === oldValue && enabled(entry); });
        highlight(control, index < 0 ? firstEnabled(control) : index);
        position(control);
      }
    }
  }
  function firstEnabled(control, last) {
    for (var i = last ? control.options.length - 1 : 0; i >= 0 && i < control.options.length; i += last ? -1 : 1) {
      if (enabled(control.options[i])) return i;
    }
    return -1;
  }
  function open(control) {
    if (control.select.disabled) return;
    close(false);
    sync(control);
    renderOptions(control);
    if (!control.options.some(enabled)) return;
    opened = control;
    control.menu.hidden = false;
    control.button.setAttribute('aria-expanded', 'true');
    position(control);
    var selected = control.options.findIndex(function (option) { return option.selected && enabled(option); });
    highlight(control, selected < 0 ? firstEnabled(control) : selected);
  }
  function keydown(control, event) {
    var key = event.key;
    if (key === 'Tab') { if (opened === control) close(false); return; }
    if (key === 'Escape') { if (opened === control) { event.preventDefault(); close(true); } return; }
    if (['Enter', ' ', 'ArrowDown', 'ArrowUp', 'Home', 'End'].indexOf(key) >= 0) {
      event.preventDefault();
      if (opened !== control) {
        open(control);
        if (key === 'Home' || key === 'End') highlight(control, firstEnabled(control, key === 'End'));
        return;
      }
      if (key === 'Enter' || key === ' ') { commit(control, control.active); return; }
      if (key === 'Home' || key === 'End') { highlight(control, firstEnabled(control, key === 'End')); return; }
      var step = key === 'ArrowUp' ? -1 : 1, next = control.active + step;
      while (next >= 0 && next < control.options.length && !enabled(control.options[next])) next += step;
      if (next >= 0 && next < control.options.length) highlight(control, next);
    } else if (key.length === 1 && !event.ctrlKey && !event.metaKey && !event.altKey) {
      event.preventDefault();
      if (opened !== control) open(control);
      control.search = Date.now() - control.searchTime > 700 ? key : control.search + key;
      control.searchTime = Date.now();
      var found = control.options.findIndex(function (option) { return enabled(option) && option.textContent.trim().toLowerCase().startsWith(control.search.toLowerCase()); });
      if (found >= 0) highlight(control, found);
    }
  }
  function observeProperty(control, property) {
    var descriptor = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, property);
    if (!descriptor || !descriptor.set) return;
    Object.defineProperty(control.select, property, {
      configurable: true,
      get: function () { return descriptor.get.call(this); },
      set: function (value) { descriptor.set.call(this, value); sync(control); }
    });
  }
  function enhance(select) {
    if (select.dataset.uiSelect || select.multiple || select.size > 1) return;
    select.dataset.uiSelect = 'true';
    var id = select.id || 'ui-select-' + (++serial);
    var wrapper = document.createElement('span');
    wrapper.className = 'ui-select';
    var button = document.createElement('button');
    button.id = id + '-control';
    button.type = 'button';
    button.className = 'ui-select-trigger';
    button.setAttribute('role', 'combobox');
    button.setAttribute('aria-haspopup', 'listbox');
    button.setAttribute('aria-expanded', 'false');
    button.setAttribute('aria-controls', id + '-listbox');
    button.setAttribute('aria-autocomplete', 'none');
    var value = document.createElement('span');
    value.className = 'ui-select-value';
    var compact = document.createElement('span');
    compact.className = 'ui-select-compact';
    compact.setAttribute('aria-hidden', 'true');
    var arrow = document.createElement('span');
    arrow.className = 'ui-select-arrow';
    arrow.setAttribute('aria-hidden', 'true');
    button.append(value, compact, arrow);
    var menu = document.createElement('div');
    menu.id = id + '-listbox';
    menu.className = 'ui-select-menu';
    menu.setAttribute('role', 'listbox');
    menu.setAttribute('aria-labelledby', button.id);
    menu.hidden = true;
    select.parentNode.insertBefore(wrapper, select);
    wrapper.append(select, button);
    select.classList.add('ui-select-native');
    select.setAttribute('aria-hidden', 'true');
    select.tabIndex = -1;
    document.body.appendChild(menu);
    var control = { select: select, wrapper: wrapper, button: button, value: value, compact: compact, menu: menu, options: [], active: -1, search: '', searchTime: 0 };
    controls.push(control);
    ['value', 'selectedIndex', 'disabled'].forEach(function (property) { observeProperty(control, property); });
    button.addEventListener('click', function () { if (opened === control) close(true); else open(control); });
    button.addEventListener('keydown', function (event) { keydown(control, event); });
    select.addEventListener('change', function () { sync(control); });
    select.addEventListener('focus', function () { button.focus(); });
    new MutationObserver(function () { sync(control); }).observe(select, { attributes: true, childList: true, subtree: true, characterData: true });
    if (select.labels) Array.from(select.labels).forEach(function (label) {
      label.addEventListener('click', function (event) {
        if (event.target === label || !wrapper.contains(event.target)) { event.preventDefault(); button.focus(); }
      });
    });
    sync(control);
  }
  window.refreshSelectControls = window.refreshThemedSelects = function () { controls.forEach(sync); };
  document.addEventListener('DOMContentLoaded', function () {
    if (!document.createElement || typeof MutationObserver === 'undefined') return;
    document.querySelectorAll('select').forEach(enhance);
    new MutationObserver(function (changes) {
      changes.forEach(function (change) {
        change.addedNodes.forEach(function (node) {
          if (node.nodeType !== 1) return;
          if (node.tagName === 'SELECT') enhance(node);
          else node.querySelectorAll('select:not([data-ui-select])').forEach(enhance);
        });
      });
    }).observe(document.body, { childList: true, subtree: true });
    document.addEventListener('pointerdown', function (event) {
      if (opened && !opened.wrapper.contains(event.target) && !opened.menu.contains(event.target)) close(false);
    });
    window.addEventListener('resize', function () { if (opened) position(opened); });
    window.addEventListener('scroll', function (event) { if (opened && !opened.menu.contains(event.target)) position(opened); }, true);
    if (window.visualViewport) {
      window.visualViewport.addEventListener('resize', function () { if (opened) position(opened); });
      window.visualViewport.addEventListener('scroll', function () { if (opened) position(opened); });
    }
    document.addEventListener('click', function (event) { if (opened && event.target.closest('.main-nav .tab')) close(false); });
  });
})();

var localAccess = null;
var localAccessEnabled = false;
var hostnameBusy = false;
function localURL(hostname) { return hostname ? 'http://' + hostname + '.local/' : ''; }
function renderLocalAccess(access, replaceInput) {
  if (!access) return;
  var initial = !localAccess;
  localAccess = access;
  var input = document.getElementById('hostname-input');
  if (!input) return;
  var canEdit = localAccessEnabled && !hostnameBusy;
  if (replaceInput || document.activeElement !== input && !input.dataset.dirty) input.value = access.configured_hostname || '';
  input.disabled = !canEdit;
  document.getElementById('hostname-save').disabled = !canEdit || input.value.toLowerCase() === access.configured_hostname;
  document.getElementById('hostname-reset').disabled = !canEdit || access.configured_hostname === access.default_hostname;
  var pending = document.getElementById('hostname-pending');
  pending.hidden = !access.restart_required;
  var conflict = document.getElementById('hostname-conflict');
  conflict.hidden = !access.hostname_conflict;
  if (access.hostname_conflict) conflict.textContent = t('hostname_conflict') + ' ' + localURL(access.active_hostname);
  document.getElementById('hostname-unavailable').hidden = !!access.mdns_available;
  if (initial && typeof window.markSettingsSaved === 'function') window.markSettingsSaved(input);
}
function updateHostnameInput() {
  var input = document.getElementById('hostname-input');
  if (!input || !localAccess) return;
  if (input.value.toLowerCase() === localAccess.configured_hostname) delete input.dataset.dirty;
  else input.dataset.dirty = 'true';
  var rules = document.getElementById('hostname-rules');
  if (rules) rules.hidden = true;
  if (input.removeAttribute) input.removeAttribute('aria-invalid');
  var message = document.getElementById('hostname-msg');
  if (message) message.textContent = '';
  renderLocalAccess(localAccess, false);
}
function setLocalAccessEnabled(enabled) {
  localAccessEnabled = !!enabled;
  if (localAccess) renderLocalAccess(localAccess, false);
}
async function saveHostname(reset) {
  if (!localAccessEnabled || !localAccess || hostnameBusy) return;
  var input = document.getElementById('hostname-input');
  var value = reset ? localAccess.default_hostname : input.value.toLowerCase();
  var target = document.getElementById('hostname-msg');
  target.className = 'msg err';
  if (!/^[a-z0-9](?:[a-z0-9-]{0,29}[a-z0-9])?$/.test(value)) {
    var rules = document.getElementById('hostname-rules');
    if (rules) rules.hidden = false;
    target.textContent = rules ? '' : t('hostname_invalid');
    if (input.setAttribute) input.setAttribute('aria-invalid', 'true');
    input.focus(); return;
  }
  if (value === localAccess.configured_hostname) { target.className = 'msg info'; target.textContent = t('hostname_unchanged'); return; }
  var restoring = value === localAccess.default_hostname;
  var accepted = await confirmLocalChange({
    title: t(restoring ? 'hostname_restore_title' : 'hostname_change_title'),
    message: t(restoring ? 'hostname_restore_warning' : 'hostname_change_warning'),
    url: localURL(value), help: t(restoring ? 'hostname_restore_help' : 'hostname_change_help')
  });
  if (!accepted) return;
  hostnameBusy = true; renderLocalAccess(localAccess, false);
  try {
    var response = await fetch('/api/device/hostname', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(restoring ? { reset: true } : { hostname: value }) });
    var data = await response.json();
    if (!response.ok || !data.success || !data.network_access) throw new Error(data.error || t('msg_error'));
    delete input.dataset.dirty;
    renderLocalAccess(data.network_access, true);
    if (typeof window.markSettingsSaved === 'function') window.markSettingsSaved(input);
    target.className = 'msg ok';
    target.textContent = data.network_access.restart_required ? '' : t('hostname_saved_current');
  } catch (error) {
    console.error('Hostname save failed:', error);
    target.className = 'msg err'; target.textContent = t('hostname_save_failed');
  }
  finally { hostnameBusy = false; renderLocalAccess(localAccess, false); }
}
