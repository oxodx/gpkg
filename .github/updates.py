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
        or name == "gnutls"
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


def check_source(text, item):
    url = re.search(
        r'https?://[^"\s)]+',
        text
    )[0]

    for key in ("name", "version"):
        value = item["name" if key == "name" else "new"]

        url = url.replace("${" + key + "}", value)
        url = url.replace("$" + key, value)

    url = url.replace("http://", "https://", 1)

    result = subprocess.run([
        "curl",
        "-fsIL",
        "--proto", "=https",
        "--max-time", "15",
        "-o", "/dev/null",
        url
    ])

    if result.returncode:
        item["review"] = True
        item["note"] += (
            " Could not verify the archive with HTTP HEAD."
            " Check the URL manually."
        )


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
            rewrite(path.read_text(), item)
        )
    else:
        scan()
