"""Stateful EQ preview API for browser checks; no hardware or NVS access."""
from copy import deepcopy
import math
import secrets
import struct
import threading
import time

PRESETS = ("custom", "original", "bass", "treble", "vocal", "soft")
TYPES = ("peak", "low_shelf", "high_shelf", "high_pass", "low_pass")


def preset(name):
    value = {"preset": name, "mode": "standard", "bands": [
        {"enabled": i == 0, "type": "peak", "frequency_hz": 100,
         "q": 1, "gain_db": 0} for i in range(15)]}
    changes = {"bass": [("low_shelf", 100, .70710678, 4)],
               "treble": [("high_shelf", 4000, .70710678, 3)],
               "vocal": [("low_shelf", 150, .70710678, -2), ("peak", 2500, .8, 3)],
               "soft": [("low_shelf", 150, .70710678, 3), ("high_shelf", 6000, .70710678, -2)]}
    for i, (kind, hz, q, gain) in enumerate(changes.get(name, [])):
        value["bands"][i].update(enabled=True, type=kind, frequency_hz=hz, q=q, gain_db=gain)
    return value


def coefficients(band, rate):
    if not band["enabled"] or band["type"] not in TYPES[3:] and band["gain_db"] == 0:
        return [1, 0, 0, 0, 0]
    w = 2 * math.pi * band["frequency_hz"] / rate
    c, alpha, a = math.cos(w), math.sin(w)/(2*band["q"]), 10**(band["gain_db"]/40)
    beta = 2 * math.sqrt(a) * alpha
    kind = band["type"]
    if kind == "peak":
        n, d = [1+alpha*a, -2*c, 1-alpha*a], [1+alpha/a, -2*c, 1-alpha/a]
    elif kind == "low_shelf":
        n = [a*((a+1)-(a-1)*c+beta), 2*a*((a-1)-(a+1)*c), a*((a+1)-(a-1)*c-beta)]
        d = [(a+1)+(a-1)*c+beta, -2*((a-1)+(a+1)*c), (a+1)+(a-1)*c-beta]
    elif kind == "high_shelf":
        n = [a*((a+1)+(a-1)*c+beta), -2*a*((a-1)+(a+1)*c), a*((a+1)+(a-1)*c-beta)]
        d = [(a+1)-(a-1)*c+beta, 2*((a-1)-(a+1)*c), (a+1)-(a-1)*c-beta]
    else:
        n = [(1+c)/2, -(1+c), (1+c)/2] if kind == "high_pass" else [(1-c)/2, 1-c, (1-c)/2]
        d = [1+alpha, -2*c, 1-alpha]
    return [struct.unpack("f", struct.pack("f", x/d[0]))[0] for x in n+d[1:]]


def peak(c):
    n0, n1, n2 = (c[0]+c[1]+c[2])**2, -4*(c[1]*(c[0]+c[2])+4*c[0]*c[2]), 16*c[0]*c[2]
    d0, d1, d2 = (1+c[3]+c[4])**2, -4*(c[3]*(1+c[4])+4*c[4]), 16*c[4]
    a, b, d = n2*d1-n1*d2, 2*(n2*d0-n0*d2), n1*d0-n0*d1
    points = [0, 1]
    if abs(a) < 1e-24:
        if abs(b) > 1e-24:
            points.append(-d/b)
    elif b*b-4*a*d >= 0:
        q = -.5*(b+math.copysign(math.sqrt(b*b-4*a*d), b))
        points += [q/a, d/q if q else -b/(2*a)]
    result = 1
    for t in points:
        if 0 <= t <= 1:
            x = 1-2*t
            s = math.sqrt(max(0, 1-x*x))
            c2, s2 = 2*x*x-1, 2*s*x
            num = (c[0]+c[1]*x+c[2]*c2)**2+(c[1]*s+c[2]*s2)**2
            den = (1+c[3]*x+c[4]*c2)**2+(c[3]*s+c[4]*s2)**2
            result = max(result, num/den)
    return math.sqrt(result)


