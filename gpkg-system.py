import hashlib
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile

from pathlib import Path

db = Path(sys.argv[1])
base = db / ".profiles"
current = base / "current"
mode = sys.argv[2]

ids = sorted(
    int(p.name)
    for p in base.glob("*")
    if p.name.isdecimal()
)

active = os.readlink(current) if current.is_symlink() else None


def show(label, message, color=32):
    print(
        f"\033[1;{color}m{label:>12}\033[0m {message}",
        flush=True
    )


def require(ok, message):
    if not ok:
        show("Error", message, 31)
        sys.exit(1)


def verify(ident):
    require(
        re.fullmatch(
            r"[a-f0-9]{64}-[A-Za-z0-9_+][A-Za-z0-9_.+-]{0,62}",
            ident
        ),
        "Invalid store identifier"
    )

    obj = db / "store" / ident

    require(
        obj.is_dir() and not obj.is_symlink(),
        "Missing " + ident
    )

    command = [
        "/usr/bin/tar",
        "--sort=name",
        "--mtime=@0",
        "--numeric-owner",
        "--format=gnu",
        "--hard-dereference",
        "-cf", "-",
        "src", "build", "out", ".modes", ".refs"
    ]

    digest = hashlib.sha256()

    with subprocess.Popen(
        command,
        cwd=obj,
        env={"LC_ALL": "C"},
        stdout=subprocess.PIPE
    ) as proc:
        for block in iter(
            lambda: proc.stdout.read(1024 * 1024),
            b""
        ):
            digest.update(block)

    require(
        proc.returncode == 0 and
        digest.hexdigest() == ident[:64],
        "Damaged store entry " + ident
    )

    return obj


def merge(src, dest, stage):
    require(
        not dest.is_symlink(),
        "Collision at " + str(dest)
    )

    bits = src.lstat().st_mode

    if stat.S_ISDIR(bits):
        dest.mkdir(exist_ok=True, mode=0o755)

        for child in src.iterdir():
            merge(child, dest / child.name, stage)

    elif stat.S_ISREG(bits):
        require(
            not dest.exists(),
            "Collision at " + str(dest)
        )

        shutil.copyfile(src, dest)
        dest.chmod(bits & 0o555)

    elif stat.S_ISLNK(bits):
        require(
            not dest.exists(),
            "Collision at " + str(dest)
        )

        target = os.readlink(src)

        if target.startswith("/usr/"):
            target = os.path.relpath(
                stage / target[1:],
                dest.parent
            )

        dest.symlink_to(target)

    else:
        sys.exit("Unsupported file " + str(src))


def activate(number):
    require(
        str(number).isdigit() and
        str(number) in {str(n) for n in ids},
        "Unknown generation"
    )

    generation = base / str(number)

    require(
        (generation / "activate").is_file() and
        (generation / "roots").is_file(),
        "Incomplete generation"
    )

    if mode == "preview":
        show(
            "Preview",
            f"{active or '-'} -> {number}",
            33
        )
        return

    if active != str(number):
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            link = Path(tmp) / "next"

            link.symlink_to(str(number))
            os.replace(link, current)

    show("Current", number)


def main():
    if mode == "list":
        if not ids:
            show("Generation", "No system profiles.", 33)

        for number in reversed(ids):
            info = json.loads(
                (base / str(number) / "manifest.json").read_text()
            )

            label = (
                "Current"
                if str(number) == active
                else "Generation"
            )

            show(
                label,
                f"{number:<6} {len(info['packages'])} packages",
                32 if str(number) == active else 36
            )

        return

    if mode in ("preview", "activate"):
        activate(sys.argv[3])
        return

    require(mode in ("switch", "build"), mode)

    os.umask(0o022)

    base.mkdir(exist_ok=True)

    require(
        not base.is_symlink(),
        "Invalid profiles directory"
    )

    args = sys.argv[3:]

    roots = [
        item for item in args
        if not item.startswith(("@", ":"))
    ]

    session = [
        item[1:] for item in args
        if item.startswith(("@", ":"))
    ]

    for app in session:
        require(
            re.fullmatch(
                r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,61}",
                app
            ),
            "Invalid executable"
        )

    info = json.dumps(
        {
            "packages": roots,
            "session": session,
        },
        indent=2
    )

    for number in reversed(ids):
        manifest = base / str(number) / "manifest.json"

        if manifest.read_text() == info:
            if mode == "switch":
                activate(number)
            else:
                show("Built", number)

            return

    number = max(ids, default=0) + 1
    final = base / str(number)

    with tempfile.TemporaryDirectory(dir=base) as tmp:
        stage = Path(tmp) / "tree"

        stage.mkdir()
        (stage / "usr").mkdir()

        todo = roots.copy()
        seen = {}

        while todo:
            ident = todo.pop()
            name = ident[65:]

            if name in seen:
                require(
                    seen[name] == ident,
                    "Conflicting versions of " + name
                )
                continue

            obj = verify(ident)
            seen[name] = ident

            todo.extend(
                (obj / ".refs").read_text().splitlines()
            )

            src = obj / "out" / "usr"

            if src.exists() or src.is_symlink():
                require(
                    src.is_dir() and not src.is_symlink(),
                    "Invalid usr tree"
                )

                merge(src, stage / "usr", stage)

        (stage / "roots").write_text(
            "".join(item + "\n" for item in roots)
        )

        (stage / "manifest.json").write_text(info)

        (stage / "activate").write_text(
            f'export PATH="{current}/usr/bin:$PATH"\n'
            f'export XDG_DATA_DIRS="{current}/usr/share:${{XDG_DATA_DIRS:-/usr/local/share:/usr/share}}"\n'
        )

        if session:
            commands = []

            for app in session:
                candidate = stage / "usr/bin" / app

                if (
                    candidate.is_file() and
                    os.access(candidate, os.X_OK)
                ):
                    commands.append(
                        str(final / "usr/bin" / app)
                    )
                else:
                    fallback = Path("/usr/bin") / app

                    require(
                        fallback.is_file() and
                        os.access(fallback, os.X_OK),
                        "Missing " + app
                    )

                    commands.append(str(fallback))

            script = stage / "session"

            script.write_text(
                "#!/bin/sh\n"
                + f'export PATH="{final}/usr/bin:/usr/bin:/bin"\n'
                + f'export XDG_DATA_DIRS="{final}/usr/share:/usr/local/share:/usr/share"\n'
                + "".join(
                    f"{app} &\n"
                    for app in commands[1:]
                )
                + "exec " + commands[0] + "\n"
            )

            script.chmod(0o555)

        stage.rename(final)

    ids.append(number)

    if mode == "switch":
        activate(number)
    else:
        show("Built", number)


try:
    main()
except (OSError, ValueError) as error:
    show("Error", str(error), 31)
    sys.exit(1)
