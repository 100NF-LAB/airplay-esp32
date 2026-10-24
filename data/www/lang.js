/*
 * Shared i18n for the AirPlay WebUI. Included synchronously in <head> by every
 * page, so the dictionary is in memory before the body parses. The body is
 * hidden (visibility:hidden) until applyI18n() runs at DOMContentLoaded, so the
 * default-Chinese UI never flashes English first; if this file fails to load,
 * no hide rule is injected and the page degrades to its raw English markup.
 *
 * Language codes: "zh" (default) / "en". The choice is kept in localStorage for
 * instant, no-flash application, and persisted to NVS via /api/system/language
 * so it survives across browsers and is shared with the (future) OLED switch.
 */

/* 1. Hide the body until translations are applied. */
(function () {
  var s = document.createElement('style');
  s.textContent = 'body{visibility:hidden}';
  (document.head || document.documentElement).appendChild(s);
})();

var I18N = {
  zh: {
    /* ---- index.html ---- */
    app_subtitle: '固件',
    status_loading: '加载中...',
    tab_wifi: 'WiFi',
    tab_bt: '蓝牙',
    tab_general: '通用',
    tab_system: '系统',
    card_wifi_status: '连接状态',
    bt_unavailable: '此固件未启用蓝牙 SoC 控制。',
    card_wifi: 'WiFi 网络',
    btn_scan: '扫描网络',
    lbl_ssid: '网络名称 (SSID)',
    ph_ssid: '输入或选择网络',
    lbl_password: '密码',
    ph_password: '输入密码',
    btn_connect_wifi: '连接 WiFi',
    card_settings: '设备设置',
    lbl_device_name: 'AirPlay 设备名称',
    ph_device_name: '我的音箱',
    btn_save_name: '保存名称',
    lbl_led_brightness: 'LED 亮度',
    btn_save_brightness: '保存亮度',
    card_volume: '音量设置',
    lbl_vol_protect: '音量保护',
    hint_vol_protect: '切换输入模式时，若当前音量高于此值会自动限制，避免突然过大声。',
    btn_save_vol_protect: '保存音量保护',
    card_settings_more: '显示设置',
    lbl_channel: '输出声道',
    chan_stereo: '立体声',
    chan_left: '仅左声道',
    chan_right: '仅右声道',
    chan_mono: '单声道 (L+R)',
    lbl_dual: 'DAC 配置',
    dual_21: '2.1（卫星箱 / 低音炮）',
    dual_biamp: 'Bi-Amp（双功放）',
    opt_biamp_unavailable: 'Bi-Amp（不可用）',
    btn_eq_settings: 'EQ 设置',
    lbl_display_sleep_standby: '待机休眠',
    lbl_display_sleep_playing: '播放中休眠',
    sleep_never: '从不',
    sleep_0s: '0秒',
    sleep_5s: '5秒',
    sleep_15s: '15秒',
    sleep_30s: '30秒',
    sleep_1min: '1分',
    sleep_3min: '3分',
    sleep_5min: '5分',
    sleep_15min: '15分',
    sleep_30min: '30分',
    sleep_1h: '1小时',
    lbl_display_title: '待机标题',
    title_model: '产品型号名',
    title_device: '设备名',
    card_bluetooth: '蓝牙',
    lbl_bt_media_display: '屏幕显示媒体信息（实验）',
    hint_bt_media_display: '关闭时蓝牙模式停留在待机画面，不获取歌曲信息，休眠跟随待机时间。',
    card_firmware: '固件更新',
    btn_choose_file: '选择文件',
    fw_no_file: '未选择文件',
    btn_upload: '上传固件',
    card_system: '系统',
    info_ip: 'IP 地址',
    info_mac: 'MAC 地址',
    info_device_name: '设备名称',
    info_free_mem: '可用内存',
    info_airplay_version: 'AirPlay 版本',
    info_firmware_version: '固件版本',
    info_ssid: 'WiFi SSID',
    info_rssi: 'WiFi RSSI',
    info_channel: 'WiFi 信道',
    info_phy: 'WiFi PHY',
    info_bssid: 'WiFi BSSID',
    btn_restart: '重启设备',
    card_logs: '系统日志',
    logs_desc: '通过 WebSocket 实时查看 ESP 日志',
    btn_open_logs: '打开日志查看器',
    card_speedtest: 'WiFi 测速',
    speedtest_desc: '测量到本设备的延迟与吞吐量',
    btn_open_speedtest: '打开测速',
    msg_scanning: '正在扫描...',
    msg_scanning_ap: '正在扫描（热点可能短暂断开，请稍候）...',
    msg_no_networks: '未找到网络',
    msg_scan_failed: '扫描失败',
    msg_enter_ssid: '请输入网络名称',
    msg_saved_restarting: '已保存！正在重启...',
    msg_error: '错误',
    msg_saved: '已保存！',
    msg_enter_name: '请输入名称',
    msg_saved_restart_apply: '已保存！重启后生效。',
    msg_select_file: '请选择文件',
    msg_uploading: '正在上传...',
    msg_done_reboot: '完成！正在重启...',
    msg_rebooting: '正在重启...',
    confirm_restart: '重启设备？',
    msg_restarting: '正在重启...',
    status_ethernet: '以太网: ',
    status_wifi: 'WiFi: ',
    status_not_connected: '未连接 - 请在下方配置 WiFi',
    rssi_excellent: '（极好）',
    rssi_good: '（良好）',
    rssi_fair: '（一般）',
    rssi_poor: '（较差）',
    confirm_dual_21:
      '切换到 2.1（卫星箱 / 低音炮）？\n\n第二路功放将被重配置为 PBTL 单声道：其 OUT_A 和 OUT_B 端子必须桥接在一起，并连接到单个低音炮。\n\n重启前请先重新接线。',
    confirm_dual_biamp:
      '切换到 Bi-Amp（双功放）？\n\n两路功放都将以立体声 BTL 运行，OUT_A 驱动一只音箱的低音单元，OUT_B 驱动其高音单元。\n\n如果 OUT_A 和 OUT_B 仍为 PBTL 低音炮而桥接，必须先取消桥接 —— 短接状态下两路输出相互对抗，可能损坏功放及其输出滤波器。',
    msg_restart_wiring: '重启以应用新的接线。',
    msg_saved_rewire: '已保存！请重新连接扬声器，然后重启生效。',

    /* ---- eq.html ---- */
    eq_title: 'EQ - AirPlay 接收器',
    eq_header: '均衡器',
    eq_subtitle_15band: '15 段参量均衡器',
    eq_subtitle_biamp: 'Bi-Amp：二分频主动分频器',
    nav_back_to_settings: '← 返回设置',
    eq_bands_title: 'EQ 频段',
    btn_apply: '应用',
    btn_flat_reset: '平直（重置）',
    preset_placeholder: '-- 预设 --',
    preset_bass_boost: '低音增强',
    preset_treble_boost: '高音增强',
    preset_v_shape: 'V 型曲线',
    preset_vocal: '人声增强',
    preset_loudness: '响度补偿',
    sub_title: '低音炮',
    sub_level_label: '低音音量',
    sub_crossover_label: '分频点',
    hint_sub_xo:
      'Linkwitz-Riley 24 dB/倍频程。低音炮在此频率做低通，主音箱做高通。移动该频率会重新排列下方的 EQ 频段并重置为平直。',
    btn_save_sub: '保存低音炮设置',
    per_way_eq_title: '分路 EQ',
    btn_reset: '重置',
    biamp_xo_title: 'Bi-Amp 分频器',
    ba_xo_label: '低音 / 高音分频点',
    hint_biamp_xo:
      'Linkwitz-Riley 24 dB/倍频程。每路功放驱动一只音箱；EQ 频段中心跟随该频率。',
    ba_swap_label: '低音输出',
    ba_swap_option_a: '声道 A（低音）/ 声道 B（高音）',
    ba_swap_option_b: '声道 B（低音）/ 声道 A（高音）',
    btn_save_crossover: '保存分频设置',
    per_driver_eq_title: '单元 EQ',
    crossover_off: '关闭',
    tab_satellites: '卫星箱',
    tab_sub: '低音炮',
    tab_left_woofer: '左低音',
    tab_left_tweeter: '左高音',
    tab_right_woofer: '右低音',
    tab_right_tweeter: '右高音',
    eq_saved: '已保存',
    msg_eq_applied: 'EQ 已应用',
    msg_failed: '失败',
    eq_err_applying: '应用 EQ 出错',
    eq_err_saving_sub: '保存低音炮设置出错',
    eq_err_saving_crossover: '保存分频设置出错',

    /* ---- logs.html ---- */
    logs_title: '系统日志',
    nav_back: '← 返回',
    btn_clear: '清除',
    auto_scroll_on: '自动滚动: 开',
    auto_scroll_off: '自动滚动: 关',

    /* ---- speedtest.html ---- */
    speedtest_title: 'WiFi 测速',
    speedtest_sub: '测量本浏览器与设备之间的延迟和吞吐量。',
    ping_title: 'Ping (往返延迟)',
    lbl_samples: '采样数',
    lbl_min: '最小',
    lbl_avg: '平均',
    lbl_max: '最大',
    lbl_jitter: '抖动 (标准差)',
    btn_run_pings: '运行 20 次 Ping',
    download_title: '下载 (设备 → 浏览器)',
    lbl_bytes: '字节',
    lbl_elapsed: '用时',
    lbl_payload_size: '数据包大小',
    btn_start_download: '开始下载测试',
    upload_title: '上传 (浏览器 → 设备)',
    btn_start_upload: '开始上传测试',
    log_title: '日志',
    nav_back_to_main: '← 返回主页',
    log_ping_result:
      'ping 次数={n} 最小={min} 平均={avg} 最大={max} 标准差={sd} ms',
    log_ping_err: 'ping 错误: ',
    log_download_result: '下载 {bytes} 用时 {ms} ms = {mbps} Mbit/s',
    log_dl_err: '下载错误: ',
    log_upload_result:
      '上传 {bytes} 用时 {ms} ms = {mbps} Mbit/s (服务器: {server})',
    log_ul_err: '上传错误: '
  },
  en: {
    /* ---- index.html ---- */
    app_subtitle: 'Firmware',
    status_loading: 'Loading...',
    tab_wifi: 'WiFi',
    tab_bt: 'Bluetooth',
    tab_general: 'General',
    tab_system: 'System',
    card_wifi_status: 'Connection',
    bt_unavailable: 'Bluetooth SoC control is not available on this build.',
    card_wifi: 'WiFi Network',
    btn_scan: 'Scan Networks',
    lbl_ssid: 'Network Name (SSID)',
    ph_ssid: 'Enter or select network',
    lbl_password: 'Password',
    ph_password: 'Enter password',
    btn_connect_wifi: 'Connect to WiFi',
    card_settings: 'Device Settings',
    lbl_device_name: 'AirPlay Device Name',
    ph_device_name: 'My Speaker',
    btn_save_name: 'Save Name',
    lbl_led_brightness: 'LED Brightness',
    btn_save_brightness: 'Save Brightness',
    card_volume: 'Volume',
    lbl_vol_protect: 'Volume Protection',
    hint_vol_protect:
      'When switching input modes, volume above this level is capped to avoid sudden loud playback.',
    btn_save_vol_protect: 'Save Volume Protection',
    card_settings_more: 'Display Settings',
    lbl_channel: 'Output Channel',
    chan_stereo: 'Stereo',
    chan_left: 'Left only',
    chan_right: 'Right only',
    chan_mono: 'Mono (L+R)',
    lbl_dual: 'DAC Configuration',
    dual_21: '2.1 (Satellites / Sub)',
    dual_biamp: 'Bi-Amp',
    opt_biamp_unavailable: 'Bi-Amp (unavailable)',
    btn_eq_settings: 'EQ Settings',
    lbl_display_sleep_standby: 'Standby Sleep',
    lbl_display_sleep_playing: 'Playing Sleep',
    sleep_never: 'Never',
    sleep_0s: '0s',
    sleep_5s: '5s',
    sleep_15s: '15s',
    sleep_30s: '30s',
    sleep_1min: '1min',
    sleep_3min: '3min',
    sleep_5min: '5min',
    sleep_15min: '15min',
    sleep_30min: '30min',
    sleep_1h: '1h',
    lbl_display_title: 'Standby Title',
    title_model: 'Product model',
    title_device: 'Device name',
    card_bluetooth: 'Bluetooth',
    lbl_bt_media_display: 'Show media info on screen (experimental)',
    hint_bt_media_display: 'When off, Bluetooth stays on standby, does not fetch track metadata, and uses the standby sleep timeout.',
    card_firmware: 'Firmware Update',
    btn_choose_file: 'Choose File',
    fw_no_file: 'No file selected',
    btn_upload: 'Upload Firmware',
    card_system: 'System',
    info_ip: 'IP Address',
    info_mac: 'MAC Address',
    info_device_name: 'Device Name',
    info_free_mem: 'Free Memory',
    info_airplay_version: 'AirPlay Version',
    info_firmware_version: 'Firmware Version',
    info_ssid: 'WiFi SSID',
    info_rssi: 'WiFi RSSI',
    info_channel: 'WiFi Channel',
    info_phy: 'WiFi PHY',
    info_bssid: 'WiFi BSSID',
    btn_restart: 'Restart Device',
    card_logs: 'System Logs',
    logs_desc: 'Live ESP log output via WebSocket',
    btn_open_logs: 'Open Log Viewer',
    card_speedtest: 'WiFi Speedtest',
    speedtest_desc: 'Measure latency and throughput to this device',
    btn_open_speedtest: 'Open Speedtest',
    msg_scanning: 'Scanning...',
    msg_scanning_ap: 'Scanning (SoftAP may drop briefly)...',
    msg_no_networks: 'No networks found',
    msg_scan_failed: 'Scan failed',
    msg_enter_ssid: 'Enter network name',
    msg_saved_restarting: 'Saved! Restarting...',
    msg_error: 'Error',
    msg_saved: 'Saved!',
    msg_enter_name: 'Enter a name',
    msg_saved_restart_apply: 'Saved! Restart to apply.',
    msg_select_file: 'Select a file',
    msg_uploading: 'Uploading...',
    msg_done_reboot: 'Done! Rebooting...',
    msg_rebooting: 'Rebooting...',
    confirm_restart: 'Restart the device?',
    msg_restarting: 'Restarting...',
    status_ethernet: 'Ethernet: ',
    status_wifi: 'WiFi: ',
    status_not_connected: 'Not connected - Configure WiFi below',
    rssi_excellent: ' (excellent)',
    rssi_good: ' (good)',
    rssi_fair: ' (fair)',
    rssi_poor: ' (poor)',
    confirm_dual_21:
      'Switch to 2.1 (Satellites / Sub)?\n\nThe second amplifier is reconfigured as PBTL mono: its OUT_A and OUT_B terminals must be bridged together and wired to a single subwoofer.\n\nRewire before restarting.',
    confirm_dual_biamp:
      'Switch to Bi-Amp?\n\nBoth amplifiers run as stereo BTL, with OUT_A driving the woofer and OUT_B the tweeter of one speaker.\n\nIf OUT_A and OUT_B are still bridged for a PBTL subwoofer you MUST unbridge them first - leaving them shorted drives the two outputs against each other and can damage the amplifier and its output filters.',
    msg_restart_wiring: 'Restart to apply the new wiring.',
    msg_saved_rewire: 'Saved! Rewire the speakers, then restart to apply.',

    /* ---- eq.html ---- */
    eq_title: 'EQ - AirPlay Receiver',
    eq_header: 'Equalizer',
    eq_subtitle_15band: '15-Band Parametric EQ',
    eq_subtitle_biamp: 'Bi-Amp: 2-Way Active Crossover',
    nav_back_to_settings: '← Back to Settings',
    eq_bands_title: 'EQ Bands',
    btn_apply: 'Apply',
    btn_flat_reset: 'Flat (Reset)',
    preset_placeholder: '-- Presets --',
    preset_bass_boost: 'Bass Boost',
    preset_treble_boost: 'Treble Boost',
    preset_v_shape: 'V-Shape',
    preset_vocal: 'Vocal Presence',
    preset_loudness: 'Loudness',
    sub_title: 'Subwoofer',
    sub_level_label: 'Sub Level',
    sub_crossover_label: 'Crossover',
    hint_sub_xo:
      'Linkwitz-Riley 24 dB/oct. The sub is low-passed and the speakers are high-passed at this frequency. Moving it re-spaces the EQ bands below and resets them to flat.',
    btn_save_sub: 'Save Sub Settings',
    per_way_eq_title: 'Per-Way EQ',
    btn_reset: 'Reset',
    biamp_xo_title: 'Bi-Amp Crossover',
    ba_xo_label: 'Woofer / Tweeter Crossover',
    hint_biamp_xo:
      'Linkwitz-Riley 24 dB/oct. Each amplifier drives one speaker; the EQ band centres follow this frequency.',
    ba_swap_label: 'Woofer Output',
    ba_swap_option_a: 'Channel A (woofer) / Channel B (tweeter)',
    ba_swap_option_b: 'Channel B (woofer) / Channel A (tweeter)',
    btn_save_crossover: 'Save Crossover',
    per_driver_eq_title: 'Per-Driver EQ',
    crossover_off: 'Off',
    tab_satellites: 'Satellites',
    tab_sub: 'Sub',
    tab_left_woofer: 'Left Woofer',
    tab_left_tweeter: 'Left Tweeter',
    tab_right_woofer: 'Right Woofer',
    tab_right_tweeter: 'Right Tweeter',
    eq_saved: 'Saved',
    msg_eq_applied: 'EQ applied',
    msg_failed: 'Failed',
    eq_err_applying: 'Error applying EQ',
    eq_err_saving_sub: 'Error saving sub settings',
    eq_err_saving_crossover: 'Error saving crossover',

    /* ---- logs.html ---- */
    logs_title: 'System Logs',
    nav_back: '← Back',
    btn_clear: 'Clear',
    auto_scroll_on: 'Auto-scroll: ON',
    auto_scroll_off: 'Auto-scroll: OFF',

    /* ---- speedtest.html ---- */
    speedtest_title: 'WiFi Speedtest',
    speedtest_sub:
      'Measure latency and throughput between this browser and the device.',
    ping_title: 'Ping (RTT)',
    lbl_samples: 'Samples',
    lbl_min: 'Min',
    lbl_avg: 'Avg',
    lbl_max: 'Max',
    lbl_jitter: 'Jitter (stdev)',
    btn_run_pings: 'Run 20 Pings',
    download_title: 'Download (device → browser)',
    lbl_bytes: 'Bytes',
    lbl_elapsed: 'Elapsed',
    lbl_payload_size: 'Payload size',
    btn_start_download: 'Start Download Test',
    upload_title: 'Upload (browser → device)',
    btn_start_upload: 'Start Upload Test',
    log_title: 'Log',
    nav_back_to_main: '← Back to main',
    log_ping_result:
      'ping n={n} min={min} avg={avg} max={max} sd={sd} ms',
    log_ping_err: 'ping err: ',
    log_download_result: 'download {bytes} in {ms} ms = {mbps} Mbit/s',
    log_dl_err: 'dl err: ',
    log_upload_result:
      'upload {bytes} in {ms} ms = {mbps} Mbit/s (server: {server})',
    log_ul_err: 'ul err: '
  }
};