def valid(config):
    if not isinstance(config, dict) or set(config) != {"preset", "mode", "bands"}:
        return False
    if config["preset"] not in PRESETS or config["mode"] not in ("standard", "advanced"):
        return False
    if not isinstance(config["bands"], list) or len(config["bands"]) != 15:
        return False
    for band in config["bands"]:
        if not isinstance(band, dict) or set(band) != {"enabled", "type", "frequency_hz", "q", "gain_db"}:
            return False
        if type(band["enabled"]) is not bool or band["type"] not in TYPES:
            return False
        for key, low, high in (("frequency_hz", 20, 20000), ("q", .1, 10), ("gain_db", -12, 12)):
            if type(band[key]) not in (int, float) or not math.isfinite(band[key]) or not low <= band[key] <= high:
                return False
        if band["gain_db"] * 2 % 1 or band["type"] in TYPES[3:] and band["gain_db"] != 0:
            return False
    if config["preset"] != "custom":
        canonical = preset(config["preset"])["bands"]
        for a, b in zip(config["bands"], canonical):
            if any(abs(a[k]-b[k]) > .00001 if k == "q" else a[k] != b[k] for k in b):
                return False
    return True


class EQFixture:
    def __init__(self):
        self.lock = threading.RLock()
        self.saved = preset("original")
        self.active = deepcopy(self.saved)
        self.custom = deepcopy(self.saved["bands"])
        self.revision = self.sequence = 0
        self.generation = 1
        self.token = self.owner = None
        self.expiry = self.offset = 0
        self.save_error = self.storage_error = False
        self.rate = 44100

    def now(self):
        return time.monotonic()*1000+self.offset

    def configure(self, values):
        with self.lock:
            if values.get("reset"):
                # Keep this fixture object's lock stable for concurrent HTTP requests.
                fresh = EQFixture()
                self.__dict__.update({k: v for k, v in fresh.__dict__.items() if k != "lock"})
            self.offset += values.get("advance_ms", 0)
            for key in ("save_error", "storage_error", "rate"):
                if key in values:
                    setattr(self, key, values[key])

    def expire(self):
        if self.token and self.now() >= self.expiry:
            self.cancel()

    def cancel(self):
        self.token = self.owner = None
        self.expiry = self.sequence = 0
        self.active = deepcopy(self.saved)
        self.generation += 1

    def status(self):
        self.expire()
        c = [coefficients(b, self.rate) for b in self.active["bands"]]
        return {"success": True, "schema": 1, "revision": self.revision,
                "config": deepcopy(self.active), "saved": deepcopy(self.saved),
                "custom_bands": deepcopy(self.custom), "sample_rate": self.rate,
                "coefficients": c, "headroom_db": -sum(20*math.log10(peak(x)) for x in c),
                "preview": {"active": bool(self.token), "remaining_ms": max(0, int(self.expiry-self.now())),
                            "sequence": self.sequence, "client_id": self.owner or ""},
                "generation": self.generation, "applied_generation": self.generation,
                "storage_error": self.storage_error, "limited_frames": 0, "invalid_samples": 0}

    def get(self):
        with self.lock:
            return 200, {**self.status(), "presets": [preset(name) for name in PRESETS[1:]]}

    def post(self, body):
        with self.lock:
            self.expire()
            action = body.get("action")
            err = lambda code: (code, {"success": False, "error": "conflict" if code == 409 else "storage_unavailable" if code == 500 else "invalid_config"})
            if action == "acquire":
                client = body.get("client_id", "")
                if set(body) != {"action", "client_id", "base_revision"} or not isinstance(client, str) or not 16 <= len(client) <= 64 or not all(x.isascii() and (x.isalnum() or x == "-") for x in client):
                    return err(400)
                if self.storage_error:
                    return err(500)
                if body["base_revision"] != self.revision or self.owner and client != self.owner:
                    return err(409)
                self.owner = client
                self.token = self.token or secrets.token_hex(8)
                self.expiry = self.now()+30000
                return 200, {**self.status(), "token": self.token}
            if not self.token or body.get("token") != self.token:
                return err(409)
            if action in ("heartbeat", "cancel") and set(body) == {"action", "token"}:
                if action == "cancel":
                    self.cancel()
                else:
                    self.expiry = self.now()+30000
                return 200, self.status()
            if action not in ("preview", "save") or set(body) != {"action", "token", "sequence", "config"} or not valid(body.get("config")):
                return err(400)
            seq = body["sequence"]
            if type(seq) is not int or not 0 <= seq <= 4294967295:
                return err(400)
            if seq <= self.sequence:
                return err(409)
            if action == "save":
                if self.save_error:
                    self.cancel()
                    return err(500)
                self.saved = deepcopy(body["config"])
                if self.saved["preset"] == "custom":
                    self.custom = deepcopy(self.saved["bands"])
                self.revision += 1
                self.cancel()
            else:
                self.active = deepcopy(body["config"])
                self.sequence = seq
                self.expiry = self.now()+30000
                self.generation += 1
            return 200, self.status()
