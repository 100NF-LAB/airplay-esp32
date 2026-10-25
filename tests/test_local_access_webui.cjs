/* Runs production ui.js without a browser. Browser tests cover real dialogs/CSS. */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const source = fs.readFileSync(path.join(__dirname, '../data/www/ui.js'), 'utf8');

function environment(storageBlocked = false) {
  const elements = new Map();
  const el = id => {
    if (!elements.has(id)) elements.set(id, { value: '', dataset: {}, hidden: false,
      attributes: {}, setAttribute(key,value) { this.attributes[key]=value; }, removeAttribute(key) { delete this.attributes[key]; },
      focus() { document.activeElement = this; }, select() { this.selected = true; }, setSelectionRange() {} });
    return elements.get(id);
  };
  const attributes = {}, events = {}, store = {}, requests = [];
  let mediaChange;
  const media = { matches: false, addEventListener(type, fn) { mediaChange = fn; } };
  const access = { default_hostname: 'anyplay-cube-0001', configured_hostname: 'anyplay-cube-0001',
    active_hostname: 'anyplay-cube-0001', restart_required: false, mdns_available: true, hostname_conflict: false };
  const document = { activeElement: null, getElementById: el, execCommand: () => false,
    documentElement: { setAttribute(key, value) { attributes[key] = value; } },
    querySelectorAll: () => [el('theme-select')], addEventListener() {} };
  const context = vm.createContext({ document, console, navigator: {},
    localStorage: { getItem(key) { if (storageBlocked) throw Error('Storage denied'); return store[key] || null; },
      setItem(key, value) { if (storageBlocked) throw Error('Storage denied'); store[key] = value; } },
    matchMedia: () => media, addEventListener(type, fn) { events[type] = fn; },
    t: key => key, confirm: () => true,
    fetch: async (url, options) => {
      requests.push({ url, body: JSON.parse(options.body) });
      if (context.failSave) return { ok: false, json: async () => ({ success: false, error: 'NVS write failed' }) };
      const body = requests.at(-1).body;
      access.configured_hostname = body.reset ? access.default_hostname : body.hostname;
      access.restart_required = access.configured_hostname !== access.active_hostname;
      return { ok: true, json: async () => ({ success: true, network_access: { ...access } }) };
    },
  });
  context.window = context;
  vm.runInContext(source, context);
  return { context, el, attributes, media, changeMedia: () => mediaChange(), events, store, requests, access };
}

