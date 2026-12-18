#!/usr/bin/env python3
"""Interactive or one-command product build/flash. ESP-IDF 5.5.5 (S3) or 6.1 (C5)."""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys

import product

ROOT = Path(__file__).resolve().parents[1]
ACTIONS = {"build": "仅编译", "build-flash": "编译后刷机", "flash": "仅刷入已有构建"}
BAUD = 460800


@dataclass
class Toolchain:
    python: Path
    idf_path: Path
    tools_path: Path
    env: dict[str, str]


def invoke(command, env, *, capture=False):
    return subprocess.run([str(v) for v in command], cwd=ROOT, env=env, check=True,
                          stdout=subprocess.PIPE if capture else None,
                          text=True, encoding="utf-8", errors="replace").stdout


def idf_version(path):
    try:
        text = (path / "tools/cmake/version.cmake").read_text(encoding="utf-8")
        return ".".join(re.search(rf"set\(IDF_VERSION_{part}\s+(\d+)\)", text).group(1)
                        for part in ("MAJOR", "MINOR", "PATCH"))
    except (OSError, AttributeError):
        return None


def find_idf(explicit, chip="esp32s3", registered=()):
    expected = product.CHIPS[chip].idf_version
    if explicit:
        path = explicit.expanduser().resolve()
        if idf_version(path) != expected:
            raise ValueError(f"--idf-path 必须指向 ESP-IDF {expected}：{path}")
        return path
    tag = "v" + expected.removesuffix(".0")
    candidates = [os.environ.get("IDF_PATH"), *registered, f"C:/esp/{tag}/esp-idf",
                  f"C:/Espressif/frameworks/esp-idf-{tag}",
                  Path.home() / f"esp/{tag}/esp-idf", Path.home() / "esp/esp-idf"]
    for candidate in candidates:
        if candidate and idf_version(Path(candidate)) == expected:
            return Path(candidate).resolve()
    raise ValueError(f"找不到 ESP-IDF {expected}。请安装后使用 --idf-path 指定目录，或先运行其 export 脚本。")


def eim_installations(tools_path):
    # EIM stores its registry beside the downloaded tools, unlike idf_tools.py.
    for registry in (tools_path / "eim_idf.json", tools_path / "tools/eim_idf.json"):
        if registry.is_file():
            data = json.loads(registry.read_text(encoding="utf-8-sig"))
            return {Path(row["path"]).resolve(): row for row in data["idfInstalled"]}
    return {}


def prepare_toolchain(args):
    """Export IDF as data, never evaluate generated shell commands or install tools."""
    default_tools = Path("C:/Espressif") if os.name == "nt" and Path("C:/Espressif").is_dir() else Path.home() / ".espressif"
    tools_path = Path(args.idf_tools_path or os.environ.get("IDF_TOOLS_PATH") or default_tools).expanduser().resolve()
    installations = eim_installations(tools_path) if args.chip == "esp32c5" else {}
    idf = find_idf(args.idf_path, args.chip, installations)
    series = product.CHIPS[args.chip].idf_version.rsplit(".", 1)[0]
    suffix = Path("Scripts/python.exe") if os.name == "nt" else Path("bin/python")
    if idf in installations:
        row = installations[idf]
        tools_path = Path(row["idfToolsPath"]).resolve()
        python = Path(row["python"]).absolute()
        environment = python.parent.parent
    else:
        if not args.idf_tools_path and tools_path.name == "tools" and (tools_path.parent / "python_env").is_dir():
            tools_path = tools_path.parent
        candidates = sorted((tools_path / "python_env").glob(f"idf{series}_py*_env"), reverse=True)
        current_env = os.environ.get("IDF_PYTHON_ENV_PATH")
        if current_env and Path(current_env).name.startswith(f"idf{series}_py"):
            candidates.insert(0, Path(current_env))
        matching = tools_path / "python_env" / f"idf{series}_py{sys.version_info.major}.{sys.version_info.minor}_env"
        candidates.insert(0, matching)
        environment = next((p for p in candidates if (p / suffix).is_file()), matching)
        python = environment / suffix
    if not python.is_file():
        raise ValueError(f"{tools_path} 下缺少 IDF {series} Python 环境，请先运行 ESP-IDF 安装程序。")
    env = dict(os.environ, IDF_PATH=str(idf), IDF_TOOLS_PATH=str(tools_path),
               IDF_PYTHON_ENV_PATH=str(environment), PYTHONUTF8="1")
    # A caller may have activated the other chip's IDF environment.
    env.pop("PYTHONHOME", None)
    env.pop("PYTHONPATH", None)
    env["IDF_TARGET"] = args.chip
    export_env = env.copy()
    if idf in installations and tools_path.name == "tools":
        # idf_tools.py appends /tools to locate the compilers. The EIM
        # constraints file used by idf.py itself lives directly in tools_path.
        export_env["IDF_TOOLS_PATH"] = str(tools_path.parent)
    exported = invoke([python, idf / "tools/idf_tools.py", "export", "--format", "key-value"], export_env, capture=True)
    for line in exported.splitlines():
        key, separator, value = line.partition("=")
        if separator and re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", key):
            if key == "PATH":
                for placeholder in ("%PATH%", "${PATH}", "$PATH"):
                    value = value.replace(placeholder, env.get("PATH", ""))
            env[key] = value
    version = invoke([python, idf / "tools/idf.py", "--version"], env, capture=True).strip()
    product.check_idf_version(version, args.chip)
    return Toolchain(python, idf, tools_path, env)


