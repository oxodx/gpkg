#!/usr/bin/env python3

import io
import json
import os
import re
import subprocess
import sys
import tarfile

from pathlib import Path


def get(url):
    return subprocess.check_output([
        "curl",
        "-fsSL",
        "--retry", "2",
        "--max-time", "45",
        "--proto", "=https",
        url
    ])


def numbers(version):
    if not re.fullmatch(
        r"[0-9]+(?:\.[0-9]+)*(?:esr)?",
        version
    ):
        raise ValueError(f"Unsupported version: {version}")

    return tuple(
        map(int, version.removesuffix("esr").split("."))
    )


def rewrite(text, item):
    old = item["old"]
    new = item["new"]
    name = item["name"]

    if numbers(new) <= numbers(old):
        raise ValueError("Version is not newer")

    if f"version={old}\n" not in text:
        raise ValueError("Unexpected recipe version")

    # SQLite uses encoded archive versions.
    if name == "sqlite":
        archive = item["archive"]

        if not re.fullmatch(
            r"\d{4}/sqlite-autoconf-\d+\.tar\.gz",
            archive
        ):
            raise ValueError("Invalid SQLite archive")

        text = re.sub(
            r"\d{4}/sqlite-autoconf-\d+\.tar\.gz",
            archive,
            text
        )

        text = re.sub(
            r"sqlite-autoconf-\d+",
            archive[5:-7],
            text
        )

    # libgudev has a hardcoded archive filename.
    if name == "libgudev":
        text = text.replace(
            "libgudev-" + old + ".tar",
            "libgudev-" + new + ".tar"
        )

    # Update the Go bootstrap checksum.
    if name == "go":
        sha = item["sha"]

        if not re.fullmatch("[a-f0-9]{64}", sha):
            raise ValueError("Invalid Go digest")

        text, count = re.subn(
            r"[a-f0-9]{64}(?=  \$bootstrap)",
            sha,
            text
        )

        if count != 1:
            raise ValueError("Check Go bootstrap checksum")

    # libisofs uses .plXX release suffixes.
    if name == "libisofs":
        text = re.sub(
            r"\$version(?:\.pl\d+)?\.tar",
            "$version" + item["patch"] + ".tar",
            text
        )

    # Update matching literal version references.
    # Preserve libvpx's security patch for manual review.
    if name != "libvpx" and "." in old:
        text = re.sub(
            r"(?<![\d.])" + re.escape(old) + r"(?!\d)",
            new,
            text
        )

    text = text.replace(
        f"version={old}\n",
        f"version={new}\n",
        1
    )

    # Update upstream release series directories.
    if (
        "archive.xfce.org/" in text
        or "download.gnome.org/" in text
        or name in ("gnutls", "cmake")
    ):
        def series(version):
            return ".".join(version.split(".")[:2])

        text = text.replace(
            "/" + series(old) + "/",
            "/" + series(new) + "/"
        )

        text = text.replace(
            "/v" + series(old) + "/",
            "/v" + series(new) + "/"
        )

    # Validate syntax without executing the recipe.
    subprocess.run(
        ["bash", "-n"],
        input=text,
        text=True,
        check=True
    )

    return text


def candidate(name, old, versions):
    item = {
        "name": name,
        "old": old,
        "feed": "Arch Linux core/extra",
        "review": False,
        "note": ""
    }

    aliases = {
        "glslc": "shaderc",
        "libaom": "aom",
        "libwnck": "libwnck3",
        "tiff": "libtiff",
        "vte": "vte3"
    }

    key = aliases.get(name, name)

    if name == "firefox":
        item["feed"] = (
            "https://product-details.mozilla.org/"
            "1.0/firefox_versions.json"
        )

        new = json.loads(get(item["feed"]))["FIREFOX_ESR"]

        if not new.endswith("esr"):
            raise ValueError("Expected Firefox ESR")

    elif name == "hello":
        item["feed"] = "https://ftp.gnu.org/gnu/hello/"

        releases = re.findall(
            r"hello-([0-9.]+)\.tar\.gz",
            get(item["feed"]).decode()
        )

        new = max(releases, key=numbers)

    elif name == "sqlite":
        item["feed"] = "https://www.sqlite.org/download.html"

        match = re.search(
            r"PRODUCT,([0-9.]+),(\d{4}/sqlite-autoconf-\d+\.tar\.gz)",
            get(item["feed"]).decode()
        )

        if not match:
            raise ValueError("SQLite archive unavailable")

        new, item["archive"] = match.groups()

    elif name == "go":
        item["feed"] = "https://go.dev/dl/?mode=json"

        release = next(
            r for r in json.loads(get(item["feed"]))
            if r["stable"]
        )

        new = release["version"].removeprefix("go")

        item["sha"] = next(
            f["sha256"]
            for f in release["files"]
            if f["filename"] == f"go{new}.linux-amd64.tar.gz"
        )

    elif name == "nodejs":
        # Stay on the current LTS major version.
        new = max(
            (
                version
                for package, version in versions.items()
                if package.startswith("nodejs-lts-")
                and version.split(".")[0] == old.split(".")[0]
            ),
            key=numbers
        )

    else:
        new = versions[key].split("+")[0]

    if name == "libisofs":
        parts = new.split(".")
        new = ".".join(parts[:3])

        item["patch"] = (
            f".pl{int(parts[3]):02}"
            if len(parts) > 3
            else ""
        )

    if numbers(new) <= numbers(old):
        return None

    if name == "libvpx":
        item["review"] = True
        item["note"] = (
            "Review the version-specific security patch "
            "before merging."
        )

    item["new"] = new

    return item


