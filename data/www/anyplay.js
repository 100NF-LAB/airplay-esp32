/* Product-only controls. The loader calls initAnyPlayCube after capabilities resolve. */
var btEnglish={"未知错误":"Unknown error","尚未获取":"Not received"," 秒前":" s ago","未连接":"Disconnected","连接中":"Connecting","已连接":"Connected","断开中":"Disconnecting","已暂停":"Paused","启动中":"Starting","播放中":"Playing","等待 I2S":"Waiting for I2S","暂停中":"Pausing","故障":"Fault","操作编号缺失":"Missing operation ID","：已加入队列（":": queued (","扫描设备":"Scan devices","停止扫描":"Stop scan","连接 / 配对":"Connect / pair","断开连接":"Disconnect","删除绑定":"Remove bond","回复配对":"Reply to pairing","开始媒体":"Start media","暂停媒体":"Pause media","重试播放":"Retry playback","保存设置":"Save settings","AAC 目标码率必须是 64–256 kbps 的整数":"AAC bitrate must be an integer from 64 to 256 kbps","保存协议与码率":"Save codec and bitrate","在音箱上确认配对":"Confirm pairing on the speaker","蓝牙配对请求":"Bluetooth pairing request","请核对音箱显示的数字后确认。":"Check the number on the speaker before confirming.","请输入音箱要求的 16 位数字 PIN。":"Enter the 16-digit PIN required by the speaker.","请输入音箱 PIN（1–16 位数字）。":"Enter the speaker PIN (1-16 digits).","请输入 6 位数字 passkey，保留前导零。":"Enter the 6-digit passkey, keeping leading zeros.","请在音箱上输入或确认上方数字，无需在本页回复。":"Enter or confirm this number on the speaker; no reply is needed here.","剩余 ":"Remaining "," 秒":" s","配对请求已过期，正在刷新状态":"Pairing expired; refreshing status","PIN / passkey 格式不正确，请保留前导零":"Invalid PIN / passkey; keep leading zeros","未启用":"Disabled","离线":"Offline","在线 / 就绪":"Online / ready","在线 / 初始化中":"Online / initializing","尚未连接":"No speaker connected","未知":"Unknown","音箱绝对音量":"Speaker absolute volume","S3 数字音量":"S3 digital volume","切换中 / 静音保护":"Switching / mute protection","秒":"s","曲目进度：AirPlay ":"Track progress: AirPlay ","；发送板 ":"; sender ","（缓存 ":" (cache ","固件未支持":"Unsupported by sender","此固件未启用 UART 蓝牙输出。":"UART Bluetooth output is disabled in this firmware.","发送板离线：请检查电源、共地和 UART 接线。":"Sender offline: check power, ground and UART wiring.","已手动断开，显式连接或重启后恢复自动连接。":"Manually disconnected; connect explicitly or restart to enable automatic connection.","请扫描并选择音箱。":"Scan and select a speaker.","媒体跟随 AirPlay 播放状态。":"Media follows AirPlay playback."," 最近错误：":" Last error: ","正在刷新 · ":"Refreshing / ","缓存 ":"Cache ","暂无已绑定设备":"No bonded devices","暂无发现设备":"No discovered devices","未命名设备":"Unnamed device"," · RSSI 未知":" / RSSI unknown"," · 已绑定":" / bonded","删除绑定：":"Remove bond: ","？当前设备需先断开。":"? Disconnect the current speaker first.","音频 MTU（字节）":"Audio MTU (bytes)","协商协议":"Negotiated codec","协议偏好":"Codec preference","编码码率（bps）":"Encoder bitrate (bps)","AAC 目标（bps）":"AAC target (bps)","音箱 AAC 上限（bps）":"Speaker AAC limit (bps)","AAC 协商值（bps）":"Negotiated AAC (bps)","协商采样率（Hz）":"Negotiated sample rate (Hz)","连接 RSSI 偏差":"Connection RSSI deviation","RSSI 年龄（ms）":"RSSI age (ms)","输入溢出次数":"Input overflows","输入超时次数":"Input timeouts","应用丢包":"Application packet drops","超 MTU 包":"Oversize MTU packets","有效负载上限（字节）":"Payload limit (bytes)","最大编码包（字节）":"Maximum encoded packet (bytes)","已提交包数":"Submitted packets","队列满次数":"Queue full count","蓝牙栈丢弃":"Bluetooth stack drops","当前拥塞":"Currently congested","拥塞次数":"Congestion events","可用内存（字节）":"Free memory (bytes)","最低可用内存（字节）":"Minimum free memory (bytes)","最大连续内存（字节）":"Largest free block (bytes)","PSRAM（字节）":"PSRAM (bytes)","I2S 最近块峰值（0–32768）":"Latest I2S block peak (0-32768)","编码前最近块峰值（0–32768）":"Latest encoder block peak (0-32768)","I2S 非零块数":"Nonzero I2S blocks","编码前非零块数":"Nonzero encoder blocks","距最近非零输入（ms）":"Last nonzero input age (ms)","距最近非零编码输入（ms）":"Last nonzero encoder input age (ms)","距最近完整输入块（ms）":"Last complete input block age (ms)","本次首包 RTP 时间戳":"First RTP timestamp this stream","最近包 RTP 时间戳":"Latest RTP timestamp","协议未知":"Unknown protocol"," · I2S 格式":" / I2S format: ","匹配":"match","不匹配":"mismatch"," · 输入重试 ":" / input retries "," · 正在配置发送板":" / configuring sender","状态":"Status","等待发送板返回此组参数":"Waiting for sender diagnostics","完成":"Done","失败":"Failed","：结果等待超时，请查看当前状态":": operation timed out; check current status","，请查看当前状态":"; check current status","：暂时无法查询结果，将继续等待":": result temporarily unavailable; waiting","无法读取蓝牙状态：":"Cannot read Bluetooth status: "};
var btChinese={'连接 / 配对':'连接','删除绑定':'取消配对','暂无已绑定设备':'暂无已配对音箱','暂无发现设备':'未发现音箱',' · 已绑定':' · 已配对','开始媒体':'启动音频传输','暂停媒体':'暂停音频传输','重试播放':'重试音频传输','保存协议与码率':'保存编码设置','播放中':'传输中','已暂停':'传输已暂停','等待 I2S':'等待音频输入'};
function btL(text){return typeof cur!=='undefined'&&cur==='en'?(btEnglish[text]||text):(btChinese[text]||text);}
Object.assign(btEnglish,{
  '连接 / 配对':'Connect', '删除绑定':'Forget speaker', '暂无已绑定设备':'No paired speakers',
  '暂无发现设备':'No speakers found', ' · 已绑定':' · Paired',
  '开始媒体':'Start audio transmission', '暂停媒体':'Pause audio transmission', '重试播放':'Retry audio transmission',
  '保存协议与码率':'Save codec settings', '播放中':'Transmitting', '已暂停':'Transmission idle',
  '等待 I2S':'Waiting for audio input', '在线 / 就绪':'Ready', '在线 / 初始化中':'Starting',
  '音箱绝对音量':'Speaker volume', 'S3 数字音量':'Software volume', '切换中 / 静音保护':'Switching volume control',
  '保存音量同步':'Save volume sync', '保存连接设置':'Save connection settings'
});
function btCopy(key,zh,en){var value=typeof t==='function'?t(key):key;return value!==key?value:(typeof cur!=='undefined'&&cur==='en'?en:zh);}
function btMarkSaved(control){if(typeof window.markSettingsSaved==='function')window.markSettingsSaved(control);}
var audioSyncLoaded=false,audioSyncSaving=false;
async function loadAudioSync(){
  var input=btEl('audio-sync-offset'),save=btEl('audio-sync-save'),reset=btEl('audio-sync-reset');
  input.disabled=true;save.disabled=true;reset.disabled=true;audioSyncLoaded=false;
  btEl('logo-delay-value').textContent='—';
  try{var d=await btFetch('/api/audio/sync');
    if(!d.success||!Number.isInteger(d.offset_ms))throw new Error(d.error||'Invalid audio sync response');
    input.min=d.min_ms==null?-1000:d.min_ms;input.max=d.max_ms==null?1000:d.max_ms;input.value=d.offset_ms;
    btEl('logo-delay-value').textContent=Math.abs(d.offset_ms)+' ms';
    audioSyncLoaded=true;btMarkSaved(input);btEl('audio-sync-msg').replaceChildren();}
  catch(e){msg('audio-sync-msg',btCopy('audio_sync_load_failed','无法读取播放时间偏移，请重试。','Could not load the playback offset. Try again.'),'err');console.warn(e);
    var retry=document.createElement('button');retry.type='button';retry.className='btn btn-secondary';retry.setAttribute('data-i18n','btn_retry');
    retry.textContent=btCopy('btn_retry','重试','Retry');retry.onclick=loadAudioSync;btEl('audio-sync-msg').appendChild(retry);}
  finally{input.disabled=!audioSyncLoaded||audioCalibrationBusy;save.disabled=!audioSyncLoaded||audioCalibrationBusy;reset.disabled=!audioSyncLoaded||audioCalibrationBusy;}}