def serial_ports(toolchain):
    # Enumeration does not open a port, reset a chip or enter its bootloader.
    code = ("import json; from serial.tools import list_ports; "
            "print(json.dumps([{'device':p.device,'description':p.description} "
            "for p in list_ports.comports()]))")
    return sorted(json.loads(invoke([toolchain.python, "-c", code], toolchain.env, capture=True)),
                  key=lambda p: p["device"])


def choose(title, options, default=None):
    print(f"\n{title}")
    for number, (_, label) in enumerate(options, 1):
        print(f"  {number}. {label}")
    while True:
        prompt = f"请选择 [默认 {default}]：" if default else "请选择："
        value = input(prompt).strip() or (str(default) if default else "")
        if value.isdecimal() and 1 <= int(value) <= len(options):
            return options[int(value) - 1][0]
        print("请输入列表中的编号。")


def positive(value):
    try:
        number = int(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("必须是正整数") from error
    if number <= 0:
        raise argparse.ArgumentTypeError("必须是正整数")
    return number


def valid_port(value):
    value = value.strip()
    if not value or value.startswith("-") or any(ord(c) < 32 for c in value):
        raise ValueError("请输入明确的串口，例如 COM12 或 /dev/ttyUSB0。")
    return value


def interactive(args, toolchain):
    if not args.product:
        args.product = choose("选择产品型号", list(product.PRODUCTS.items()), 1)
    if not args.action:
        args.action = choose("选择操作", list(ACTIONS.items()), 1)
    if args.action != "flash" and not args.fresh:
        args.fresh = choose("编译方式", [(False, "增量编译"), (True, "干净编译（重新生成配置）")], 1)
    if args.action != "build":
        if not args.port:
            ports = serial_ports(toolchain)
            options = [(p["device"], f'{p["device"]} — {p["description"]}') for p in ports]
            options.append((None, "手动输入串口"))
            args.port = choose("选择刷机串口", options)
            if args.port is None:
                args.port = valid_port(input("串口："))
        if args.baud is None:
            while True:
                try:
                    args.baud = positive(input(f"刷机波特率 [默认 {BAUD}]：").strip() or str(BAUD))
                    break
                except argparse.ArgumentTypeError as error:
                    print(error)
    return args


def reusable_command(args, toolchain, windows=None):
    command = [sys.executable, str(Path(__file__).resolve()), "--product", args.product,
               "--action", args.action, "--idf-path", str(toolchain.idf_path),
               "--idf-tools-path", str(toolchain.tools_path)]
    if args.chip != "esp32s3":
        command += ["--chip", args.chip]
    if args.fresh:
        command.append("--fresh")
    if args.action != "build":
        command += ["--port", args.port, "--baud", str(args.baud)]
    if args.dry_run:
        command.append("--dry-run")
    is_windows = os.name == "nt" if windows is None else windows
    if is_windows:
        def quote(value):
            return value if re.fullmatch(r"[A-Za-z0-9_-]+", value) else "'" + value.replace("'", "''") + "'"
        return "& " + " ".join(quote(value) for value in command)
    return shlex.join(command)


def flash_command(toolchain, args, segments):
    command = [toolchain.python, "-m", "esptool", "--chip", args.chip, "--port", args.port,
               "--baud", str(args.baud), "--before", "default_reset", "--after", "hard_reset",
               "write_flash", "--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "16MB"]
    for address, path in segments:
        command += [hex(address), path]
    return command


def check_flash_size(output):
    match = re.search(r"Detected flash size:\s*(\d+)\s*MB\b", output, re.IGNORECASE)
    if not match or int(match.group(1)) < 16:
        raise ValueError("无法确认 Flash 至少 16 MB，已停止刷机。请检查选中的硬件。")


def run_action(args, toolchain):
    print(f"\n产品：{product.PRODUCTS[args.product]}（{args.product}）")
    print(f"操作：{ACTIONS[args.action]}；芯片：{args.chip}；ESP-IDF：{product.CHIPS[args.chip].idf_version}")
    if args.action != "build":
        print(f"串口：{args.port}；波特率：{args.baud}；分段写入应用与 SPIFFS，保留 NVS。")
    if args.dry_run:
        print("预演：不编译、不连接设备、不刷写。正式执行会先校验构建，再检查芯片和 Flash。")
        return
    if args.action != "flash":
        command = [toolchain.python, ROOT / "scripts/product.py", "build", args.product, "--chip", args.chip]
        if args.fresh:
            command.append("--fresh")
        invoke(command, toolchain.env)
    if args.action != "build":
        metadata, segments = product.verified_flash_build(args.product, chip=args.chip)
        print(f'构建版本：{metadata["product_version"]}；源码：{metadata["source"]["commit"][:12]}'
              f'；未提交修改：{metadata["source"]["dirty"]}')
        # esptool verifies the ROM chip family on both the probe and write.
        probe = [toolchain.python, "-m", "esptool", "--chip", args.chip, "--port", args.port,
                 "--baud", str(args.baud), "--after", "hard_reset", "flash_id"]
        output = invoke(probe, toolchain.env, capture=True)
        print(output, end="" if output.endswith("\n") else "\n")
        check_flash_size(output)
        model = re.search(r"Chip (?:is|type:)\s*(ESP32-?[A-Z0-9]+)\b", output, re.IGNORECASE)
        if not model or model[1].replace("-", "").lower() != args.chip:
            raise ValueError(f"无法确认目标芯片为 {args.chip}，已停止刷机。")
        # Recheck source and image hashes after the serial probe as well.
        _, segments = product.verified_flash_build(args.product, chip=args.chip)
        invoke(flash_command(toolchain, args, segments), toolchain.env)
        print("刷机完成；esptool 已校验写入数据，设备已复位。播放与其他功能需实机验收。")
    else:
        print(f"编译完成：{product.build_dir(args.product, chip=args.chip)}")


def parser():
    result = argparse.ArgumentParser(description=__doc__, epilog="无参数进入交互菜单；Windows 输出 PowerShell 可复用命令。")
    result.add_argument("--product", "-p", choices=product.PRODUCTS, help="产品型号")
    result.add_argument("--chip", choices=product.CHIPS, default="esp32s3", help="主控芯片，默认 esp32s3；esp32c5 仅用于开发")
    result.add_argument("--action", "-a", choices=ACTIONS, help="build / build-flash / flash")
    result.add_argument("--port", help="刷机串口，例 COM12 或 /dev/ttyUSB0")
    result.add_argument("--baud", type=positive, help=f"刷机波特率，默认 {BAUD}")
    result.add_argument("--fresh", action="store_true", help="干净编译，重新生成产品 sdkconfig")
    result.add_argument("--interactive", "-i", action="store_true", help="通过菜单补全未指定的选项")
    result.add_argument("--idf-path", type=Path, help="ESP-IDF 目录，S3 使用 5.5.5，C5 使用 6.1（可自动查找）")
    result.add_argument("--idf-tools-path", type=Path, help="Espressif 工具安装目录")
    result.add_argument("--list-ports", action="store_true", help="列出串口，不打开设备")
    result.add_argument("--dry-run", action="store_true", help="仅显示选择和命令，不编译或连接设备")
    result.add_argument("--target", choices=("s3", "wroom", "pair"), help="芯片选择；pair 最多一片 S3 与一片原始 ESP32")
    result.add_argument("--security-profile", choices=("development", "security-test", "production"), default="development",
                        help="development/security-test 默认不烧 eFuse；production 或显式硬件安全选项首次启动会不可逆写入")
    result.add_argument("--flash-encryption", choices=("off", "development", "release"), help="security-test 可独立启用；production 固定 release")
    result.add_argument("--secure-boot", choices=("off", "v2"), help="security-test 可独立启用；production 固定 v2")
    result.add_argument("--auto-detect", action="store_true", help="通过 ROM 只读识别芯片/MAC；多片同类拒绝自动选择")
    result.add_argument("--s3-port", help="明确指定 S3 端口")
    result.add_argument("--wroom-port", help="明确指定原始 ESP32 端口")
    result.add_argument("--signing-key", type=Path, help="仓库外 RSA-3072 Secure Boot 签名私钥")
    result.add_argument("--firmware-public-key", type=Path, help="制造镜像验签用 RSA-3072 公钥")
    result.add_argument("--security-allowlist", type=Path, help='JSON 文件 {"macs":["aa:bb:cc:dd:ee:ff"]}')
    result.add_argument("--confirm-security", help="必须精确输入 SECURE 后按 S3/WROOM 顺序列出允许的 MAC")
    result.add_argument("--job", type=Path, help="仓库外私密制造任务 JSON；失败后使用同一文件恢复")
    result.add_argument("--cloud-url", help="仅内网管理员/制造服务 API 地址")
    result.add_argument("--cloud-token-env", default="CONNECT_PROVISION_TOKEN", help="受限制造 Token 所在环境变量名")
    result.add_argument("--cloud-public-key", type=Path, help="P-256 云租约验证公钥")
    result.add_argument("--s3-manifest", type=Path, help="明确指定 S3 制造产物清单")
    result.add_argument("--wroom-manifest", type=Path, help="明确指定 ESP32 制造产物清单")
    result.add_argument("--wroom-repo", type=Path, default=ROOT.parent / "esp32-a2dp-source")
    result.add_argument("--wroom-idf-registry", type=Path, default=Path("C:/Espressif/tools/eim_idf.json"))
    return result


def main(argv=None):
    # Keep Chinese menus and redirected logs readable on Windows as well.
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    arguments = sys.argv[1:] if argv is None else argv
    cli = parser()
    args = cli.parse_args(arguments)
    use_menu = not arguments or args.interactive
    if use_menu and not sys.stdin.isatty():
        cli.error("交互模式需要终端。自动化运行请使用 --product 和 --action，刷机还需 --port。")
    if not use_menu and not args.list_ports and (not args.product or not args.action):
        cli.error("请同时指定 --product 与 --action，或使用 --interactive。")
    command = None
    try:
        manufacturing_mode = (args.target or args.security_profile != "development" or
                              args.auto_detect or args.flash_encryption or args.secure_boot)
        if args.chip == "esp32c5" and (manufacturing_mode or args.signing_key or args.s3_port or
                args.wroom_port or args.job or args.s3_manifest or args.wroom_manifest):
            raise ValueError("ESP32-C5 仅支持 development 单板操作，请用 --port 指定刷机串口。")
        if manufacturing_mode:
            if use_menu or not args.product or not args.action:
                raise ValueError("双板/量产入口请显式指定 --product、--action、--target")
            if args.action == "flash" and args.fresh:
                raise ValueError("--fresh 只能用于 build 或 build-flash。")
            if args.job and args.job.resolve().is_relative_to(ROOT):
                raise ValueError("制造任务包含逐片私钥，请将 --job 放在 Git 仓库外。")
            for value in (args.s3_port, args.wroom_port, args.port):
                if value:
                    valid_port(value)
            import manufacturing
            if not args.dry_run:
                import importlib.util
                if importlib.util.find_spec("cryptography") is None:
                    chain = manufacturing.prepare_wroom(args, sys.modules[__name__]) if args.target == "wroom" else prepare_toolchain(args)
                    invoke([chain.python, Path(__file__).resolve(), *arguments], chain.env)
                    return 0
            manufacturing.run(args, sys.modules[__name__])
            return 0
        if args.port:
            args.port = valid_port(args.port)
        if not use_menu and args.action in ("flash", "build-flash") and not args.port:
            raise ValueError("刷机必须显式指定 --port；可用 --list-ports 查看串口。")
        if args.action == "flash" and args.fresh:
            raise ValueError("--fresh 只能用于 build 或 build-flash。")
        toolchain = prepare_toolchain(args)
        if args.list_ports:
            ports = serial_ports(toolchain)
            for port in ports:
                print(f'{port["device"]}\t{port["description"]}')
            if not ports:
                print("未发现串口。连接设备后重试，或显式指定 --port。")
            return 0
        if use_menu:
            interactive(args, toolchain)
        if args.action == "flash" and args.fresh:
            raise ValueError("--fresh 只能用于 build 或 build-flash。")
        args.baud = args.baud or BAUD
        command = reusable_command(args, toolchain)
        run_action(args, toolchain)
        return 0
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print(f"\n执行失败：{error}\n未完成的操作不会继续执行。", file=sys.stderr)
        return 1
    except (KeyboardInterrupt, EOFError):
        print("\n已取消。", file=sys.stderr)
        return 130
    finally:
        if command:
            print("\n可复用的一行命令" + ("（PowerShell）" if os.name == "nt" else "（shell）") + "：")
            print(command)


if __name__ == "__main__":
    raise SystemExit(main())
