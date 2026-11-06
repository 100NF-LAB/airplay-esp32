"""Local browser preview with simulated APIs; never connects to ESP hardware.

python tests/webui_preview.py --product anyplay-cube --port 8765
python tests/webui_preview.py --product dspbox-pro --port 8766
"""
import argparse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
import time
from datetime import datetime
from zoneinfo import TZPATH, ZoneInfo, ZoneInfoNotFoundError, reset_tzpath
from eq_preview_fixture import EQFixture
from urllib.parse import urlparse

ROOT = Path(__file__).resolve().parents[1]
# Windows has no system tzdb. Browser QA may cache the hash-verified wheel
# from scripts/generate_timezones.py here, or install Python's tzdata package.
CACHED_TZ = ROOT / ".cache/browser-qa/python/tzdata/zoneinfo"
if CACHED_TZ.is_dir():
    reset_tzpath([str(CACHED_TZ), *TZPATH])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--product", choices=("anyplay-cube", "dspbox-pro", "generic"), required=True)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--usb-host", action="store_true", help="Preview the opt-in Cube USB Host build")
    args = parser.parse_args()
    anyplay, dsp = args.product == "anyplay-cube", args.product == "dspbox-pro"
    usb_host = anyplay and args.usb_host
    eq = EQFixture()
    version_path = ROOT / "products" / args.product / "version.txt"
    version = version_path.read_text().strip() if version_path.exists() else "0.0.0"
    upstream = (ROOT / "version.txt").read_text().strip()
    display = "ANYPLAY Cube" if anyplay else "DSPBOX Pro" if dsp else "AirPlay Receiver"
    metadata = {
        "product_id": args.product, "device_model": display.replace(" ", "_"),
        "device_model_disp": display, "firmware_version": version,
        "airplay_version": upstream, "webui_schema": 3,
        "capabilities": {"bt_transmitter": anyplay, "audio_sync": anyplay, "name_follow": anyplay,
                         "airplay_identity": anyplay or dsp, "button": anyplay,
                         "bp1048": dsp, "display": dsp, "volume_protection": dsp,
                         "datetime": anyplay or dsp, "night_mode": anyplay or dsp,
                         "software_eq": anyplay, "usb_host": usb_host},
    }
    manifest = {"product_id": args.product, "product_version": version,
                "upstream_version": upstream, "webui_schema": 3}
    bt_settings = {"codec": "sbc", "aac_bitrate": 256000, "volume_sync": True,
                   "auto_connect": True, "keep_awake": False, "last_peer": "AA:BB:CC:00:11:22"}
    airplay_models = {"homepod": "AudioAccessory1,1", "homepod_mini": "AudioAccessory5,1",
                      "homepod_2": "AudioAccessory6,1", "apple_tv": "AppleTV14,1",
                      "airport_express": "AirPort10,115", "mac_mini": "Macmini9,1",
                      "imac": "iMac21,1", "macbook_pro": "MacBookPro18,1", "speaker": "ShairportSync"}
    default_hostname = args.product + "-0001"
    state = {"device_name": display + " Preview", "language": "zh",
             "configured_hostname": default_hostname, "active_hostname": default_hostname,
             "mdns_available": True, "hostname_conflict": False,
             "hostname_error": False, "wifi_ssid": "Preview WiFi", "manifest": {},
             "name_follow": False, "name_follow_error": False,
             "airplay_icon": "homepod_mini", "airplay_error": False,
             "button_error": False, "button": {"single_click":"mute_toggle", "double_click":"lights_toggle", "long_press":"bt_reconnect"},
             "disconnected_warning": True, "battery_warning": True, "battery_warning_level": "warning",
             "battery": {"conn_id": 1, "supported": True, "state": "normal", "updated_ms": "10000"},
             "speaker_connected": True, "speaker_name": "Kitchen Speaker",
             "timezone": None, "timezone_source": "unset", "time_trusted": True,
             "network_connected": True, "time_error": False, "night_error": False,
             "night": {"enabled": False, "start": "22:00", "end": "07:00", "volume_limit": 60, "led_limit": 20},
             "night_active": False, "output_error": False,
             "output": {"auto_usb": True, "active_output": "bluetooth", "transitioning": False,
                        "usb": {"connected": False, "compatible": False, "name": "", "rate": 0, "error": None}}}
    values_by_route = {
        "/api/led/brightness": {"brightness": 255, "indicator_brightness": 38},
        "/api/audio/channel": {"mode": 0, "locked": dsp},
        "/api/audio/sync": {"offset_ms": -200, "min_ms": -1000, "max_ms": 1000},
        "/api/audio/calibration": {"state": "idle", "active": False, "error": ""},
        "/api/audio/volume_protection": {"percent": 70},
        "/api/display/sleep": {"standby": 60, "playing": -1},
        "/api/display/title_mode": {"mode": "model"},
        "/api/bt/media_display": {"enabled": True},
        "/api/audio/dual": {"devices": 1, "mode": 0, "biamp": False},
        # Only the generic template fixture exposes an EQ backend.
        "/api/eq": {"bands": 15, "gains": [0] * 15},
        "/api/audio/sub": {"available": False},
        "/api/audio/biamp": {"available": False},
    }

    def network_access():
        return {"default_hostname": default_hostname,
                "configured_hostname": state["configured_hostname"],
                "active_hostname": state["active_hostname"],
                "restart_required": state["configured_hostname"] != state.get("boot_hostname", default_hostname),
                "mdns_available": state["mdns_available"],
                "hostname_conflict": state["hostname_conflict"]}

    def name_follow_status():
        speaker = state["speaker_name"] if state["speaker_connected"] else None
        if anyplay and state["name_follow"] and speaker and not state["name_follow_error"]:
            state["device_name"] = speaker
        return {"success": True, "enabled": state["name_follow"], "name": state["device_name"],
                "speaker_name": speaker, "connected": state["speaker_connected"],
                "synced": bool(speaker and state["device_name"] == speaker),
                "advertised": True, "restart_required": False,
                "sync_error": state["name_follow_error"]}

    def airplay_status():
        name_follow_status()
        prefix = ""
        battery = state["battery"]
        if anyplay:
            if not state["speaker_connected"] and state["disconnected_warning"]:
                prefix = "⚠️ "
            elif state["speaker_connected"] and state["battery_warning"] and battery["supported"]:
                low = battery["state"] == "critical" or (battery["state"] == "warning" and state["battery_warning_level"] == "warning")
                if low:
                    prefix = "🪫 "
        name = prefix + state["device_name"]
        while len(name.encode("utf-8")) > 50:
            name = name[:-1]
        result = {"success": True, "icon": state["airplay_icon"], "model": airplay_models[state["airplay_icon"]],
                  "name": name, "advertised": True}
        if anyplay:
            result.update({key: state[key] for key in ("disconnected_warning", "battery_warning", "battery_warning_level")})
        return result

    def time_status():
        try:
            zone = ZoneInfo(state["timezone"] or "UTC")
        except ZoneInfoNotFoundError:
            zone = None
        return {"timezone": state["timezone"], "timezone_source": state["timezone_source"],
                "local_time": datetime.now(zone).strftime("%Y-%m-%d %H:%M:%S") if state["time_trusted"] and zone else None,
                "trusted": state["time_trusted"], "unix_time": int(time.time()) if state["time_trusted"] else None,
                "network_connected": state["network_connected"], "syncing": False,
                "last_sync": int(time.time())-30 if state["time_trusted"] else None,
                "last_error": None, "tzdb_version": "preview", "ntp_servers": ["ntp.aliyun.com", "time.cloudflare.com", "pool.ntp.org"]}

    def night_status():
        active = state["night"]["enabled"] and state["time_trusted"] and state["night_active"]
        return {**state["night"], "active": active,
                "waiting_for_time": state["night"]["enabled"] and not state["time_trusted"],
                "effective_volume_limit": state["night"]["volume_limit"] if active else 100,
                "effective_led_limit": state["night"]["led_limit"] if active else 100}

    class Handler(SimpleHTTPRequestHandler):
        def __init__(self, *handler_args, **kwargs):
            super().__init__(*handler_args, directory=str(ROOT / "data" / "www"), **kwargs)

        def send_body(self, body, content_type="application/json", status=200):
            payload = body.encode() if isinstance(body, str) else json.dumps(body).encode()
            self.send_response(status)
            self.send_header("Content-Type", content_type + "; charset=utf-8")
            self.send_header("Content-Length", str(len(payload)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                self.wfile.write(payload)
            except (BrokenPipeError, ConnectionResetError):
                pass  # Browser navigation may cancel an in-flight polling request.

        def unavailable(self, route):
            if route == "/api/audio/output" and not usb_host:
                self.send_body({"success": False, "error": "USB Host is disabled in this build"}, status=404)
                return True
            anyplay_only = ("/api/bt/status", "/api/bt/devices", "/api/bt/diagnostics",
                            "/api/bt/action", "/api/bt/settings", "/api/bt/operation", "/api/audio/sync", "/api/device/name-follow", "/api/audio/eq", "/api/audio/output")
            dsp_only = ("/api/display/", "/api/bt/media_display", "/api/audio/volume_protection")
            if args.product == "dspbox-pro" and route in ("/eq", "/eq.html", "/software-eq.html", "/software-eq.js", "/software-eq.css") or args.product != "generic" and route in ("/api/eq", "/api/audio/sub", "/api/audio/biamp"):
                self.send_body({"success": False, "error": "Unavailable on this product"}, status=404)
                return True
            if (not anyplay and route.startswith(anyplay_only)) or (not dsp and route.startswith(dsp_only)):
                self.send_body({"success": False, "error": "Unavailable on this product"}, status=404)
                return True
            if args.product == "generic" and route.startswith(("/api/system/time", "/api/device/night-mode", "/api/device/airplay")):
                self.send_body({"success": False}, status=404)
                return True
            return False

        def do_GET(self):
            parsed = urlparse(self.path)
            route = parsed.path
            if route == "/__test__/state":
                self.send_body({**state, "network_access": network_access()})
                return
            if route == "/brand.js":
                self.send_body("window.PRODUCT=" + json.dumps(metadata) + ";" +
                    "window.PRODUCT_ID=PRODUCT.product_id;window.DEVICE_MODEL=PRODUCT.device_model;"
                    "window.DEVICE_MODEL_DISP=PRODUCT.device_model_disp;"
                    "window.FIRMWARE_VERSION=PRODUCT.firmware_version;"
                    "window.UPSTREAM_VERSION=PRODUCT.airplay_version;"
                    "window.WEBUI_SCHEMA=PRODUCT.webui_schema;"
                    "window.PRODUCT_CAPABILITIES=PRODUCT.capabilities;", "application/javascript")
                return
            if route == "/product-manifest.json":
                self.send_body({**manifest, **state["manifest"]})
                return
            if route == "/api/system/info":
                name_follow_status()
                self.send_body({"success": True, "info": {**metadata,
                    "device_name": state["device_name"], "free_heap": 123456,
                    "uptime_s": 3661, "reset_reason": "poweron",
                    "wifi_connected": True, "eth_connected": False,
                    "wifi_ssid": state["wifi_ssid"], "wifi_rssi": -50, "wifi_channel": 6,
                    "wifi_phy": "802.11n", "ip": "192.0.2.10", "mac": "02:00:00:00:00:01",
                    "wifi_bssid": "02:00:00:00:00:02", "dual_supported": False,
                    "eq_supported": args.product in ("generic", "anyplay-cube"), "sub_supported": False,
                    "network_access": network_access()}})
                return
            if self.unavailable(route):
                return
            if route == "/api/system/time/zones":
                self.send_body({"success": True, "version": "preview", "zones": ["UTC", "Asia/Shanghai", "Asia/Tokyo", "Europe/Berlin", "America/New_York"]})
                return
            if route == "/api/system/time":
                self.send_body({"success": True, "time": time_status()})
                return
            if route == "/api/device/night-mode":
                self.send_body({"success": True, "night": night_status()})
                return
            if route == "/api/audio/output":
                self.send_body({"success": True, "output": state["output"]})
                return
            if route == "/api/audio/eq":
                code, payload = eq.get()
                self.send_body(payload, status=code)
                return
            if route == "/api/device/name-follow":
                self.send_body(name_follow_status())
                return
            if route == "/api/device/button":
                self.send_body({"success": not state["button_error"], **state["button"]}, status=500 if state["button_error"] else 200)
                return
            if route == "/api/device/airplay":
                if state["airplay_error"]:
                    self.send_body({"success": False}, status=500)
                    return
                self.send_body(airplay_status())
                return
            if route == "/api/system/restart":
                state["active_hostname"] = state["configured_hostname"]
                state["boot_hostname"] = state["configured_hostname"]
                state["hostname_conflict"] = False
                self.send_body("Preview restart completed", "text/plain")
                return
            if route == "/api/bt/status":
                self.send_body({"enabled": True, "online": True, "ready": True, "boot": "preview",
                    "protocol": "A2DP-UART/1.2", "cache_age_ms": 25, "format_ok": True,
                    "summary": {"bt_state": "connected" if state["speaker_connected"] else "disconnected", "conn_id": 1, "stream_state": "running", "codec": "sbc",
                                "peer": "AA:BB:CC:00:11:22"},
                    "link": {"audio_mtu": 869, "encoder_bps": 325000, "negotiated_sample_rate": 44100},
                    "settings": bt_settings, "target_volume": 64, "airplay_db": -15,
                    "battery": state["battery"],
                    "volume": {"value": 64, "age_ms": 20}, "volume_mode": "physical",
                    "volume_reason": "speaker_absolute_volume",
                    "playback_progress": {"supported": True, "position_ms": 42000,
                        "duration_ms": 180000, "cache_age_ms": 30,
                        "transmitter": {"position_ms": 41900, "duration_ms": 180000}}})
                return
            if route == "/api/bt/devices":
                self.send_body({"age_ms": 40, "items": [{"address": "AA:BB:CC:00:11:22",
                    "name": "Preview speaker", "paired": True, "rssi_dbm": -48}]})
                return
            if route == "/api/bt/diagnostics":
                self.send_body({"age_ms": 20, "data": {"audio_mtu": 869,
                    "encoder_bps": 325000, "input_overflows": 0, "sent_packets": 42}})
                return
            if route == "/api/system/language":
                self.send_body({"success": True, "lang": state["language"]})
                return
            if route in values_by_route:
                self.send_body({"success": True, **values_by_route[route]})
                return
            if route == "/api/bt/operation":
                self.send_body({"success": True, "state": "done"})
                return
            if route == "/api/wifi/scan":
                self.send_body({"success": True, "scanning": False,
                                "networks": [{"ssid": state["wifi_ssid"], "rssi": -50}]})
                return
            if route == "/api/speedtest/ping":
                self.send_body({"success": True})
                return
            if route.startswith("/api/"):
                self.send_body({"success": False, "error": "Unknown preview API"}, status=404)
                return
            if route in ("/eq", "/logs", "/speedtest"):
                self.path = "/software-eq.html" if route == "/eq" and anyplay else route + ".html"
            super().do_GET()

        def do_POST(self):
            route = urlparse(self.path).path
            length = int(self.headers.get("Content-Length", "0"))
            body = self.rfile.read(length)
            if route == "/api/ota/update":
                self.send_body("Preview only; firmware is never flashed", "text/plain", 400)
                return
            try:
                values = json.loads(body or "{}")
            except (UnicodeDecodeError, json.JSONDecodeError):
                self.send_body({"error": "Invalid JSON"}, status=400)
                return
            if not isinstance(values, dict):
                self.send_body({"success": False, "error": "Invalid JSON object"}, status=400)
                return
            if route == "/__test__/state":
                state.update(values)
                name_follow_status()
                self.send_body({"success": True})
                return
            if route == "/__test__/eq":
                eq.configure(values)
                self.send_body({"success": True})
                return
            if self.unavailable(route):
                return
            if route == "/api/audio/eq":
                code, payload = eq.post(values)
                self.send_body(payload, status=code)
                return
            if route in ("/api/system/time", "/api/system/time/sync"):
                if state["time_error"]:
                    self.send_body({"success": False}, status=500)
                    return
                if route.endswith("/sync"):
                    state["time_trusted"] = True
                elif not values.get("only_if_unset") or state["timezone"] is None:
                    state["timezone"] = values.get("timezone")
                    state["timezone_source"] = "browser" if values.get("only_if_unset") else "manual"
                self.send_body({"success": True, "time": time_status()})
                return
            if route == "/api/device/night-mode":
                if state["night_error"]:
                    self.send_body({"success": False}, status=500)
                    return
                state["night"].update(values)
                self.send_body({"success": True, "night": night_status()})
                return
            if route == "/api/audio/output":
                if state["output_error"]:
                    self.send_body({"success": False}, status=500)
                    return
                state["output"].update(values)
                self.send_body({"success": True, "output": state["output"]})
                return
            if route == "/api/device/name-follow":
                if set(values) != {"enabled"} or not isinstance(values["enabled"], bool):
                    self.send_body({"success": False, "error": "Invalid setting"}, status=400)
                    return
                if state["name_follow_error"]:
                    self.send_body({"success": False, "error": "NVS write failed"}, status=500)
                    return
                state["name_follow"] = values["enabled"]
                self.send_body(name_follow_status())
                return
            if route == "/api/device/button":
                valid = values and set(values) <= set(state["button"]) and all(value in ['none', 'mute_toggle', 'play_pause', 'next_track', 'prev_track', 'volume_up', 'volume_down', 'lights_toggle', 'bt_reconnect', 'bt_disconnect', 'keep_awake_toggle', 'restart'] for value in values.values())
                if not valid or state["button_error"]:
                    self.send_body({"success":False}, status=500 if state["button_error"] else 400)
                    return
                state["button"].update(values)
                self.send_body({"success":True, **state["button"]})
                return
            if route == "/api/device/airplay":
                allowed = {"icon"}
                if anyplay:
                    allowed.update(("disconnected_warning", "battery_warning", "battery_warning_level"))
                if not values or not set(values) <= allowed or ("icon" in values and values["icon"] not in airplay_models) or any(key in values and not isinstance(values[key], bool) for key in ("disconnected_warning", "battery_warning")) or ("battery_warning_level" in values and values["battery_warning_level"] not in ("warning", "critical")):
                    self.send_body({"success": False}, status=400)
                    return
                if state["airplay_error"]:
                    self.send_body({"success": False}, status=500)
                    return
                for key, value in values.items():
                    state["airplay_icon" if key == "icon" else key] = value
                self.send_body(airplay_status())
                return
            if route == "/api/device/hostname":
                name = values.get("hostname")
                reset = values.get("reset") is True
                valid = isinstance(name, str) and re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,29}[A-Za-z0-9])?", name)
                if (reset and "hostname" in values) or (not reset and (not valid or "reset" in values)):
                    self.send_body({"success": False, "error": "Invalid hostname"}, status=400)
                    return
                if state["hostname_error"]:
                    self.send_body({"success": False, "error": "NVS write failed"}, status=500)
                    return
                state["configured_hostname"] = default_hostname if reset else name.lower()
                self.send_body({"success": True, "network_access": network_access()})
                return
            if route == "/api/device/name":
                if state["name_follow"]:
                    self.send_body({"success": False, "error": "Name follows speaker"}, status=409)
                    return
                state["device_name"] = values["name"]
            elif route == "/api/system/language":
                state["language"] = values["lang"]
            elif route in values_by_route:
                values_by_route[route].update(values)
            elif route == "/api/wifi/config":
                state["wifi_ssid"] = values.get("ssid", state["wifi_ssid"])
            elif route in ("/api/bt/action", "/api/bt/settings"):
                if route == "/api/bt/settings":
                    bt_settings.update(values)
                self.send_body({"success": True, "operation_id": 1}, status=202)
                return
            else:
                self.send_body({"success": False, "error": "Unknown preview API"}, status=404)
                return
            self.send_body({"success": True, **values})

    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"{display} mock UI: http://127.0.0.1:{args.port} (Ctrl+C to stop)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