async function saveAudioSync(){
  if(!audioSyncLoaded||audioSyncSaving||audioCalibrationBusy)return;
  var input=document.getElementById('audio-sync-offset');var value=Number(input.value);
  if(!input.value.trim()||!Number.isInteger(value)||!input.checkValidity()){
    msg('audio-sync-msg',btCopy('audio_sync_invalid','请输入 −1000 至 1000 之间的整数。','Enter a whole number from −1000 to 1000.'),'err');return;}
  var save=document.getElementById('audio-sync-save');var reset=document.getElementById('audio-sync-reset');
  save.disabled=true;reset.disabled=true;input.disabled=true;audioSyncSaving=true;
  try{var r=await fetch('/api/audio/sync',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({offset_ms:value})});
    var d=await r.json();if(r.ok&&d.success){input.value=d.offset_ms;btEl('logo-delay-value').textContent=Math.abs(d.offset_ms)+' ms';btMarkSaved(input);msg('audio-sync-msg',btCopy('audio_sync_applied','已保存并生效','Saved and applied'),'ok');}
    else{console.warn('audio.sync',d.error);msg('audio-sync-msg',btCopy('audio_sync_save_failed','保存失败，请重试。','Could not save. Try again.'),'err');}}
  catch(e){msg('audio-sync-msg',btCopy('audio_sync_save_failed','保存失败，请重试。','Could not save. Try again.'),'err');console.error(e);}
  finally{save.disabled=false;reset.disabled=false;input.disabled=false;audioSyncSaving=false;}}
