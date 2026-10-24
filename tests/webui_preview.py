"""Local browser preview with simulated APIs; never connects to ESP hardware.

python tests/webui_preview.py --product anyplay-cube --port 8765
python tests/webui_preview.py --product dspbox-pro --port 8766
"""
import argparse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
from urllib.parse import urlparse

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--product", choices=("anyplay-cube", "dspbox-pro", "generic"), required=True)
    parser.add_argument("--port", type=int, default=8765)
    args = parser.parse_args()
    anyplay, dsp = args.product == "anyplay-cube", args.product == "dspbox-pro"
    version_path = ROOT / "products" / args.product / "version.txt"
    version = version_path.read_text().strip() if version_path.exists() else "0.0.0"
    upstream = (ROOT / "version.txt").read_text().strip()
    display = "ANYPLAY Cube" if anyplay else "DSPBOX Pro" if dsp else "AirPlay Receiver"
    metadata = {
        "product_id": args.product, "device_model": display.replace(" ", "_"),
        "device_model_disp": display, "firmware_version": version,
        "airplay_version": upstream, "webui_schema": 1,
        "capabilities": {"bt_transmitter": anyplay, "audio_sync": anyplay,
                         "bp1048": dsp, "display": dsp, "volume_protection": dsp},
    }
    manifest = {"product_id": args.product, "product_version": version,
                "upstream_version": upstream, "webui_schema": 1}
    bt_settings = {"codec": "sbc", "aac_bitrate": 256000, "volume_sync": True,
                   "auto_connect": True, "last_peer": "AA:BB:CC:00:11:22"}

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
            self.wfile.write(payload)

        def do_GET(self):
            parsed = urlparse(self.path)
            route = parsed.path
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
                self.send_body(manifest)
                return
            if route == "/api/system/info":
                self.send_body({"success": True, "info": {**metadata,
                    "device_name": display + " Preview", "free_heap": 123456,
                    "uptime_s": 3661, "reset_reason": "poweron",
                    "wifi_connected": True, "eth_connected": False,
                    "wifi_ssid": "Preview WiFi", "wifi_rssi": -50, "wifi_channel": 6,
                    "wifi_phy": "802.11n", "ip": "192.0.2.10", "mac": "02:00:00:00:00:01",
                    "wifi_bssid": "02:00:00:00:00:02", "dual_supported": False}})
                return
            if not anyplay and route.startswith(("/api/bt/status", "/api/bt/devices", "/api/audio/sync")):
                self.send_body({"error": "Unavailable on this product"}, status=404)
                return
            if not dsp and route.startswith(("/api/display/", "/api/bt/media_display", "/api/audio/volume_protection")):
                self.send_body({"error": "Unavailable on this product"}, status=404)
                return
            if route == "/api/bt/status":
                self.send_body({"enabled": True, "online": True, "ready": True, "boot": "preview",
                    "protocol": "A2DP-UART/1.2", "cache_age_ms": 25, "format_ok": True,
                    "summary": {"bt_state": "connected", "stream_state": "running", "codec": "sbc",
                                "peer": "AA:BB:CC:00:11:22"},
                    "link": {"audio_mtu": 869, "encoder_bps": 325000, "negotiated_sample_rate": 44100},
                    "settings": bt_settings, "target_volume": 64, "airplay_db": -15,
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
            if route.startswith("/api/"):
                data = {"success": True}
                data.update({
                    "/api/system/language": {"lang": "zh"},
                    "/api/led/brightness": {"brightness": 128},
                    "/api/audio/channel": {"mode": 0, "locked": dsp},
                    "/api/audio/sync": {"offset_ms": -200, "min_ms": -1000, "max_ms": 1000},
                    "/api/audio/volume_protection": {"percent": 70},
                    "/api/display/sleep": {"standby": 60, "playing": -1},
                    "/api/display/title_mode": {"mode": "model"},
                    "/api/bt/media_display": {"enabled": True},
                    "/api/bt/operation": {"state": "done"},
                    "/api/wifi/scan": {"scanning": False, "networks": [
                        {"ssid": "Preview WiFi", "rssi": -50}]},
                }.get(route, {}))
                self.send_body(data)
                return
            if route in ("/eq", "/logs", "/speedtest"):
                self.path = route + ".html"
            super().do_GET()

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            body = self.rfile.read(length)
            if self.path == "/api/ota/update":
                self.send_body("Preview only; firmware is never flashed", "text/plain", 400)
                return
            try:
                values = json.loads(body or "{}")
            except (UnicodeDecodeError, json.JSONDecodeError):
                self.send_body({"error": "Invalid JSON"}, status=400)
                return
            asynchronous = self.path in ("/api/bt/action", "/api/bt/settings")
            self.send_body({"success": True, **values, **({"operation_id": 1} if asynchronous else {})},
                           status=202 if asynchronous else 200)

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
