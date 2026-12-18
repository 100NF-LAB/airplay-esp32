#!/usr/bin/env python3
"""Compile and run portable production-code checks; requires a C compiler and cJSON.

Examples:
  python scripts/test_host.py                         # CC/IDF_PATH or PATH
  python scripts/test_host.py --cc /path/to/tcc --cjson /path/to/cJSON

Hardware peripherals and RTOS time are substituted by deterministic test stubs.
The checks do not validate physical audio playback or flash writes.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def compiler_command(value: str | None) -> list[str]:
    value = value or os.environ.get("CC")
    if value:
        # Keep a quoted/space-containing Windows executable as one argument.
        direct = value.strip('"')
        if Path(direct).is_file():
            return [direct]
        return shlex.split(value, posix=os.name != "nt")
    for candidate in ("cc", "gcc", "clang", "tcc"):
        found = shutil.which(candidate)
        if found:
            return [found]
    raise ValueError("No C compiler found; set CC or pass --cc /path/to/compiler")


def cjson_directory(value: str | None) -> Path:
    candidates = [Path(value)] if value else []
    if not value:
        if os.environ.get("IDF_PATH"):
            candidates.append(Path(os.environ["IDF_PATH"]) / "components/json/cJSON")
        candidates.append(ROOT / "managed_components/espressif__cjson/cJSON")
    for candidate in candidates:
        if (candidate / "cJSON.c").is_file() and (candidate / "cJSON.h").is_file():
            return candidate.resolve()
    raise ValueError("cJSON sources missing; set IDF_PATH or pass --cjson /path/to/cJSON")


def compiler_path(path: Path) -> str:
    # TinyCC's pragma-once cache distinguishes mixed slash/absolute spellings.
    # Use one relative spelling for every repository source and include root.
    try:
        return path.relative_to(ROOT).as_posix()
    except ValueError:
        return path.as_posix()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", help="C compiler executable or command; defaults to CC/PATH")
    parser.add_argument("--cjson", help="Directory containing cJSON.c and cJSON.h")
    args = parser.parse_args()
    try:
        compiler = compiler_command(args.cc)
        cjson = cjson_directory(args.cjson)
        destination = ROOT / "build-host-tests"
        destination.mkdir(exist_ok=True)
        common = [ROOT / "main", ROOT / "main/products", ROOT / "main/products/anyplay_cube",
                  ROOT / "main/products/dspbox_pro", ROOT / "main/services"]
        tests = [
            ("test_button_gesture", common, [], []),
            *(("test_cube_button", [ROOT / "tests/button_host", ROOT / "tests/hostname_api_host",
                                    ROOT / "tests/bt_uart_host", *common, cjson],
               [cjson / "cJSON.c"], ["-DCONFIG_PRODUCT_ANYPLAY_CUBE=1", f"-DCONFIG_CUBE_BUTTON_GPIO={pin}"])
              for pin in (0, 28)),
            ("test_logo_delay", common, [], []),
            ("test_cube_hardware", common, [], []),
            ("test_cube_factory_reset", [ROOT / "tests/button_host", ROOT / "tests/bt_uart_host", *common, cjson],
             [cjson / "cJSON.c"], []),
            ("test_software_eq_dsp", [ROOT / "main/audio"], [], []),
            ("test_software_eq_dsp_c5", [ROOT / "main/audio"], [], []),
            ("test_software_eq_service", [ROOT / "tests/software_eq_host", ROOT / "main/audio", cjson],
             [cjson / "cJSON.c"], []),
            ("test_usb_output_policy", [ROOT / "main/audio"], [], []),
            ("test_output_route", [ROOT / "tests/usb_output_host", ROOT / "tests/hostname_api_host",
                                   ROOT / "tests/bt_uart_host", ROOT / "main/audio", *common, cjson],
             [cjson / "cJSON.c"], []),
            ("test_usb_host_lifecycle", [ROOT / "tests/usb_lifecycle_host", ROOT / "tests/bt_uart_host",
                                         ROOT / "main/audio", cjson], [cjson / "cJSON.c"], []),
            ("test_time_night", [ROOT / "tests/time_night_host", ROOT / "tests/hostname_api_host",
                                  ROOT / "tests/bt_uart_host", *common, cjson], [cjson / "cJSON.c"], []),
            ("test_bt_output_policy", common, [], []),
            ("test_bt_uart", [ROOT / "tests/bt_uart_host", ROOT / "tests/hostname_api_host", *common, cjson],
             [ROOT / "main/products/anyplay_cube/uart_frame.c", cjson / "cJSON.c"], ["-DCONFIG_PRODUCT_ANYPLAY_CUBE=1"]),
            ("test_runtime_volume_protection", common, [], []),
            ("test_name_follow", [ROOT / "tests/name_follow_host", ROOT / "tests/hostname_api_host",
                                  ROOT / "tests/bt_uart_host", *common, ROOT / "main/network", cjson],
             [cjson / "cJSON.c"], []),
            ("test_rtsp_metadata", [ROOT / "main/rtsp", ROOT / "main/plist", ROOT / "main"], [], []),
            ("test_playback_events", [ROOT / "tests/bt_uart_host", ROOT / "main"], [], []),
            ("test_hostname", [ROOT / "tests/hostname_host", ROOT / "main/network"], [], []),
            ("test_hostname_api", [ROOT / "tests/hostname_api_host", ROOT / "tests/hostname_host",
                                   ROOT / "main/network", cjson], [cjson / "cJSON.c"], []),
            ("test_ota", [ROOT / "tests/ota_host", ROOT / "main/network", cjson],
             [cjson / "cJSON.c"],
             ["-DCONFIG_PRODUCT_ANYPLAY_CUBE=1"]),
        ]
        suffix = ".exe" if os.name == "nt" else ""
        for name, includes, extra_sources, defines in tests:
            source = ROOT / "tests" / f"{name}.c"
            if not source.is_file():
                raise ValueError(f"Required host test is missing: {source}")
            binary = destination / (name + suffix)
            command = compiler + ["-std=c11", *defines]
            for include in includes:
                command += ["-I", compiler_path(include)]
            command += [compiler_path(source), *(compiler_path(path) for path in extra_sources), "-o", compiler_path(binary)]
            if os.name != "nt":
                command.append("-lm")
            print(f"Building {name}", flush=True)
            subprocess.run(command, cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True)
        subprocess.run([sys.executable, str(ROOT / "tests/run_led_night.py"),
                        "--cc", args.cc or compiler[0]], cwd=ROOT, check=True)
        subprocess.run([sys.executable, str(ROOT / "tests/run_airplay_identity.py"),
                        "--cc", args.cc or compiler[0], "--cjson", str(cjson)],
                       cwd=ROOT, check=True)
        print(f"All {len(tests)} host test programs and LED runtime checks passed.")
        return 0
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Host checks failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
