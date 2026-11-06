/* Run with: node tests/test_bt_webui.cjs. No browser or npm packages needed. */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const html = fs.readFileSync(path.join(__dirname, '../data/www/index.html'), 'utf8');
const source = fs.readFileSync(path.join(__dirname, '../data/www/anyplay.js'), 'utf8');
const ids = [...html.matchAll(/\bid=['"]([^'"]+)['"]/g)].map(m => m[1]);
assert.equal(ids.length, new Set(ids).size, 'HTML IDs must be unique');
assert(fs.readFileSync(path.join(__dirname, '../data/www/theme.css'), 'utf8').includes('.bt-pair [hidden],#bt-pair[hidden]{display:none!important}'),
  'Pair display-only buttons must stay hidden despite .btn display:inline-block');

class Element {
  constructor(tag = 'div') {
    this.tagName = tag;
    this.children = [];
    this.attributes = {};
    this.value = '';
    this.hidden = false;
    this.disabled = false;
  }
  set textContent(value) { this.text = String(value); this.children = []; }
  get textContent() { return this.text || this.children.map(c => c.textContent).join(''); }
  set innerHTML(value) { throw new Error('Bluetooth content must not use innerHTML'); }
  appendChild(node) { this.children.push(node); return node; }
  append(...nodes) { this.children.push(...nodes); }
  replaceChildren(...nodes) { this.text = ''; this.children = [...nodes]; }
  setAttribute(key, value) { this.attributes[key] = value; }
  checkValidity() { return true; }
}

const elements = new Map(ids.map(id => [id, new Element()]));
const timers = [];
let now = 1000;
const document = {
  hidden: false,
  getElementById(id) { assert(elements.has(id), `Missing HTML element: ${id}`); return elements.get(id); },
  createElement(tag) { return new Element(tag); },
  querySelectorAll() { return []; },
  addEventListener() {},
};
const context = vm.createContext({
  document, window: {}, console, Map, Array, Number, JSON, String, Date, Math,
  performance: { now: () => now },
  setTimeout(fn, delay) { timers.push({fn, delay}); return timers.length; },
  clearTimeout() {}, setInterval() {}, confirm: () => true,
});
vm.runInContext(source, context);

const el = id => elements.get(id);
const status = {
  enabled: true, online: true, ready: true, boot: 'boot-a', cache_age_ms: 12,
  summary: { bt_state: 'connected', conn_id: 3, stream_state: 'running', codec: 'sbc', peer: 'AA:BB:CC:DD:EE:FF' },
  link: { audio_mtu: 869, encoder_bps: 325000, negotiated_sample_rate: 44100 },
  settings: { auto_connect: true, volume_sync: true, keep_awake: false, codec: 'sbc', aac_bitrate: 256000 },
  battery: { conn_id: 3, supported: true, state: 'normal', updated_ms: '1000' },
  target_volume: 64, airplay_db: -15, volume: { value: 63, age_ms: 100 },
  volume_mode: 'physical', volume_reason: 'speaker_absolute_volume',
  playback_progress: { position_ms: 42000, duration_ms: 180000, supported: true,
    cache_age_ms: 40, transmitter: { position_ms: 41900, duration_ms: 180000 } },
};
context.btRenderStatus(status);
assert.equal(el('bt-codec-status').textContent, 'SBC / 325 kbps');
assert.equal(el('bt-link-status').textContent, '869 B / 44100 Hz');
assert.match(el('bt-volume-actual').textContent, /^63\/127/);
assert(el('bt-track-progress').textContent.includes('42.0'));
assert(el('bt-track-progress').textContent.includes('41.9'));
assert(el('bt-track-progress').textContent.includes('180.0'));
assert.equal(el('bt-state').textContent, '已连接', 'Transmission state must not claim audible playback');
assert(!el('bt-notice').textContent.includes('speaker_absolute_volume'), 'Internal policy reasons belong in diagnostics');
assert.equal(el('bt-battery').textContent,'正常');
for(const [state,label] of [['warning','电量低'],['critical','电量严重不足'],['external','外接电源'],['full_charge','已充满'],[null,'未知'],['__proto__','未知']]){
  context.btRenderStatus({...status,battery:{...status.battery,state}});
  assert.equal(el('bt-battery').textContent,label);
  assert(!el('bt-battery').textContent.includes('%'),'Battery status must not invent a percentage');
}
context.btRenderStatus({...status,battery:{...status.battery,conn_id:2,state:'critical'}});
assert.equal(el('bt-battery').textContent,'未知','A previous connection battery must not be shown');
context.btRenderStatus({...status,battery:{supported:false,state:null}});
assert.equal(el('bt-battery').textContent,'不支持读取');
context.cur='en';context.btRenderStatus({...status,battery:{...status.battery,state:'critical'}});
assert.equal(el('bt-battery').textContent,'Critically low');
context.cur='zh';
context.btRenderStatus({...status, online: false});
assert.equal(el('bt-battery').textContent,'未知','Offline sender invalidates the displayed battery state');
assert.equal(el('bt-state').textContent, '未知', 'Cached connection state must not appear current while the module is offline');
assert(!el('bt-notice').textContent.includes('UART'), 'Ordinary offline feedback must not expose hardware wiring details');
context.btRenderStatus(status);

