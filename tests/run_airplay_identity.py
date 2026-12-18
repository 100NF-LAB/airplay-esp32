"""Compile actual AirPlay identity, mDNS and plist code and decode plist output."""
import argparse
import plistlib
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_host import compiler_command, compiler_path, cjson_directory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', required=True)
    parser.add_argument('--cjson')
    args = parser.parse_args()
    cjson = cjson_directory(args.cjson)
    cache = ROOT / '.cache'
    cache.mkdir(exist_ok=True)
    includes = [ROOT / 'tests/airplay_identity_host', ROOT / 'tests/hostname_api_host',
                ROOT / 'tests/hostname_host', ROOT / 'tests/bt_uart_host',
                ROOT / 'main/services', ROOT / 'main/network', ROOT / 'main',
                ROOT / 'main/plist', ROOT / 'main/base64', ROOT / 'main/rtsp', cjson]
    with tempfile.TemporaryDirectory(prefix='airplay-identity-', dir=cache) as directory:
        directory = Path(directory)

        def run(name, defines=(), extra=(), runtime_args=()):
            binary = directory / (name + ('-'.join(defines).replace('=', '_')) + '.exe')
            command = [*compiler_command(args.cc), '-std=c11',
                       *['-D' + define for define in defines],
                       *['-I' + compiler_path(path) for path in includes],
                       compiler_path(ROOT / 'tests' / (name + '.c')),
                       *[compiler_path(path) for path in extra],
                       '-o', compiler_path(binary)]
            subprocess.run(command, check=True, cwd=ROOT)
            subprocess.run([str(binary), *runtime_args], check=True, cwd=ROOT)

        for product in ['CONFIG_PRODUCT_ANYPLAY_CUBE=1', 'CONFIG_PRODUCT_DSPBOX_PRO=1']:
            run('test_airplay_identity', [product], [cjson / 'cJSON.c'])
        run('test_airplay_mdns')
        run('test_airplay_mdns', ['CONFIG_AIRPLAY_FORCE_V1=1'])
        run('test_airplay_bplist', runtime_args=[str(directory)])
        run('test_airplay_xml', extra=[ROOT / 'main/plist/base64.c'], runtime_args=[str(directory)])
        expected = ['Living Room', '\u4e2d\u6587', '\U0001faab \u97f3\u7bb1', '\u26a0\ufe0f Room']
        for index, name in enumerate(expected):
            data = plistlib.loads((directory / f'info-{index}.plist').read_bytes())
            assert data['name'] == name, data
            assert data['model'] == 'Macmini9,1'
            assert data['features'] == 0x567800001234
            assert data['vv'] == 2
            assert len(data['pk']) == 32
            assert [item['type'] for item in data['audioLatencies']] == [96, 103]
        print('Python plistlib decoded ASCII, Chinese, emoji surrogate pairs and all /info fields')
        xml_names = ['Living Room', '\u4e2d\u6587', '\U0001faab \u97f3\u7bb1', '\u26a0\ufe0f A&B<Room>"\'']
        for index, name in enumerate(xml_names):
            data = plistlib.loads((directory / f'info-xml-{index}.plist').read_bytes())
            assert data['name'] == name and data['A&B<Key>"\''] == name
            assert data['model'] == 'Macmini9,1'
            assert data['signed&<>'] == -(1 << 63)
            assert data['unsigned&<>'] == (1 << 64) - 1
            assert data['true&<>'] is True and data['false&<>'] is False
            assert data['data&<>'] == bytes([0, 1, 127, 255])
            assert data['array&<>'] == [96, 103]
        print('Python plistlib decoded XML Chinese/emoji, A&B<Room>, escaped keys and scalar/data/array types')


if __name__ == '__main__':
    main()