var cur = (function () {
  var l = localStorage.getItem('lang');
  return I18N[l] ? l : 'zh';
})();

/* Translate a key, optionally filling {name} placeholders from vars. Falls
 * back to the key itself if missing, so a gap never blanks the UI. */
function t(key, vars) {
  var s = (I18N[cur] && I18N[cur][key]) || key;
  if (vars) {
    for (var k in vars) {
      s = s.split('{' + k + '}').join(vars[k]);
    }
  }
  return s;
}

function getLang() {
  var l = localStorage.getItem('lang');
  return I18N[l] ? l : 'zh';
}

/* Apply the dictionary to the page: translate every [data-i18n] (textContent)
 * and [data-i18n-placeholder] (placeholder), sync the switcher, then unhide the
 * body. Pages may set window.onLangChange to refresh JS-set text live. */
function applyI18n(lang) {
  if (!I18N[lang]) {
    lang = 'zh';
  }
  cur = lang;
  document.documentElement.lang = lang;
  var dict = I18N[lang];
  document.querySelectorAll('[data-i18n]').forEach(function (el) {
    var k = el.getAttribute('data-i18n');
    if (dict[k]) {
      el.textContent = dict[k];
    }
  });
  document.querySelectorAll('[data-i18n-placeholder]').forEach(function (el) {
    var k = el.getAttribute('data-i18n-placeholder');
    if (dict[k]) {
      el.placeholder = dict[k];
    }
  });
  var sel = document.getElementById('lang-select');
  if (sel) {
    sel.value = lang;
  }
  try {
    document.body.style.visibility = 'visible';
  } catch (e) {
    /* body not ready yet - ignore */
  }
}

