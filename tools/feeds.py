#!/usr/bin/env python3

import io
import json
import os
import re
import subprocess
import sys
import tarfile

from pathlib import Path


def get(url, retries=1):
    print(f"Fetching {url}", flush=True)

    return subprocess.check_output([
        "curl",
        "-qfsSL",
        "--proto", "=https",
        "--connect-timeout", "8",
        "--max-time", "45",
        "--retry", str(retries),
        "--globoff",
        "--", url
    ])


def database(repo):
    mirrors = (
        "geo.mirror.pkgbuild.com",
        "mirror.rackspace.com/archlinux",
    )

    for host in mirrors:
        url = f"https://{host}/{repo}/os/x86_64/{repo}.db"

        try:
            data = get(url, retries=0)

            with tarfile.open(fileobj=io.BytesIO(data)) as db:
                versions = {}

                for entry in db:
                    if entry.name.endswith("/desc"):
                        name, version, _ = entry.name[:-5].rsplit("-", 2)
                        versions[name] = version.split(":")[-1]

                if versions:
                    return versions

                raise ValueError("Empty database")

        except (
            OSError,
            EOFError,
            ValueError,
            tarfile.TarError,
            subprocess.CalledProcessError
        ) as exc:
            print(
                f"::warning::{repo} on {host}: {exc}",
                flush=True
            )

    raise RuntimeError(f"All mirrors failed for {repo}")


def numbers(version):
    if not re.fullmatch(
        r"[0-9]+(?:\.[0-9]+)*(?:esr)?",
        version
    ):
        raise ValueError(f"Unsupported version: {version}")

    return tuple(
        map(int, version.removesuffix("esr").split("."))
    )


def candidate(name, old, versions, rule):
    item = {
        "name": name,
        "old": old,
        "feed": "Arch Linux core/extra",
        "review": False,
        "note": ""
    }

    key = rule.get("package", name)
    source = rule.get("source", "arch")

    if source == "github":
        item["feed"] = (
            "https://api.github.com/repos/"
            + rule["repo"]
            + "/releases/latest"
        )

        tag = json.loads(get(item["feed"]))["tag_name"]
        new = tag.removeprefix(rule.get("prefix", "v"))

    elif source == "regex":
        item["feed"] = rule["url"]

        matches = re.findall(
            rule["pattern"],
            get(item["feed"]).decode()
        )

        new = max(matches, key=numbers)

    elif source == "mozilla-esr":
        item["feed"] = (
            "https://product-details.mozilla.org/"
            "1.0/firefox_versions.json"
        )

        new = json.loads(get(item["feed"]))["FIREFOX_ESR"]

        if not new.endswith("esr"):
            raise ValueError("Expected Firefox ESR")

    elif source == "sqlite":
        item["feed"] = "https://www.sqlite.org/download.html"

        match = re.search(
            r"PRODUCT,([0-9.]+),(\d{4}/sqlite-autoconf-\d+\.tar\.gz)",
            get(item["feed"]).decode()
        )

        if not match:
            raise ValueError("SQLite archive unavailable")

        new, item["archive"] = match.groups()

    elif source == "go":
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

    elif source == "node-lts":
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

    elif source == "arch":
        new = versions[key].split("+")[0]

    else:
        raise ValueError(f"Unknown source {source}")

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


def arch():
    versions = {}

    for repo in ["core", "extra"]:
        print(f"Fetching {repo} package database...")

        versions.update(database(repo))

    return versions