function resetAudioSync(){document.getElementById('audio-sync-offset').value=0;return saveAudioSync();}

var audioCalibrationBusy=false,audioCalibrationTimer=null;
function calibrationError(code){
  var messages={
    BT_NOT_READY:['请先连接蓝牙音箱。','Connect a Bluetooth speaker first.'],
    BT_CHANGED:['蓝牙连接已变化，请重新校准。','Bluetooth connection changed. Calibrate again.'],
    OUTPUT_MUTED:['请解除静音并提高音箱音量后重试。','Unmute and raise the speaker volume, then try again.'],
    AUDIO_BUSY_OR_OFFLINE:['请先连接 Wi-Fi，并断开 AirPlay 后重试。','Connect Wi-Fi and disconnect AirPlay, then try again.'],
    TEST_SOUND_NOT_DETECTED:['未清晰录到测试音。请将音箱靠近麦克风、适当提高音量并保持安静。原偏移未修改。','Test sound was not clear. Move the speaker closer, raise its volume, and keep quiet. The previous offset is unchanged.'],
    MEASUREMENTS_INCONSISTENT:['三次测量不一致，请保持安静后重试。原偏移未修改。','Measurements differed. Keep quiet and retry. The previous offset is unchanged.'],
    CANCELLED:['校准已中止，原偏移未修改。','Calibration stopped. The previous offset is unchanged.'],
    MIC_INIT_FAILED:['麦克风初始化失败，请检查接线后重试。','Microphone initialization failed. Check its wiring and retry.'],
    MIC_READ_FAILED:['麦克风采集失败，请检查接线后重试。','Microphone capture failed. Check its wiring and retry.'],
    BLUETOOTH_OUTPUT_REQUIRED:['请先切换至蓝牙输出。','Switch to Bluetooth output first.']
  };
  var pair=messages[code]||['校准失败，请重试。原偏移未修改。','Calibration failed. Retry. The previous offset is unchanged.'];
  return typeof cur!=='undefined'&&cur==='en'?pair[1]:pair[0];
}
function setCalibrationBusy(value){
  audioCalibrationBusy=value;
  ['audio-calibrate','audio-sync-save','audio-sync-reset','audio-sync-offset'].forEach(function(id){var el=btEl(id);if(el)el.disabled=value||!audioSyncLoaded;});
}
async function pollAudioCalibration(){
  clearTimeout(audioCalibrationTimer);
  try{
    var result=await btFetch('/api/audio/calibration');
    setCalibrationBusy(result.active);
    if(result.active){
      var phases={warming_up:['正在准备音箱…','Preparing speaker…'],measuring:['正在播放测试音并测量…','Playing test sounds and measuring…'],analysing:['正在分析录音…','Analysing recording…']};
      var label=phases[result.state]||['正在启动校准…','Starting calibration…'];
      msg('audio-calibration-msg',typeof cur!=='undefined'&&cur==='en'?label[1]:label[0],'');
      audioCalibrationTimer=setTimeout(pollAudioCalibration,700);
    }else if(result.state==='done'){
      await loadAudioSync();
      msg('audio-calibration-msg',(typeof cur!=='undefined'&&cur==='en'?'Calibrated and saved: ':'校准完成，已保存：')+result.offset_ms+' ms','ok');
    }else if(result.state==='failed')msg('audio-calibration-msg',calibrationError(result.error),'err');
  }catch(e){
    msg('audio-calibration-msg',typeof cur!=='undefined'&&cur==='en'?'Could not read calibration status. Reconnecting…':'暂时无法读取校准状态，正在重连…','err');
    audioCalibrationTimer=setTimeout(pollAudioCalibration,2000);
  }
}
async function startAudioCalibration(){
  if(audioCalibrationBusy)return;
  setCalibrationBusy(true);
  try{await btFetch('/api/audio/calibration',{});await pollAudioCalibration();}
  catch(e){setCalibrationBusy(false);msg('audio-calibration-msg',calibrationError(e.message),'err');}
}

