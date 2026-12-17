import os
import re
import shutil
import stat
import sys

from pathlib import Path

db = Path("/var/lib/gpkg")
store = db / "store"

key = r"[0-9a-f]{64}"
pkg = r"[A-Za-z0-9_+-][A-Za-z0-9_.+-]{0,62}"


def show(label, text, color=32):
    print(
        f"\033[1;{color}m{label:>12}\033[0m {text}",
        flush=True
    )


def kind(path):
    try:
        return path.lstat().st_mode
    except FileNotFoundError:
        return 0


def children(path):
    if not kind(path):
        return []

    if not stat.S_ISDIR(kind(path)):
        raise ValueError(f"Expected directory: {path}")

    return sorted(path.iterdir())


def collect(mode):
    entries = children(store)

    pins = set()

    # Protect dependencies used by retry transactions.
    for target in children(store / ".retry"):
        for ref in children(target):
            pins.add(ref.name)

    builds = {}
    garbage = []
    refs = {}

    # Discover recognized store entries.
    for p in entries:
        if not stat.S_ISDIR(kind(p)):
            continue

        if re.fullmatch(
            rf"(failed-{pkg}-|\.damaged-{pkg}-|\.pending\.)[A-Za-z0-9]{{8}}",
            p.name
        ):
            garbage.append(p)
            continue

        if re.fullmatch(rf"{key}-{pkg}", p.name):
            if all(
                stat.S_ISDIR(kind(p / d))
                for d in ("src", "build", "out")
            ):
                builds[p] = p.name[65:]

    objects = {p.name: p for p in builds}
    roots = store / ".roots"

    def closure(todo):
        seen = set()

        while todo:
            ident = todo.pop()

            if ident in seen:
                continue

            if ident not in objects:
                raise ValueError(f"Unknown store entry: {ident}")

            seen.add(ident)

            refs_file = objects[ident] / ".refs"

            if kind(refs_file):
                if not stat.S_ISREG(kind(refs_file)):
                    raise ValueError(f"Invalid references: {ident}")

                todo.extend(refs_file.read_text().splitlines())

        return seen

    if mode in ("pin", "unpin", "closure"):
        ident = sys.argv[2]

        if not re.fullmatch(rf"{key}-{pkg}", ident):
            raise ValueError(
                "Use the full <sha256>-<package> directory name"
            )

        roots.mkdir(mode=0o700, exist_ok=True)
        children(roots)

        if mode == "unpin":
            (roots / ident).unlink()
            show("Unpinned", ident)
            return

        graph = closure([ident])

        if mode == "pin":
            (roots / ident).touch(exist_ok=True)
            show("Pinned", ident)
        else:
            for node in sorted(graph):
                print(node)

        return

    # Read derivation references.
    for ref in children(store / ".keys"):
        if not re.fullmatch(key, ref.name):
            continue

        if not stat.S_ISREG(kind(ref)):
            raise ValueError(f"Invalid index: {ref}")

        row = ref.read_text().split()

        if len(row) != 3 or not all(
            re.fullmatch(key, value)
            for value in row
        ):
            raise ValueError(f"Invalid index: {ref}")

        refs.setdefault(row[0], []).append(ref)

    # Preserve the latest indexed build of each package.
    newest = {}

    for p, name in builds.items():
        links = refs.get(p.name[:64], [])

        if links:
            rank = max(
                f.stat().st_mtime_ns
                for f in links
            )

            newest[name] = max(
                (rank, p),
                newest.get(name, (-1, p))
            )

    # Existing installation, retry and cache roots.
    live = [
        p.name
        for p, name in builds.items()
        if name in pins
        or kind(db / name)
        or (name in newest and newest[name][1] == p)
    ]

    # Explicit, persistent garbage collection roots.
    live.extend(p.name for p in children(roots))

    # Mark every reachable runtime dependency.
    # Preserve every saved system generation.
    for gen in children(db / ".profiles"):
        if gen.name.isdecimal():
            live.extend(
                (gen / "roots").read_text().splitlines()
            )

    protected = closure(live)

    # Sweep unreachable store objects.
    garbage.extend(
        p for p in builds
        if p.name not in protected
    )

    if not garbage:
        show("Done", "Nothing to collect. Freed 0 B.")
        return

    if not shutil.rmtree.avoids_symlink_attacks:
        raise ValueError("Safe directory removal unavailable")

    # Refuse to traverse mounted filesystems.
    for line in Path("/proc/self/mountinfo").read_text().splitlines():
        mount = line.split()[4]

        if mount.startswith(str(store) + "/"):
            raise ValueError(
                f"Unmount {mount} before cleanup"
            )

    def fail(error):
        raise error

    total = 0
    links = {}

    for p in garbage:
        show("Collect", p.name, 33)

        for _, dirs, files, fd in os.fwalk(p, onerror=fail):
            total += os.fstat(fd).st_blocks * 512

            for name in files + dirs:
                st = os.stat(
                    name,
                    dir_fd=fd,
                    follow_symlinks=False
                )

                if stat.S_ISDIR(st.st_mode):
                    continue

                if st.st_nlink > 1:
                    inode = (st.st_dev, st.st_ino)
                    links[inode] = links.get(inode, 0) + 1

                    if links[inode] != st.st_nlink:
                        continue

                total += st.st_blocks * 512

    for unit in ("B", "KiB", "MiB", "GiB", "TiB", "PiB"):
        if total < 1024 or unit == "PiB":
            break
        total /= 1024

    size = f"{total:.2f} {unit}" if unit != "B" else f"{total} B"

    if mode == "preview":
        show("Dry run", f"Would free ~{size}.", 33)
        return

    if mode != "yes":
        answer = input(
            "\033[1;33m     Confirm\033[0m "
            "Remove listed entries? [y/N] "
        )

        if answer.strip().lower() not in ("y", "yes"):
            show("Cancelled", "No files removed.", 33)
            return

    keep = {
        p.name[:64]
        for p in builds.keys() - set(garbage)
    }

    for p in garbage:
        shutil.rmtree(p)

        if p in builds and p.name[:64] not in keep:
            for ref in refs.pop(p.name[:64], []):
                ref.unlink()

    show("Done", f"Freed ~{size}.")


try:
    collect(sys.argv[1])
except (OSError, ValueError, EOFError, KeyboardInterrupt) as error:
    show("Error", str(error) or "Interrupted", 31)
    sys.exit(1)
