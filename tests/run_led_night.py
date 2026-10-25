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

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', required=True)
    args = parser.parse_args()
    text = (ROOT / 'main/led.c').read_text(encoding='utf-8')
    functions = []
    for name in ('led_set_brightness', 'led_get_brightness', 'led_set_runtime_limit_percent'):
        match = re.search(r'^\w+ ' + name + r'\([^)]*\) \{', text, re.M)
        if not match:
            raise ValueError('LED function changed: ' + name)
        start = match.start()
        position = match.end()
        depth = 1
        while depth:
            depth += (text[position] == '{') - (text[position] == '}')
            position += 1
        functions.append(text[start:position])
    cache = ROOT / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='led-night-', dir=cache) as directory:
        directory = Path(directory)
        (directory / 'led_night_under_test.inc').write_text('\n'.join(functions), encoding='utf-8')
        binary = directory / 'led-night.exe'
        subprocess.run([*compiler_command(args.cc), '-I' + str(directory), str(ROOT / 'tests/test_led_night.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

if __name__ == '__main__':
    main()