/* The Bluetooth panel uses cached HTTP polling; sharing the log WebSocket
   would mix JSON state with plaintext ESP logs. All remote strings use DOM text. */
var btStatus=null,btPair=null,btPairBoot=null,btPairDeadline=0,btOperations=new Map();
var btPollTimer=null,btPolling=false,btPollAgain=false,btLastDevices=0,btSettingsDirty=false,btSettingsPending=0,btToggleDirty={};
function btEl(id){return document.getElementById(id);}
function btText(id,value){var node=btEl(id);if(node)node.textContent=value==null||value===''?'-':String(value);}
function btErrorText(value){return typeof value==='string'?value:JSON.stringify(value||btL("未知错误"));}
function btMessage(text,type,target){var parent=btEl(target||'bt-msg');if(!parent)return;var node=document.createElement('div');node.className='msg '+type;node.textContent=text;parent.replaceChildren(node);if(type==='ok')setTimeout(function(){if(parent.children[0]===node)parent.replaceChildren();},5000);}
function btAge(value){return value==null||value<0?btL("尚未获取"):(Math.round(value/100)/10)+btL(" 秒前");}
function btState(value){var labels={disconnected:btL("未连接"),connecting:btL("连接中"),connected:btL("已连接"),disconnecting:btL("断开中"),idle:btL("已暂停"),starting:btL("启动中"),running:btL("播放中"),waiting_input:btL("等待 I2S"),stopping:btL("暂停中"),fault:btL("故障")};return labels[value]||value||'-';}
async function btFetch(path,body){
  var abort=new AbortController();var timer=setTimeout(function(){abort.abort();},4000);
  try{var options={cache:'no-store',signal:abort.signal};
    if(body!==undefined){options.method='POST';options.headers={'Content-Type':'application/json'};options.body=JSON.stringify(body);}
    var response=await fetch(path,options);var result=await response.json();
    if(!response.ok){var error=new Error(btErrorText(result.error||response.status));error.http_status=response.status;throw error;}return result;
  }finally{clearTimeout(timer);}}
async function btSubmit(path,body,label,target,control){
  try{var result=await btFetch(path,body);if(!Number.isInteger(result.operation_id))throw new Error(btL("操作编号缺失"));
    btOperations.set(result.operation_id,{label:label,started:Date.now(),target:target,control:control});
    btMessage(label+' · '+btCopy('bt_operation_waiting','正在处理','Working'),'info',target);btRequestPoll();return result.operation_id;
  }catch(error){console.warn('Bluetooth operation failed',error);btMessage(btCopy('bt_operation_failed','操作未完成，请重试。','The operation did not complete. Try again.'),'err',target);return null;}}
var btActionsSubmitting={};
async function btAction(action,args){
  if(btActionsSubmitting[action]||Array.from(btOperations.values()).some(function(op){return op.action===action;}))return null;
  var labels={'bt.scan.start':btL("扫描设备"),'bt.scan.stop':btL("停止扫描"),'bt.connect':btL("连接 / 配对"),'bt.disconnect':btL("断开连接"),'bt.bond.remove':btL("删除绑定"),'bt.pair.reply':btL("回复配对"),'stream.start':btL("开始媒体"),'stream.stop':btL("暂停媒体"),retry:btL("重试播放")};
  btActionsSubmitting[action]=true;
  try{var id=await btSubmit('/api/bt/action',{action:action,args:args||{}},labels[action]||action,action.indexOf('stream.')===0||action==='retry'?'bt-diagnostics-msg':'bt-msg');if(id!=null)btOperations.get(id).action=action;return id;}
  finally{delete btActionsSubmitting[action];}}
function btMarkSettingsDirty(){btSettingsDirty=true;}
function btMarkToggleDirty(name){btToggleDirty[name]=true;}
window.discardAnyPlayEdits=function(){btSettingsDirty=false;btToggleDirty={};};
function btSettingsBusy(){return !!btSettingsPending||Array.from(btOperations.values()).some(function(op){return op.settings;});}
async function btSaveToggle(name,input){
  if(!btStatus||!btStatus.enabled||btSettingsBusy())return;
  var requested=input.checked;input.disabled=true;btSettingsPending++;btToggleDirty[name]=true;
  var target=name==='volume_sync'?'bt-volume-sync-msg':name==='keep_awake'?'bt-keep-awake-msg':'bt-connection-msg';
  var button=btEl(name==='volume_sync'?'bt-volume-sync-save':name==='keep_awake'?'bt-keep-awake-save':'bt-connection-save');if(button)button.disabled=true;
  var label=name==='keep_awake'?btCopy('keep_awake_save','保存防休眠设置','Save sleep prevention'):btL(name==='volume_sync'?'保存音量同步':'保存连接设置');
  try{var body={};body[name]=requested;var id=await btSubmit('/api/bt/settings',body,label,target,input);
    if(id!=null){var operation=btOperations.get(id);operation.settings=true;operation.setting=name;}}
  finally{btSettingsPending--;input.disabled=!!(btStatus&&!btStatus.enabled)||btSettingsBusy();if(button)button.disabled=input.disabled;}}