// Remote names and nested diagnostic errors remain literal text.
const injection = '<img src=x onerror=alert(1)>';
context.btRenderDevices('discovered', { items: [{ address: injection, name: injection, paired: false }], age_ms: 0 });
assert(el('bt-discovered').textContent.includes(injection));
context.btRenderDiagnostics({ data: { last_error: injection, input_overflows: 9 }, age_ms: 20 });
assert(el('bt-diag-table').textContent.includes(injection));
assert(el('bt-diag-table').textContent.includes('9'));

// Pairing survives a page refresh, preserves leading zeros, and clears stale
// user input when a sender boot changes even if its pair_id is reused.
context.btRenderPair({ pending: true, pair_id: 3, kind: 'passkey', remaining_ms: 2000 }, 'boot-a');
assert.equal(el('bt-pair').hidden, false);
el('bt-pair-input').value = '001234';
const replies = [];
context.btAction = async (action, args) => { replies.push({ action, args }); };
async function run() {
  await context.btPairReply(true);
  assert.equal(replies[0].args.passkey, '001234');
  assert.equal(replies[0].args.boot, 'boot-a');
  context.btRenderPair({ pending: true, pair_id: 3, kind: 'passkey', remaining_ms: 2000 }, 'boot-b');
  assert.equal(el('bt-pair-input').value, '');
  now += 2100;
  context.btUpdateCountdown();
  assert.equal(el('bt-pair-accept').disabled, true);
  await context.btPairReply(true);
  assert.equal(replies.length, 1, 'Expired pairing must not be submitted');
  context.btRenderPair({ pending: true, pair_id: 4, kind: 'pin', min_16_digit: true, remaining_ms: 1000 }, 'boot-b');
  el('bt-pair-input').value = '0000';
  await context.btPairReply(true);
  assert.equal(replies.length, 1, '16-digit PIN requirement must be enforced');
  await context.btPairReply(false);
  assert.equal(replies[1].args.accept, false);
  assert.equal(replies[1].args.pin, undefined, 'Reject must not include PIN');
  context.btRenderPair({ pending: false }, 'boot-b');
  assert.equal(el('bt-pair').hidden, true);
  context.btRenderPair({ pending: true, pair_id: 5, kind: 'display', number: '001234', remaining_ms: 1000 }, 'boot-b');
  assert.equal(el('bt-pair-accept').hidden, true);
  assert.equal(el('bt-pair-reject').hidden, true);
  assert.equal(el('bt-pair-input').hidden, true);

  // Browser polling must not overwrite unsaved or accepted settings.
  el('bt-codec').value = 'aac';
  context.btSettingsDirty = true;
  context.btRenderStatus(status);
  assert.equal(el('bt-codec').value, 'aac');
  context.btSettingsDirty = false;
  el('bt-volume-sync').checked = false;
  context.btOperations.set(7, { label: 'settings', settings: true, started: Date.now() });
  context.btRenderStatus(status);
  assert.equal(el('bt-volume-sync').checked, false);
  assert.equal(el('bt-volume-sync').disabled, true);
  context.btFetch = async () => ({ state: 'done' });
  await context.btPollOperations();
  assert.equal(context.btOperations.size, 0);
  context.btRenderStatus(status);
  assert.equal(el('bt-volume-sync').checked, true);

  // A 202 response is acceptance, so the control must stay disabled until the
  // queued operation completes instead of opening a duplicate submission gap.
  context.btFetch = async () => ({ operation_id: 8 });
  el('bt-volume-sync').checked = false;
  await context.btSaveToggle('volume_sync', el('bt-volume-sync'));
  assert.equal(el('bt-volume-sync').disabled, true);
  assert.equal(context.btOperations.get(8).settings, true);
  context.btOperations.clear();

  // Editing explicit-save toggles must survive polling, transport rejection,
  // and an accepted operation that later fails. Only completion clears edits.
  const savedControls = [];
  context.window.markSettingsSaved = control => savedControls.push(control);
  context.btMarkToggleDirty('volume_sync');
  el('bt-volume-sync').checked = false;
  context.btRenderStatus(status);
  assert.equal(el('bt-volume-sync').checked, false);
  context.btFetch = async () => { throw new Error('PRIVATE_INTERNAL_FAILURE'); };
  await context.btSaveToggle('volume_sync', el('bt-volume-sync'));
  context.btRenderStatus(status);
  assert.equal(el('bt-volume-sync').checked, false, 'Failed save must retain the user edit');
  assert(!el('bt-volume-sync-msg').textContent.includes('PRIVATE_INTERNAL_FAILURE'));
  context.btFetch = async () => ({ operation_id: 20 });
  await context.btSaveToggle('volume_sync', el('bt-volume-sync'));
  assert.equal(el('bt-volume-sync-save').disabled, true);
  assert.equal(el('bt-volume-sync').disabled, true);
  context.btFetch = async () => ({ state: 'failed', error: {code: 'INTERNAL_POLICY_ERROR'} });
  await context.btPollOperations();
  context.btRenderStatus(status);
  assert.equal(el('bt-volume-sync').checked, false);
  assert.equal(context.btToggleDirty.volume_sync, true);
  assert(!el('bt-volume-sync-msg').textContent.includes('INTERNAL_POLICY_ERROR'));
  context.btFetch = async () => ({ operation_id: 21 });
  await context.btSaveToggle('volume_sync', el('bt-volume-sync'));
  context.btFetch = async () => ({ state: 'done' });
  await context.btPollOperations();
  assert.equal(context.btToggleDirty.volume_sync, undefined);
  assert(savedControls.includes(el('bt-volume-sync')));
  assert(el('bt-volume-sync-msg').textContent.includes('完成'));

  el('bt-keep-awake').checked=true;
  context.btMarkToggleDirty('keep_awake');
  context.btRenderStatus(status);
  assert.equal(el('bt-keep-awake').checked,true,'Polling preserves the sleep-prevention draft');
  let keepAwakeRequest;
  context.btFetch=async(path,body)=>{keepAwakeRequest={path,body};return {operation_id:23};};
  await context.btSaveToggle('keep_awake',el('bt-keep-awake'));
  assert.equal(keepAwakeRequest.path,'/api/bt/settings');
  assert.equal(keepAwakeRequest.body.keep_awake,true);
  assert.equal(context.btOperations.get(23).target,'bt-keep-awake-msg');
  assert.equal(el('bt-keep-awake-save').disabled,true);
  context.btFetch=async()=>({state:'failed'});
  await context.btPollOperations();context.btRenderStatus(status);
  assert.equal(el('bt-keep-awake').checked,true,'Failed operation preserves the sleep-prevention edit');
  context.btFetch=async()=>({operation_id:24});
  await context.btSaveToggle('keep_awake',el('bt-keep-awake'));
  context.btFetch=async()=>({state:'done'});
  await context.btPollOperations();
  assert.equal(context.btToggleDirty.keep_awake,undefined);
  assert(savedControls.includes(el('bt-keep-awake')));

  // Codec submission is not completion. Preserve both draft values if the
  // queued save fails; cancellation restores ordinary polling updates.
  el('bt-codec').value = 'aac';
  el('bt-aac-bitrate').value = '192';
  context.btMarkSettingsDirty();
  context.btFetch = async () => ({ operation_id: 22 });
  await context.btSaveCodec();
  context.btRenderStatus(status);
  assert.equal(el('bt-codec').value, 'aac');
  assert.equal(el('bt-aac-bitrate').value, '192');
  context.btFetch = async () => ({ state: 'failed', error: 'REJECTED' });
  await context.btPollOperations();
  context.btRenderStatus(status);
  assert.equal(context.btSettingsDirty, true);
  assert.equal(el('bt-codec').value, 'aac');
  assert(el('bt-codec-msg').textContent.includes('操作未完成'));
  context.window.discardAnyPlayEdits();
  context.btRenderStatus(status);
  assert.equal(el('bt-codec').value, 'sbc');
  assert.equal(el('bt-aac-bitrate').value, 256);

  context.btOperations.set(9, { label: 'connect', started: Date.now() });
  context.btFetch = async () => { throw new Error('Temporary network failure'); };
  await context.btPollOperations();
  assert(context.btOperations.has(9), 'Transient network failure must not lose an accepted operation');
  context.btFetch = async () => { const error = new Error('Operation expired'); error.http_status = 404; throw error; };
  await context.btPollOperations();
  assert(!context.btOperations.has(9), 'An explicitly expired operation must stop polling');

  document.hidden = false;
  context.btSchedulePoll();
  assert.equal(timers.at(-1).delay, 1000);
  document.hidden = true;
  context.btSchedulePoll();
  assert.equal(timers.at(-1).delay, 5000);

  // A failed initial audio-offset read cannot enable or save the markup's
  // default value. A successful retry establishes the saved baseline.
  context.msg = (id, text) => { el(id).textContent = text; };
  context.btFetch = async () => { throw new Error('Offset unavailable'); };
  await context.loadAudioSync();
  assert.equal(el('audio-sync-offset').disabled, true);
  assert.equal(el('logo-delay-value').textContent, '—');
  assert.equal(el('audio-sync-save').disabled, true);
  assert.equal(el('audio-sync-reset').disabled, true);
  assert.equal(el('audio-sync-msg').children.at(-1).tagName, 'button');
  await context.saveAudioSync(); // No request or implicit default save.
  context.btFetch = async () => ({success: true, offset_ms: -200, min_ms: -1000, max_ms: 1000});
  await context.loadAudioSync();
  assert.equal(el('audio-sync-offset').value, -200);
  assert.equal(el('logo-delay-value').textContent, '200 ms');
  assert.equal(el('audio-sync-save').disabled, false);
  assert(savedControls.includes(el('audio-sync-offset')));
  for (const offset of [250, -250, 0]) {
    el('audio-sync-offset').value = String(offset);
    context.fetch = async (url, options) => {
      assert.equal(url, '/api/audio/sync');
      assert.equal(JSON.parse(options.body).offset_ms, offset);
      return {ok: true, json: async () => ({success: true, offset_ms: offset})};
    };
    await context.saveAudioSync();
    assert.equal(el('logo-delay-value').textContent, Math.abs(offset) + ' ms');
  }
  el('audio-sync-offset').value = '-400';
  context.fetch = async () => ({ok: false, json: async () => ({success: false})});
  await context.saveAudioSync();
  assert.equal(el('logo-delay-value').textContent, '0 ms', 'Failed save preserves applied delay');
  console.log('Bluetooth WebUI tests passed: safe text, schema, pairing, settings, operations, poll timing');
}
run().catch(error => { console.error(error); process.exitCode = 1; });