/* Notify the page that the language changed so it can re-render JS-set text
 * (status bar, EQ tabs/subtitle, log scroll button). Only called from
 * setLang/reconcile, not the initial apply, so the page's own init renders
 * dynamic parts in the initial language without a redundant refresh. */
function dispatchChange() {
  if (typeof window.onLangChange === 'function') {
    try {
      window.onLangChange(cur);
    } catch (e) {
      /* page refresh is best-effort */
    }
  }
}

function setLang(lang) {
  if (!I18N[lang]) {
    lang = 'zh';
  }
  localStorage.setItem('lang', lang);
  applyI18n(lang);
  dispatchChange();
  fetch('/api/system/language', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ lang: lang })
  }).catch(function () {});
}

/* On a first visit (no localStorage), adopt the value persisted in NVS so a
 * language chosen on another browser carries over. The local choice, when
 * present, always wins. */
function reconcileLang() {
  if (localStorage.getItem('lang')) {
    return;
  }
  fetch('/api/system/language')
    .then(function (r) {
      return r.json();
    })
    .then(function (d) {
      if (d && d.success && d.lang && d.lang !== cur) {
        localStorage.setItem('lang', d.lang);
        applyI18n(d.lang);
        dispatchChange();
      }
    })
    .catch(function () {});
}

