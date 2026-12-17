import os
import sys
import tempfile
import time

from pathlib import Path

root = Path(sys.argv[1]) / ".generations"

ids = sorted(
    int(p.stem)
    for p in root.glob("*.lua")
    if p.stem.isdecimal()
)

latest = ids[-1] if ids else 0


def show(label, message, color=32):
    print(
        f"\033[1;{color}m{label:>12}\033[0m {message}",
        flush=True
    )


if sys.argv[2] == "list":
    if not ids:
        show("Generation", "No generations recorded.", 33)

    for number in reversed(ids):
        path = root / f"{number}.lua"

        stamp = time.strftime(
            "%Y-%m-%d %H:%M",
            time.localtime(path.stat().st_mtime)
        )

        count = path.read_text().count('"') // 2

        label = "Current" if number == latest else "Generation"

        show(
            label,
            f"{number:<6} {stamp}    {count} packages",
            32 if number == latest else 36
        )

    sys.exit(0)


if sys.argv[2] != "save":
    sys.exit("Unknown profile operation")


text = (
    "return {packages={\n"
    + "".join(f'  "{name}",\n' for name in sys.argv[3:])
    + "}}\n"
)

root.mkdir(mode=0o700, exist_ok=True)

if latest and (root / f"{latest}.lua").read_text() == text:
    show("Generation", f"{latest} unchanged.", 36)
    sys.exit(0)

with tempfile.NamedTemporaryFile(dir=root, mode="w") as f:
    f.write(text)
    f.flush()
    os.fsync(f.fileno())

    os.link(f.name, root / f"{latest + 1}.lua")

show("Generation", f"{latest + 1} recorded.")