async function btSaveCodec(){
  if(!btStatus||!btStatus.enabled||btSettingsBusy())return;
  var input=btEl('bt-aac-bitrate'),value=Number(input.value);
  if(!input.value.trim()||!Number.isInteger(value)||!input.checkValidity()){
    btMessage(btL("AAC 目标码率必须是 64–256 kbps 的整数"),'err','bt-codec-msg');return;}
  btEl('bt-save-codec').disabled=true;btEl('bt-codec').disabled=true;input.disabled=true;btSettingsPending++;btSettingsDirty=true;
  try{var id=await btSubmit('/api/bt/settings',{codec:btEl('bt-codec').value,aac_bitrate:value*1000},btL("保存协议与码率"),'bt-codec-msg',input);
    if(id!=null){var operation=btOperations.get(id);operation.settings=true;operation.setting='codec';}
  }finally{btSettingsPending--;var disabled=!!(btStatus&&!btStatus.enabled)||btSettingsBusy();btEl('bt-save-codec').disabled=disabled;btEl('bt-codec').disabled=disabled;input.disabled=disabled;}}
function btRenderPair(pair,boot){
  pair=pair&&pair.pending!==false&&pair.pair_id!=null?pair:null;
  if(!pair){btPair=null;btEl('bt-pair').hidden=true;return;}
  var changed=!btPair||btPair.pair_id!==pair.pair_id||btPairBoot!==boot;
  btPair=pair;btPairBoot=boot;btPairDeadline=performance.now()+Math.max(0,Number(pair.remaining_ms)||0);
  btEl('bt-pair').hidden=false;btText('bt-pair-device',pair.address);
  btText('bt-pair-title',pair.kind==='display'?btL("在音箱上确认配对"):btL("蓝牙配对请求"));
  btEl('bt-pair-number').textContent=pair.number==null?'':String(pair.number);
  var needsInput=pair.kind==='pin'||pair.kind==='passkey';
  var help=pair.kind==='confirm'?btL("请核对音箱显示的数字后确认。"):
    pair.kind==='pin'?(pair.min_16_digit?btL("请输入音箱要求的 16 位数字 PIN。"):btL("请输入音箱 PIN（1–16 位数字）。")):
    pair.kind==='passkey'?btL("请输入 6 位数字 passkey，保留前导零。"):btL("请在音箱上输入或确认上方数字，无需在本页回复。");
  btText('bt-pair-help',help);btEl('bt-pair-input').hidden=!needsInput;
  btEl('bt-pair-input').maxLength=pair.kind==='passkey'?6:16;
  if(changed)btEl('bt-pair-input').value='';
  btEl('bt-pair-accept').hidden=pair.kind==='display';btEl('bt-pair-reject').hidden=pair.kind==='display';
  btUpdateCountdown();}
function btUpdateCountdown(){if(!btPair)return;var left=Math.max(0,Math.ceil((btPairDeadline-performance.now())/1000));
  btText('bt-pair-time',left?btL("剩余 ")+left+btL(" 秒"):btL("配对请求已过期，正在刷新状态"));
  btEl('bt-pair-accept').disabled=!left;btEl('bt-pair-reject').disabled=!left;}
async function btPairReply(accept){
  if(!btPair||performance.now()>=btPairDeadline)return;
  var args={pair_id:btPair.pair_id,accept:accept,boot:btPairBoot};
  if(accept&&(btPair.kind==='pin'||btPair.kind==='passkey')){
    var value=btEl('bt-pair-input').value;var valid=btPair.kind==='passkey'?/^\d{6}$/.test(value):
      (btPair.min_16_digit?/^\d{16}$/.test(value):/^\d{1,16}$/.test(value));
    if(!valid){btMessage(btL("PIN / passkey 格式不正确，请保留前导零"),'err');return;}
    args[btPair.kind]=value;}
  btEl('bt-pair-accept').disabled=true;btEl('bt-pair-reject').disabled=true;
  await btAction('bt.pair.reply',args);}