document.addEventListener('DOMContentLoaded', function () {
  applyI18n(getLang());
  reconcileLang();
});

/* Shared product UI additions. */



I18N.zh.msg_assets_mismatch="网页资源与当前产品固件不匹配。请使用此产品、此版本发布包中的 SPIFFS 文件更新网页资源。产品专属功能暂不可用。";
I18N.en.msg_assets_mismatch="Web assets do not match this product firmware. Update SPIFFS using the file from the same product and release. Product controls are unavailable until the update.";

I18N.zh.msg_assets_version="网页资源与应用来自不同版本，接口兼容，可继续使用。网页 / 应用版本：";
I18N.en.msg_assets_version="Web assets and application are from different releases but are compatible. Assets / application:";


Object.assign(I18N.zh,{
  "anyplay_0": "蓝牙输出",
  "anyplay_1": "正在读取发送板状态…",
  "anyplay_2": "UART 发送板",
  "anyplay_3": "蓝牙连接 / 媒体",
  "anyplay_4": "当前音箱",
  "anyplay_5": "协商协议 / 编码码率",
  "anyplay_6": "MTU / 采样率",
  "anyplay_7": "AirPlay / 目标音量",
  "anyplay_8": "音箱实际音量",
  "anyplay_9": "音量路径 / 回退原因",
  "anyplay_10": "自动连接上次成功使用的音箱",
  "anyplay_11": "AirPlay 同步音箱音量（不支持时使用数字音量）",
  "anyplay_12": "首次使用请扫描并选择音箱；“连接”会按需发起配对。暂停保留蓝牙连接，手动断开后本次运行停止自动重连。音箱按键只更新实际音量显示。",
  "anyplay_13": "扫描设备",
  "anyplay_14": "停止扫描",
  "anyplay_15": "断开连接",
  "anyplay_16": "配对请求",
  "anyplay_17": "确认配对",
  "anyplay_18": "拒绝",
  "anyplay_19": "发现设备",
  "anyplay_20": "已绑定设备",
  "anyplay_21": "输出协议",
  "anyplay_22": "AAC 目标码率（kbps）",
  "anyplay_23": "保存协议与码率",
  "anyplay_24": "目标码率不保证音箱能接受；协议更改可能暂停媒体并重新连接，成功后跟随 AirPlay。AAC 上限为 256 kbps。",
  "anyplay_25": "开始媒体",
  "anyplay_26": "暂停媒体",
  "anyplay_27": "重试 / 恢复自动播放",
  "anyplay_28": "诊断参数",
  "anyplay_29": "参数组",
  "anyplay_30": "协商 / 码率 / MTU / RSSI 偏差",
  "anyplay_31": "SBC 编码参数",
  "anyplay_32": "I2S 输入 / 溢出",
  "anyplay_33": "编码 / 耗时 / 错误",
  "anyplay_34": "包大小 / 发送 / 应用丢弃",
  "anyplay_35": "发送队列 / 栈丢弃",
  "anyplay_36": "拥塞 / 发送间隔",
  "anyplay_37": "发送板内存 / 错误",
  "anyplay_38": "UART 帧 / CRC / 重试",
  "anyplay_39": "发送板摘要",
  "anyplay_40": "连接 RSSI 为相对理想接收区间的偏差，并非扫描时的 dBm；MTU 是协商限制，不能直接用来判断信号强弱。发送计数不能证明音箱已播放。",
  "anyplay_41": "原始参数",
  "audio_sync_label": "音频同步偏移（毫秒）",
  "audio_sync_help": "正值延后播放，负值提前播放。使用 -200 补偿外部音箱 200 毫秒延迟。立即生效并保存。",
  "audio_sync_save": "保存同步偏移",
  "audio_sync_reset": "重置为 0",
  "info_uptime": "运行时间",
  "info_reset": "复位原因",
  "lbl_input_channel": "输入声道",
  "chan_both": "双声道 (L+R)/2",
  "card_settings_more": "音频与显示设置"
});

