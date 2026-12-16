import json
import os
import re
import subprocess
from pathlib import Path
from feeds import numbers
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