function btRenderStatus(status){
  btStatus=status;var summary=status.summary||{},link=status.link||{},volume=status.volume||{},settings=status.settings||{};
  var settingsBusy=btSettingsBusy();
  btText('bt-online',!status.enabled?btL("未启用"):!status.online?btL("离线"):status.ready?btCopy('logs_connected','已连接','Connected'):btCopy('logs_connecting','正在连接…','Connecting…'));
  btText('bt-state',status.online?btState(summary.bt_state):btL("未知"));
  btText('bt-peer',status.online?(summary.peer||link.peer||btL("尚未连接")):'-');
  var battery=status.battery||{},batteryKeys={normal:'bt_battery_normal',warning:'bt_battery_warning',critical:'bt_battery_critical',external:'bt_battery_external',full_charge:'bt_battery_full'};
  var batteryFallback={normal:['正常','Normal'],warning:['电量低','Low'],critical:['电量严重不足','Critically low'],external:['外接电源','External power'],full_charge:['已充满','Fully charged']};
  var currentBattery=status.online&&summary.bt_state==='connected'&&battery.conn_id!=null&&battery.conn_id===summary.conn_id;
  var batteryPair=typeof battery.state==='string'&&Object.prototype.hasOwnProperty.call(batteryFallback,battery.state)?batteryFallback[battery.state]:null;
  var batteryLabel=!status.online||summary.bt_state!=='connected'?btCopy('bt_battery_unknown','未知','Unknown'):
    !battery.supported?btCopy('bt_battery_unsupported','不支持读取','Not supported'):
    !currentBattery||!batteryPair?btCopy('bt_battery_unknown','未知','Unknown'):btCopy(batteryKeys[battery.state],batteryPair[0],batteryPair[1]);
  btText('bt-battery',batteryLabel);
  var bitrate=link.encoder_bps||link.aac_negotiated_bps;
  btText('bt-codec-status',status.online?(summary.codec||link.codec||'-').toUpperCase()+(bitrate?' / '+Math.round(bitrate/1000)+' kbps':''):'-');
  btText('bt-link-status',(link.audio_mtu==null?'-':link.audio_mtu+' B')+' / '+(link.negotiated_sample_rate||'-')+' Hz');
  btText('bt-volume-target',(status.airplay_db==null?'-':Number(status.airplay_db).toFixed(1)+' dB')+' / '+(status.target_volume==null?'-':status.target_volume+'/127'));
  var actual=volume.value!=null?volume.value:volume.reported_volume!=null?volume.reported_volume:volume.actual;
  btText('bt-volume-actual',!status.online||actual==null?btCopy('bt_volume_unknown','尚未获取','Not available'):actual+'/127');
  var modes={physical:btL("音箱绝对音量"),software:btL("S3 数字音量"),handover:btL("切换中 / 静音保护")};
  btText('bt-volume-mode',(modes[status.volume_mode]||status.volume_mode||'-')+(status.volume_reason?' / '+status.volume_reason:''));
  var progress=status.playback_progress||{},sent=progress.transmitter||{};
  function trackTime(value){return value==null?btL("未知"):(value/1000).toFixed(1)+btL("秒");}
  btText('bt-track-progress',btL("曲目进度：AirPlay ")+trackTime(progress.position_ms)+' / '+trackTime(progress.duration_ms)+
    btL("；发送板 ")+(progress.supported?trackTime(sent.position_ms)+' / '+trackTime(sent.duration_ms)+btL("（缓存 ")+btAge(progress.cache_age_ms)+'）':btL("固件未支持")));
  var notice=!status.enabled||!status.online?btCopy('bt_module_offline','蓝牙模块未连接，请检查设备电源。','Bluetooth module disconnected. Check the device power.'):
    !status.ready?btCopy('bt_module_starting','蓝牙模块正在启动…','Bluetooth module starting…'):
    status.manual_disconnect?btCopy('bt_manual_disconnect','已断开连接。选择音箱可重新连接。','Disconnected. Select a speaker to reconnect.'):
    summary.discovering?btCopy('bt_scan_in_progress','正在扫描…','Scanning…'):
    status.inhibit_reason||status.last_error||summary.last_error?btCopy('bt_status_issue','音频传输异常，请查看系统诊断。','Audio transmission interrupted. Check system diagnostics.'):
    !settings.last_peer&&summary.bt_state!=='connected'?btCopy('bt_select_speaker','扫描并选择要连接的音箱。','Scan and select a speaker to connect.'):'';
  btEl('bt-notice').textContent=notice;btEl('bt-notice').hidden=!notice;
  document.querySelectorAll('[data-bt-online]').forEach(function(button){button.disabled=!status.enabled||!status.online||!status.ready;});
  if(!settingsBusy){[['auto_connect','bt-auto-connect'],['volume_sync','bt-volume-sync'],['keep_awake','bt-keep-awake']].forEach(function(item){if(!btToggleDirty[item[0]]){btEl(item[1]).checked=!!settings[item[0]];btMarkSaved(btEl(item[1]));}});}
  ['bt-auto-connect','bt-volume-sync','bt-keep-awake'].forEach(function(id){btEl(id).disabled=!status.enabled||settingsBusy;});
  btEl('bt-save-codec').disabled=!status.enabled||settingsBusy;
  ['bt-connection-save','bt-volume-sync-save','bt-keep-awake-save','bt-codec','bt-aac-bitrate'].forEach(function(id){var control=btEl(id);if(control)control.disabled=!status.enabled||settingsBusy;});
  if(!btSettingsDirty&&!settingsBusy){if(settings.codec)btEl('bt-codec').value=settings.codec;if(settings.aac_bitrate)btEl('bt-aac-bitrate').value=settings.aac_bitrate/1000;btMarkSaved(btEl('bt-codec'));}
  btRenderPair(status.online?status.pairing:null,status.boot);}
