"""Compile the actual LED API bodies with recording peripheral stubs."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_host import compiler_command

def extract_functions(text, names):
    functions = []
    for name in names:
        match = re.search(r'^(?:static )?\w+ ' + name + r'\([^)]*\) \{', text, re.M)
        if not match:
            raise ValueError('Function changed: ' + name)
        position, depth = match.end(), 1
        while depth:
            depth += (text[position] == '{') - (text[position] == '}')
            position += 1
        functions.append(text[match.start():position])
    return '\n'.join(functions)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', required=True)
    args = parser.parse_args()
    text = (ROOT / 'main/led.c').read_text(encoding='utf-8')
    functions = extract_functions(text, ('led_set_brightness', 'led_get_brightness', 'led_set_runtime_limit_percent',
                 'led_set_indicator_brightness', 'led_get_indicator_brightness', 'cube_indicator_brightness'))
    cache = ROOT / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='led-night-', dir=cache) as directory:
        directory = Path(directory)
        (directory / 'led_night_under_test.inc').write_text(functions, encoding='utf-8')
        binary = directory / 'led-night.exe'
        subprocess.run([*compiler_command(args.cc), '-I' + str(directory), str(ROOT / 'tests/test_led_night.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        rgb_start = text.index('#if CONFIG_LED_RGB_GPIO >= 0', text.index('// RGB LED (WS2812'))
        rgb_end = text.index('// RTSP Event Handler', rgb_start)
        rgb = text[rgb_start:rgb_end].replace('#include "led_strip.h"', '/* Peripheral API supplied by test stubs. */')
        (directory / 'led_rgb_under_test.inc').write_text(rgb, encoding='utf-8')
        (directory / 'led_toggle_under_test.inc').write_text(
            extract_functions(text, ('led_toggle_lights', 'led_lights_enabled', 'led_button_feedback')), encoding='utf-8')
        binary = directory / 'led-rgb.exe'
        subprocess.run([*compiler_command(args.cc), '-I' + str(directory),
                        str(ROOT / 'tests/test_cube_rgb.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        settings = extract_functions((ROOT / 'main/settings.c').read_text(encoding='utf-8'),
                                     ('settings_get_indicator_brightness', 'settings_set_indicator_brightness'))
        (directory / 'indicator_settings_under_test.inc').write_text(settings, encoding='utf-8')
        binary = directory / 'indicator-settings.exe'
        subprocess.run([*compiler_command(args.cc), '-I' + str(directory), '-I' + str(ROOT / 'tests/bt_uart_host'),
                        '-I' + str(ROOT / 'main'), str(ROOT / 'tests/test_indicator_settings.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

if __name__ == '__main__':
    main()