Object.assign(I18N.en,{
  "anyplay_0": "Bluetooth output",
  "anyplay_1": "Reading sender status...",
  "anyplay_2": "UART sender",
  "anyplay_3": "Bluetooth / media",
  "anyplay_4": "Current speaker",
  "anyplay_5": "Negotiated codec / bitrate",
  "anyplay_6": "MTU / sample rate",
  "anyplay_7": "AirPlay / target volume",
  "anyplay_8": "Actual speaker volume",
  "anyplay_9": "Volume path / fallback reason",
  "anyplay_10": "Automatically connect to the last used speaker",
  "anyplay_11": "Sync AirPlay volume to the speaker (digital fallback if unsupported)",
  "anyplay_12": "Scan and select a speaker. Connecting starts pairing when needed. Pausing keeps Bluetooth connected; manual disconnect disables automatic reconnection until restart. Speaker buttons only update the actual volume display.",
  "anyplay_13": "Scan devices",
  "anyplay_14": "Stop scan",
  "anyplay_15": "Disconnect",
  "anyplay_16": "Pairing request",
  "anyplay_17": "Confirm pairing",
  "anyplay_18": "Reject",
  "anyplay_19": "Discovered devices",
  "anyplay_20": "Bonded devices",
  "anyplay_21": "Output codec",
  "anyplay_22": "AAC target bitrate (kbps)",
  "anyplay_23": "Save codec and bitrate",
  "anyplay_24": "The speaker may reject the target bitrate. Changing codec may pause media and reconnect, then follow AirPlay. AAC maximum is 256 kbps.",
  "anyplay_25": "Start media",
  "anyplay_26": "Pause media",
  "anyplay_27": "Retry / resume automatic playback",
  "anyplay_28": "Diagnostics",
  "anyplay_29": "Parameter group",
  "anyplay_30": "Negotiation / bitrate / MTU / RSSI deviation",
  "anyplay_31": "SBC encoder parameters",
  "anyplay_32": "I2S input / overflow",
  "anyplay_33": "Encoder / timing / errors",
  "anyplay_34": "Packet size / sending / application drops",
  "anyplay_35": "Send queue / stack drops",
  "anyplay_36": "Congestion / send interval",
  "anyplay_37": "Sender memory / errors",
  "anyplay_38": "UART frames / CRC / retries",
  "anyplay_39": "Sender summary",
  "anyplay_40": "Connection RSSI is a deviation from the ideal range, not scan RSSI in dBm. MTU is a negotiated limit, not a signal-strength measure. Sent counters do not prove speaker playback.",
  "anyplay_41": "Raw data",
  "audio_sync_label": "Audio Sync Offset (ms)",
  "audio_sync_help": "Positive values play later; negative values play earlier. Use -200 to compensate for 200 ms of external speaker delay. Applies immediately and survives restarts.",
  "audio_sync_save": "Save Sync Offset",
  "audio_sync_reset": "Reset to 0",
  "info_uptime": "Uptime",
  "info_reset": "Reset reason",
  "lbl_input_channel": "Input channel",
  "chan_both": "Both (L+R)/2",
  "card_settings_more": "Audio and Display Settings"
});