var btDeviceCache={};
function btRenderDevices(type,cache){
  btDeviceCache[type]=cache;
  var parent=btEl('bt-'+type);parent.replaceChildren();var items=Array.isArray(cache.items)?cache.items:[];
  var freshness=btEl('bt-'+type+'-age');freshness.textContent=cache.refreshing?btCopy('bt_device_list_refreshing','正在更新…','Updating…'):'';freshness.hidden=!cache.refreshing;
  if(!items.length){var empty=document.createElement('p');empty.className='bt-note';empty.textContent=type==='bonded'?btL("暂无已绑定设备"):btL("暂无发现设备");parent.appendChild(empty);}
  items.forEach(function(device){
    var row=document.createElement('div');row.className='bt-device';var name=document.createElement('strong');name.textContent=device.name||btL("未命名设备");row.appendChild(name);
    var detail=document.createElement('p');detail.className='bt-note';detail.textContent=(device.address||'-')+(device.rssi_dbm==null?'':device.rssi_dbm===-127?btL(" · RSSI 未知"):' · '+device.rssi_dbm+' dBm')+(device.paired?btL(" · 已绑定"):'');row.appendChild(detail);
    var actions=document.createElement('div');actions.className='bt-actions';
    function button(label,action){var node=document.createElement('button');node.type='button';node.className='btn btn-secondary';node.textContent=label;
      node.setAttribute('data-bt-online','');node.disabled=!btStatus||!btStatus.online||!btStatus.ready;node.onclick=async function(){
        if(action==='bt.bond.remove'){
          var title=btCopy('bt_forget_title','取消配对？','Forget this speaker?');
          var help=(device.name||device.address)+'\n'+btCopy('bt_forget_help','如已连接，请先断开音箱。下次连接时需要重新配对。','Disconnect the speaker first if connected. Pairing will be required next time.');
          var accepted=typeof window.confirmLocalChange==='function'?await window.confirmLocalChange({title:title,message:help,url:'',help:'',confirmKey:'bt_forget_confirm'}):confirm(title+'\n'+help);
          if(!accepted)return;
        }
        return btAction(action,{address:device.address});};actions.appendChild(node);}
    button(btL("连接 / 配对"),'bt.connect');if(type==='bonded')button(btL("删除绑定"),'bt.bond.remove');row.appendChild(actions);parent.appendChild(row);});}
var btDiagLabels={audio_mtu:"音频 MTU（字节）",codec:"协商协议",codec_preference:"协议偏好",encoder_bps:"编码码率（bps）",aac_target_bps:"AAC 目标（bps）",aac_peer_max_bps:"音箱 AAC 上限（bps）",aac_negotiated_bps:"AAC 协商值（bps）",negotiated_sample_rate:"协商采样率（Hz）",rssi_delta:"连接 RSSI 偏差",rssi_age_ms:"RSSI 年龄（ms）",input_overflows:"输入溢出次数",input_timeouts:"输入超时次数",dropped_packets:"应用丢包",oversize_packets:"超 MTU 包",payload_limit:"有效负载上限（字节）",max_encoded_bytes:"最大编码包（字节）",sent_packets:"已提交包数",queue_full:"队列满次数",stack_drops:"蓝牙栈丢弃",congested:"当前拥塞",congestion_events:"拥塞次数",heap_free:"可用内存（字节）",heap_min:"最低可用内存（字节）",heap_largest:"最大连续内存（字节）",psram_bytes:"PSRAM（字节）"};
Object.assign(btDiagLabels,{input_peak:"I2S 最近块峰值（0–32768）",pcm_peak:"编码前最近块峰值（0–32768）",nonzero_input_blocks:"I2S 非零块数",nonzero_pcm_blocks:"编码前非零块数",last_nonzero_input_age_ms:"距最近非零输入（ms）",last_nonzero_pcm_age_ms:"距最近非零编码输入（ms）",last_input_age_ms:"距最近完整输入块（ms）",first_rtp_timestamp:"本次首包 RTP 时间戳",last_rtp_timestamp:"最近包 RTP 时间戳"});
function btRenderDiagnostics(cache){var table=btEl('bt-diag-table');table.replaceChildren();
  var host=btStatus||{};btText('bt-diag-meta',(host.protocol||btL("协议未知"))+' · boot '+(host.boot||'-')+
    btL(" · I2S 格式")+(host.format_ok===true?btL("匹配"):host.format_ok===false?btL("不匹配"):btL("未知"))+
    btL(" · 输入重试 ")+(host.input_retries||0)+(host.configuring?btL(" · 正在配置发送板"):''));
  btText('bt-diag-age',(cache.refreshing?btL("正在刷新 · "):'')+btL("缓存 ")+btAge(cache.age_ms));var data=cache.data;
  function row(key,value){var tr=document.createElement('tr'),label=document.createElement('th'),cell=document.createElement('td');
    label.scope='row';label.textContent=btL(btDiagLabels[key]||key);cell.textContent=value==null?btL("未知"):typeof value==='object'?JSON.stringify(value):String(value);tr.append(label,cell);table.appendChild(tr);}
  if(data&&typeof data==='object')Object.keys(data).forEach(function(key){row(key,data[key]);});else row(btL("状态"),btL("等待发送板返回此组参数"));
  var hostUart=btEl('bt-diag-section').value==='uart'?host.host_uart:null;
  if(hostUart)Object.keys(hostUart).forEach(function(key){row('S3.'+key,hostUart[key]);});
  btEl('bt-diag-raw').textContent=JSON.stringify(hostUart?{sender:cache,host_uart:hostUart}:cache,null,2);}