import hashlib
import shlex
import tempfile

from string import Template


def field(text, key):
    return re.search(
        r"^" + key + r"=(\([^)]*\)|[^\n]+)[ \t]*$",
        text,
        re.M
    )


def words(m):
    v = m[1].strip()

    return shlex.split(
        v[1:-1] if v.startswith("(") else v,
        comments=True
    )


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def checksum(url, folder):
    if url.startswith(("https://", "http://")):
        url = url.replace("http://", "https://", 1)

        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "archive"

            subprocess.run([
                "curl",
                "-qfsSL",
                "--proto", "=https",
                "--retry", "2",
                "--max-time", "300",
                "--globoff",
                "-o", str(f),
                "--", url
            ], check=True)

            if not f.stat().st_size:
                raise ValueError("Empty download")

            return digest(f)

    if "/" in url or (folder / url).is_symlink():
        raise ValueError("Unsupported source")

    return digest(folder / url)


def check_source(text, item):
    try:
        folder = Path("packages") / item["name"]

        previous = words(
            field((folder / "Pkgfile").read_text(), "source")
        )

        urls = words(field(text, "source"))
        m = field(text, "sha256")

        old = words(m) if m else [None] * len(urls)

        if not urls or len(old) != len(urls):
            raise ValueError("Source/checksum count mismatch")

        sums = []

        for raw, pin in zip(urls, old):
            if pin == "SKIP":
                sums.append(pin)
                continue

            url = Template(raw).substitute(
                name=item["name"],
                version=item["new"]
            )

            old_url = Template(previous[len(sums)]).substitute(
                name=item["name"],
                version=item["old"]
            )

            if pin and url == old_url:
                sums.append(pin.lower())
                continue

            print(f"Calculating SHA-256 for {url}")

            value = checksum(url, folder)

            print(f"SHA-256: {value}")

            sums.append(value)

        item["sums"] = sums

    except Exception as exc:
        print(
            f"::warning::{item['name']} checksum failure: {exc}"
        )

        item["review"] = True
        item["checksum_error"] = True

        item["note"] += (
            " Checksum refresh failed."
            " Verify manually before merging."
        )


def apply_sums(text, item):
    if "sums" not in item:
        if (
            item.get("checksum_error")
            and os.environ.get("CHECKSUM_DRAFT") == "1"
        ):
            return text

        raise ValueError("Missing checksums")

    values = item["sums"]

    if not values or not all(
        re.fullmatch(r"SKIP|[a-f0-9]{64}", v)
        for v in values
    ):
        raise ValueError("Invalid checksums")

    line = "sha256=(" + " ".join(
        map(json.dumps, values)
    ) + ")"

    m = field(text, "sha256")

    if m:
        return text[:m.start()] + line + text[m.end():]

    i = field(text, "source").end()

    return text[:i] + "\n" + line + text[i:]


def scan():
    versions = {}

    for repo in ["core", "extra"]:
        print(f"Fetching {repo} package database...")

        data = get(
            f"https://geo.mirror.pkgbuild.com/"
            f"{repo}/os/x86_64/{repo}.db"
        )

        with tarfile.open(
            fileobj=io.BytesIO(data),
            mode="r:*"
        ) as db:

            for entry in db:
                if entry.name.endswith("/desc"):
                    name, version, _ = (
                        entry.name[:-5].rsplit("-", 2)
                    )

                    versions[name] = version.split(":")[-1]

    updates = []

    for path in sorted(Path("packages").glob("*/Pkgfile")):
        name = path.parent.name

        try:
            if not re.fullmatch(
                r"[a-zA-Z0-9][a-zA-Z0-9_.+-]*",
                name
            ):
                raise ValueError("Invalid package name")

            text = path.read_text()

            old = re.search(
                r"^version=(\S+)$",
                text,
                re.M
            )[1]

            if old == "master":
                print(f"Skipping {name}: rolling branch")
                continue

            item = candidate(name, old, versions)

            if item:
                updated = rewrite(text, item)
                check_source(updated, item)

                updates.append(item)

                print(
                    f"Update {name}: "
                    f"{old} -> {item['new']}"
                )
            else:
                print(f"Current {name}: {old}")

        except Exception as error:
            print(
                f"::warning file={path}::"
                f"{name} needs manual review: {error}"
            )

    print(f"\nFound {len(updates)} available updates.")

    with open(os.environ["GITHUB_OUTPUT"], "a") as out:
        print(
            "updates=" + json.dumps(
                updates,
                separators=(",", ":")
            ),
            file=out
        )


if __name__ == "__main__":
    if sys.argv[1:] == ["--apply"]:
        item = json.loads(os.environ["UPDATE"])

        path = Path("packages") / item["name"] / "Pkgfile"

        path.write_text(
            apply_sums(rewrite(path.read_text(), item), item)
        )
    else:
        scan()
