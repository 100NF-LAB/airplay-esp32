#!/usr/bin/env python3
"""List tracked project C translation units selected by an ESP-IDF build, NUL-separated."""

import json
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
build = Path(sys.argv[1])
description = json.loads((build / "project_description.json").read_text(encoding="utf-8"))
configured_root = Path(description["project_path"])
database = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
tracked = set(subprocess.check_output(["git", "ls-files", "-z"], cwd=root).decode("utf-8").split("\0"))
selected = set()
for entry in database:
    source = Path(entry["file"])
    if not source.is_absolute():
        source = Path(entry["directory"]) / source
    try:
        relative = source.relative_to(configured_root)
    except ValueError:
        continue
    name = relative.as_posix()
    if (name in tracked and relative.parts[0] in ("main", "components")
            and source.suffix == ".c" and not name.startswith("components/u8g2/")):
        selected.add(name)
if not selected:
    raise SystemExit("No tracked project C translation units found in compilation database")
sys.stdout.buffer.write(b"".join(name.encode("utf-8") + b"\0" for name in sorted(selected)))
