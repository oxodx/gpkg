import os
import re
import subprocess
import sys
import tempfile
import time

from pathlib import Path

def binary(name):
    if not re.fullmatch(
        r"[a-zA-Z0-9_][a-zA-Z0-9_.-]{0,61}",
        name
    ):
        sys.exit("Invalid session executable")

    path = "/usr/bin/" + name

    if not os.path.isfile(path) or not os.access(path, os.X_OK):
        sys.exit(
            "Missing executable " + path +
            ". Add its provider to packages."
        )

    return path


if sys.argv[1] == "--session":
    if os.geteuid() == 0:
        sys.exit("Start the desktop as a normal user")

    wm, *apps = map(binary, sys.argv[2:])

    for app in apps:
        subprocess.Popen([app])

    os.execl(wm, wm)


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

        count = sum(
            line.startswith('  "')
            for line in path.read_text().splitlines()
        )

        label = "Current" if number == latest else "Generation"

        show(
            label,
            f"{number:<6} {stamp}    {count} packages",
            32 if number == latest else 36
        )

    sys.exit(0)


if sys.argv[2] != "save":
    sys.exit("Unknown profile operation")


names = [
    name for name in sys.argv[3:]
    if not name.startswith(("@", ":"))
]

session = [
    name[1:] for name in sys.argv[3:]
    if name.startswith(("@", ":"))
]

desktop = Path("/usr/share/xsessions/gpkg.desktop")

marker = "[Desktop Entry]\nX-Gpkg-Managed=true\n"

extra = ""

if session:
    for name in session:
        binary(name)

    extra = (
        ',windowManager="' + session[0] +
        '",autostart={' +
        ",".join('"' + app + '"' for app in session[1:]) +
        "}"
    )

text = (
    "return {packages={\n"
    + "".join(f'  "{name}",\n' for name in names)
    + "}" + extra + "}\n"
)

root.mkdir(mode=0o700, exist_ok=True)

if desktop.is_symlink() or (
    desktop.exists() and
    not desktop.read_text().startswith(marker)
):
    sys.exit("Refusing to overwrite unmanaged gpkg.desktop")

if session:
    desktop.parent.mkdir(parents=True, exist_ok=True)

    data = (
        marker +
        "Type=Application\n"
        "Name=gpkg (" + session[0] + ")\n"
        "Exec=/usr/bin/python3 -I " +
        str(Path(__file__).absolute()) +
        " --session " + " ".join(session) + "\n"
    )

    if not desktop.exists() or desktop.read_text() != data:
        with tempfile.NamedTemporaryFile(
            dir=desktop.parent,
            mode="w",
            delete=False
        ) as tmp:
            tmp.write(data)
            os.fchmod(tmp.fileno(), 0o644)

        os.replace(tmp.name, desktop)

elif desktop.exists():
    desktop.unlink()

if latest and (root / f"{latest}.lua").read_text() == text:
    show("Generation", f"{latest} unchanged.", 36)
    sys.exit(0)

with tempfile.NamedTemporaryFile(dir=root, mode="w") as f:
    f.write(text)
    f.flush()
    os.fsync(f.fileno())

    os.link(f.name, root / f"{latest + 1}.lua")

show("Generation", f"{latest + 1} recorded.")