async function btPollOperations(){
  for(var item of Array.from(btOperations.entries())){
    var id=item[0],pending=item[1];
    try{var operation=await btFetch('/api/bt/operation?id='+id);
      pending.warned=false;
      if(operation.state==='done'||operation.state==='failed'){
        btOperations.delete(id);
        if(operation.state==='done'){
          if(pending.setting==='codec')btSettingsDirty=false;else if(pending.setting)delete btToggleDirty[pending.setting];
          if(pending.control)btMarkSaved(pending.control);
          btMessage(pending.label+' · '+btL("完成"),'ok',pending.target);
        }else{
          console.warn('Bluetooth operation failed',operation.error||operation.result);
          btMessage(btCopy('bt_operation_failed','操作未完成，请重试。','The operation did not complete. Try again.'),'err',pending.target);
        }
        btLastDevices=0;
      }else if(Date.now()-pending.started>120000){btOperations.delete(id);btMessage(btCopy('bt_operation_timeout','操作结果未确认，请查看当前连接状态。','The result could not be confirmed. Check the connection status.'),'err',pending.target);}
    }catch(error){
      console.warn('Bluetooth operation result unavailable',error);
      if(error.http_status===404||Date.now()-pending.started>120000){btOperations.delete(id);btMessage(btCopy('bt_operation_timeout','操作结果未确认，请查看当前连接状态。','The result could not be confirmed. Check the connection status.'),'err',pending.target);}
      else if(!pending.warned){pending.warned=true;btMessage(btCopy('bt_operation_result_pending','暂时无法读取结果，正在重试…','Could not read the result. Retrying…'),'info',pending.target);}}}}
function btSchedulePoll(){clearTimeout(btPollTimer);btPollTimer=setTimeout(btPoll,document.hidden?5000:1000);}
function btRequestPoll(){clearTimeout(btPollTimer);if(btPolling){btPollAgain=true;return;}btPollTimer=setTimeout(btPoll,0);}
async function btPoll(){
  if(btPolling){btPollAgain=true;return;}btPolling=true;
  try{var status=await btFetch('/api/bt/status');btRenderStatus(status);
    if(status.enabled){
      if(!btLastDevices||Date.now()-btLastDevices>=((status.summary||{}).discovering?1000:5000)){
        btRenderDevices('discovered',await btFetch('/api/bt/devices?type=discovered'));
        btRenderDevices('bonded',await btFetch('/api/bt/devices?type=bonded'));btLastDevices=Date.now();}
      if(btEl('bt-diagnostics').open){var section=btEl('bt-diag-section').value;var cache=await btFetch('/api/bt/diagnostics?section='+encodeURIComponent(section));
        if(section===btEl('bt-diag-section').value)btRenderDiagnostics(cache);}
      await btPollOperations();}
  }catch(error){console.warn('Bluetooth status unavailable',error);btText('bt-notice',btCopy('bt_status_failed','无法读取蓝牙状态，正在重试…','Could not read Bluetooth status. Retrying…'));btEl('bt-notice').hidden=false;}
  finally{btPolling=false;if(btPollAgain){btPollAgain=false;btRequestPoll();}else btSchedulePoll();}}
window.initAnyPlayCube=function(){
  ['bt-auto-connect','bt-volume-sync','bt-keep-awake','bt-connection-save','bt-volume-sync-save','bt-keep-awake-save','bt-codec','bt-aac-bitrate','bt-save-codec'].forEach(function(id){var control=btEl(id);if(control)control.disabled=true;});
  document.querySelectorAll('[data-bt-online]').forEach(function(control){control.disabled=true;});
  document.addEventListener('visibilitychange',btRequestPoll);
  setInterval(btUpdateCountdown,250);
  loadAudioSync().then(function(){if(btEl('audio-calibrate'))pollAudioCalibration();});btRequestPoll();
};

window.onAnyPlayCubeLangChange=function(){
  if(btStatus)btRenderStatus(btStatus);
  Object.keys(btDeviceCache).forEach(function(type){btRenderDevices(type,btDeviceCache[type]);});
  btLastDevices=0;btRequestPoll();
};