async function run() {
  const env = environment();
  const { context: c, el, attributes, requests, access } = env;
  assert.equal(attributes['data-theme'], 'light');
  env.media.matches = true; env.changeMedia();
  assert.equal(attributes['data-theme'], 'dark', 'System mode follows OS changes');
  c.setTheme('light'); env.changeMedia();
  assert.equal(attributes['data-theme'], 'light', 'Manual preference overrides OS');
  assert.equal(env.store['ui-theme'], 'light');
  env.events.storage({ key: 'ui-theme', newValue: 'dark' });
  assert.equal(attributes['data-theme'], 'dark', 'Same-origin tabs synchronize');
  c.setTheme('bogus');
  assert.equal(el('theme-select').value, 'system');
  const blocked = environment(true);
  blocked.context.setTheme('dark');
  assert.equal(blocked.attributes['data-theme'], 'dark');
  assert.equal(blocked.context.uiStorage.get('ui-theme'), 'dark', 'Blocked storage retains this page preference');

  c.renderLocalAccess({ ...access }, true);
  assert.equal(el('hostname-save').disabled, true, 'Editing stays disabled before asset verification');
  c.setLocalAccessEnabled(true);
  assert.equal(el('hostname-save').disabled, true, 'Unchanged hostname cannot be saved');
  assert.equal(el('hostname-input').value, 'anyplay-cube-0001');
  el('hostname-input').value = 'living-room';
  c.updateHostnameInput();
  assert.equal(el('hostname-save').disabled, false, 'Editing enables save');
  let confirmation;
  c.confirmLocalChange = async options => { confirmation = options; return false; };
  await c.saveHostname(false);
  assert.equal(requests.length, 0, 'Cancel never sends a write');
  assert.equal(confirmation.message, 'hostname_change_warning');
  assert.equal(confirmation.url, 'http://living-room.local/');
  c.confirmLocalChange = async options => { confirmation = options; return true; };
  for (const name of ['', '-bad', 'bad-', 'bad.local', 'bad_name', '设备', 'x'.repeat(32), ' bad']) {
    el('hostname-input').value = name;
    await c.saveHostname(false);
    assert.equal(requests.length, 0, `Invalid hostname was submitted: ${name}`);
    assert.equal(el('hostname-rules').hidden, false);
    assert.equal(el('hostname-input').attributes['aria-invalid'], 'true');
  }
  el('hostname-input').value = 'Living-Room';
  await c.saveHostname(false);
  assert.deepEqual(requests[0], { url: '/api/device/hostname', body: { hostname: 'living-room' } });
  assert.equal(c.localAccess.active_hostname, 'anyplay-cube-0001');
  assert.equal(el('hostname-input').value, 'living-room');
  assert.equal(el('hostname-pending').hidden, false);
  await c.saveHostname(false);
  assert.equal(requests.length, 1, 'An unchanged setting does not write or prompt');
  el('hostname-input').value = 'unsaved-edit'; el('hostname-input').dataset.dirty = 'true';
  c.renderLocalAccess({ ...access }, false);
  assert.equal(el('hostname-input').value, 'unsaved-edit', 'Status refresh keeps user edits');
  c.failSave = true;
  await c.saveHostname(false);
  assert.equal(el('hostname-msg').textContent, 'hostname_save_failed', 'Raw storage errors stay out of ordinary UI');
  assert.equal(el('hostname-input').value, 'unsaved-edit');
  assert.equal(c.localAccess.configured_hostname, 'living-room');
  assert.equal(el('hostname-save').disabled, false, 'Failed save can be retried');
  c.failSave = false;
  await c.saveHostname(true);
  assert.deepEqual(requests.at(-1).body, { reset: true });
  assert.equal(confirmation.message, 'hostname_restore_warning');
  assert.equal(el('hostname-reset').disabled, true);
  assert.equal(el('hostname-pending').hidden, true, 'Restoring current boot default clears pending state');

  c.renderLocalAccess({ ...access, active_hostname: 'anyplay-cube-0001-2', hostname_conflict: true }, false);
  assert.equal(el('hostname-conflict').hidden, false);
  assert.equal(c.localAccess.active_hostname, 'anyplay-cube-0001-2');
  assert.equal(el('hostname-pending').hidden, true, 'A conflict is not a pending restart');
  c.renderLocalAccess({ ...access, mdns_available: false }, false);
  assert.equal(el('hostname-unavailable').hidden, false);

  el('hostname-default-url').value='http://anyplay-cube-0001.local/';
  await c.copyLocalAddress('hostname-default-url');
  assert.equal(el('hostname-default-url').selected, true);
  assert.equal(el('hostname-msg').textContent, 'address_copy_manual', 'Failed HTTP copy must not claim success');
  c.navigator.clipboard = { writeText: async () => { throw Error('Denied'); } };
  c.document.execCommand = () => true;
  await c.copyLocalAddress('hostname-default-url');
  assert.equal(el('hostname-msg').textContent, 'address_copied');
  c.setLocalAccessEnabled(false);
  el('hostname-input').value = 'another-room';
  const count = requests.length;
  await c.saveHostname(false);
  assert.equal(requests.length, count, 'Mismatched resources cannot change hostname');
  console.log('Local access WebUI passed: themes, safe storage, validation, confirm/cancel, restart state, reset, errors and HTTP copy.');
}
run().catch(error => { console.error(error); process.exitCode = 1; });
