<div align="center">
  <h1> [ gpkg ] </h1>
</div>

<p align="center">
  <b>a source-based package manager for linux.</b>
</p>

<p align="center">
  <img alt="Last commit" src="https://img.shields.io/github/last-commit/oxodx/gpkg?&style=for-the-badge&color=8ad7eb&logo=git&logoColor=D9E0EE&labelColor=1E202B" />
  <img alt="Stars" src="https://img.shields.io/github/stars/oxodx/gpkg?&style=for-the-badge&color=8ad7eb&logo=git&logoColor=D9E0EE&labelColor=1E202B" />
  <img alt="Repository size" src="https://img.shields.io/github/repo-size/oxodx/gpkg?&style=for-the-badge&color=8ad7eb&logo=git&logoColor=D9E0EE&labelColor=1E202B" />
</p>

---

## Contents

- [Introduction](#introduction)
- [Installation](#installation)
- [Usage](#usage)
- [Pkgfile Format](#pkgfile-format)
- [Package Store](#package-store)
- [Garbage Collection](#garbage-collection)
- [Build Isolation](#build-isolation)
- [Package Updates](#package-updates)
- [Continuous Integration](#continuous-integration)
- [Filesystem Layout](#filesystem-layout)
- [Roadmap](#roadmap)

---

## Introduction

gpkg builds Linux packages from small Bash recipes, each saved as a `Pkgfile`.
It keeps build tools out of your host installation and saves the files you
need to inspect a build later.

For example, a theme might need Meson and Ninja to build. Declare them in
`makedepends` and gpkg makes them available inside the chroot. Only the theme
and its missing runtime dependencies get installed on the host. You can still
inspect the source archives, build tree and staged files for every package
in the transaction.

---

## Installation

### Bootstrap gpkg

You'll need Git, a C compiler and GNU Make. The build helper uses Bash,
GNU coreutils, GNU tar, util-linux, curl, CA certificates and the decompression
tools required by your sources. The default setup requires Linux with
OverlayFS, mount namespaces, PID namespaces and devpts support.

```bash
git clone https://github.com/oxodx/gpkg.git
cd gpkg
make
sudo make install
```

With the default prefix, Make installs `/usr/bin/gpkg` and
`/usr/libexec/gpkg-build`, plus `/usr/libexec/gpkg-build-gc` for garbage
collection. Garbage collection requires Python 3 at `/usr/bin/python3`.

A direct `sudo make install` also initializes
`/var/lib/gpkg/.base`. It preserves an existing base with a working
`/bin/bash`. Staged installs using `DESTDIR` skip initialization.

### First build

```bash
sudo gpkg -S
gpkg -Q hello
gpkg -n hello
sudo gpkg hello
hello
```

The first synchronization clones the package repository into
`/var/lib/gpkg/repo`. Subsequent synchronizations refresh the existing
checkout.

Packages are built inside an isolated chroot and stored under
`/var/lib/gpkg/store`. Only the requested package and its missing runtime
dependencies are installed on the host by default.

---

## Usage

```text
gpkg [options] [package ...]
```

Install packages by passing their names directly. Options can be combined.

```bash
sudo gpkg hello
sudo gpkg -S hello ninja meson
sudo gpkg -Su
```

### Operations

| Option | Long option | Description |
| :--- | :--- | :--- |
| | | Install one or more packages |
| `-S` | `--sync` | Synchronize the package repository |
| `-u` | `--update` | Upgrade installed packages using local recipes |
| `-r` | `--remove` | Remove an installed package |
| `-s` | `--search` | Search available packages |
| `-l` | `--installed` | List installed packages |
| `-Q` | `--info` | Show package information |
| `-g` | `--gc` | Collect obsolete store entries |

### Options

| Option | Long option | Description |
| :--- | :--- | :--- |
| `-n` | `--dry-run` | Preview a transaction using local recipes |
| `-y` | `--yes` | Skip confirmation prompts |
| `-f` | `--force` | Retry an installation using valid cached outputs |
| `-c` | `--clean` | Bypass the requested package's build cache |
| `-m` | `--with-makedepends` | Install build dependencies on the host |
| `-d` | `--debug` | Retain failed build environments |
| `-v` | `--verbose` | Stream complete build output |
| `-h` | `--help` | Display help |

### Installing packages

```bash
sudo gpkg hello
sudo gpkg ninja meson cmake
sudo gpkg -S firefox
sudo gpkg -Sy firefox
```

Multiple packages share a single repository synchronization. gpkg checks
their dependency trees before processing each requested package separately.
Duplicate package arguments are ignored.

Completed installations remain installed if a later transaction fails.

### Synchronization and upgrades

| Command | Action |
| :--- | :--- |
| `sudo gpkg -S` | Synchronize the repository |
| `sudo gpkg -u` | Upgrade using the local repository |
| `sudo gpkg -Su` | Synchronize and upgrade |
| `sudo gpkg -Suy` | Synchronize and upgrade without confirmation |
| `sudo gpkg -Su hello` | Synchronize, upgrade and process hello |
| `gpkg -un` | Preview available upgrades |

Synchronization and upgrades are independent operations. `-u` never
implicitly synchronizes the repository.

Dry runs use existing local recipes, even when combined with `-S`.

### Searching and querying

```bash
gpkg -s
gpkg -s xfce
gpkg -Q mesa
gpkg -l
```

### Rebuilding packages

```bash
sudo gpkg -f mesa
sudo gpkg -c mesa
sudo gpkg -cf mesa
sudo gpkg -Scfy mesa
```

| Option | Allow reinstall | Use target cache | Use dependency cache |
| :--- | :---: | :---: | :---: |
| Default | No | Yes | Yes |
| `-f` | Yes | Yes | Yes |
| `-c` | No | No | Yes |
| `-cf` | Yes | No | Yes |

Use `-f` to retry an installation with existing cached outputs.

Use `-cf` when you explicitly want to rebuild an installed package
from scratch. Its dependencies remain eligible for reuse.

Neither option performs garbage collection.

### Removing packages

```bash
sudo gpkg -r hello
```

Removing a package leaves its build artifacts in the store until they
become eligible for garbage collection.

### Transaction preview

```bash
gpkg -n mesa
```

```text
Chroot only curl                     8.24.0       Stored
Chroot only nettle                   4.0          Stored
Chroot only libarchive               3.8.9        Stored
Chroot only cmake                    4.4.2        Stored
Chroot only llvm                     23.1.7       Stored
Chroot only rustc                    1.100.1      Stored
       Host mesa                     26.1.7       Check
```

| Destination | Meaning |
| :--- | :--- |
| `Host` | Selected for installation on the host |
| `Chroot only` | Required inside the build environment |

| Status | Meaning |
| :--- | :--- |
| `Stored` | An indexed dependency exists for the requested version |
| `Build` | No matching version index was found |
| `Check` | The requested package requires cache evaluation |
| `Rebuild` | The requested package's cache will be bypassed |
| `Unknown` | Cache information could not be determined |

The preview reads cache metadata. The build helper verifies the actual
stored output during restoration.

### Debugging

```bash
sudo gpkg -v mesa
sudo gpkg -dv mesa
sudo less /var/log/gpkg/build.log
```

By default, gpkg displays a compact rolling build log. Use `-v` for
complete output and `-d` to retain failed temporary environments.

| Path | Purpose |
| :--- | :--- |
| `/var/log/gpkg/build.log` | Latest build log |
| `/var/log/gpkg/.sync.log` | Repository synchronization log |
| `/var/tmp/gpkg.XXXXXXXX` | Temporary build environment |

---

## Pkgfile Format

Every package is described by a Bash recipe under
`packages/<name>/Pkgfile`.

```text
packages/
└── hello/
    └── Pkgfile
```

### Example

```bash
name=hello
version=2.12.3
source=("https://ftp.gnu.org/gnu/$name/$name-$version.tar.gz")
sha256=("0d5f60154382fee10b114a1c34e785d8b1f492073ae2d3a6f7b147687b366aa0")
depends=()
makedepends=()

build() {
  cd "$SRC/$name-$version"

  ./configure --prefix=/usr

  make -j"$(nproc)"

  make DESTDIR="$PKG" install
}
```

### Metadata

| Field | Description |
| :--- | :--- |
| `name` | Package name |
| `version` | Package version |
| `source` | Remote archives or local source files |
| `sha256` | SHA-256 checksum for each source |
| `depends` | Runtime dependencies |
| `makedepends` | Build-time dependencies |
| `build()` | Commands used to build and stage the package |

Keep package names, versions and dependency arrays literal so gpkg can
read them during dependency resolution.

### Sources

A package can declare a single source or multiple sources.

```bash
source="https://example.org/$name-$version.tar.xz"
```

```bash
source=(
  "https://example.org/$name-$version.tar.xz"
  "fix-build.patch"
  "application.desktop"
)
```

Place local files alongside the Pkgfile.

```text
packages/example/
├── Pkgfile
├── fix-build.patch
└── application.desktop
```

gpkg downloads or copies the sources, verifies their checksums and
extracts supported archives into `$SRC`.

Apply patches explicitly inside `build()`.

### Checksums

Every recipe must declare `sha256`.

```bash
sha256="0d5f60154382fee10b114a1c34e785d8b1f492073ae2d3a6f7b147687b366aa0"
```

Multiple sources require one checksum per entry in matching order.

```bash
sha256=(
  "0d5f60154382fee10b114a1c34e785d8b1f492073ae2d3a6f7b147687b366aa0"
  "SKIP"
  "SKIP"
)
```

Generate a hexadecimal checksum from a trusted source file.

```bash
sha256sum hello-2.12.3.tar.gz
```

| Value | Behavior |
| :--- | :--- |
| 64 hexadecimal characters | Verify the source |
| `SKIP` | Explicitly skip verification |
| Missing declaration | Reject |
| Empty declaration | Reject |
| Invalid checksum | Reject |
| Checksum mismatch | Reject |
| Incorrect number of checksums | Reject |

Recipes without source files must explicitly declare `sha256=SKIP`.

> [!WARNING]
> `SKIP` disables integrity verification for that source. Prefer verified
> upstream checksums whenever available. Investigate unexpected checksum
> changes before accepting them.

### Dependencies

```bash
depends=(libnotify)
makedepends=(meson ninja)
```

Runtime dependencies are installed on the host when required.

Build dependencies and their exclusively build-time dependency trees
remain inside the chroot by default.

To explicitly install build dependencies on the host, use `-m`.

```bash
sudo gpkg -m example
```

### Build function

| Variable | Path inside the chroot | Purpose |
| :--- | :--- | :--- |
| `$SRC` | `/gpkg/<name>/build` | Extracted sources and working files |
| `$PKG` | `/gpkg/<name>/pkg` | Staged installation |
| `$HOME` | `/gpkg/<name>/home` | Temporary build home |

Always stage installed files under `$PKG`.

#### Autotools

```bash
build() {
  cd "$SRC/$name-$version"

  ./configure --prefix=/usr
  make -j"$(nproc)"
  make DESTDIR="$PKG" install
}
```

#### Meson

```bash
build() {
  cd "$SRC/$name-$version"

  meson setup build \
    --prefix=/usr \
    --buildtype=release

  meson compile -C build
  DESTDIR="$PKG" meson install -C build
}
```

#### CMake

```bash
build() {
  cd "$SRC/$name-$version"

  cmake -S . -B build \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_BUILD_TYPE=Release

  cmake --build build -j"$(nproc)"
  DESTDIR="$PKG" cmake --install build
}
```

#### Installing individual files

```bash
install -Dm755 example "$PKG/usr/bin/example"
install -Dm644 example.desktop "$PKG/usr/share/applications/example.desktop"
```

Include the destination filename when using `install -D` so missing
directories are created correctly.

---

## Package Store

gpkg uses persistent, content-addressed storage.

Every completed build receives a SHA-256 digest calculated from its
sources, build artifacts, staged output and saved file permissions.

```text
/var/lib/gpkg/store/
├── <sha256>-hello/
│   ├── src/
│   │   └── hello-2.12.3.tar.gz
│   ├── build/
│   │   └── hello-2.12.3/
│   ├── out/
│   │   └── usr/bin/hello
│   └── .modes
└── failed-mesa-XXXXXXXX/
    ├── src/
    ├── build/
    └── out/
```

| Directory | Contents |
| :--- | :--- |
| `src/` | Original downloads and local input files |
| `build/` | Extracted sources, object files and intermediate artifacts |
| `out/` | Complete staged installation tree |
| `.modes` | Saved file permissions |

Completed entries are read-only by default. Host installations receive
separate copies of the selected output files.

The terminal displays shortened hashes. Store directories use the
complete SHA-256 digest.

Two builds of the same version can produce different store entries
when their contents differ.

### Cache behavior

Dependencies are looked up by package name and version. Matching
outputs are verified before being restored into the chroot.

The explicitly requested package uses additional build inputs when
evaluating its cache, including recipe contents, sources, dependency
outputs and build environment information.

Unpinned remote sources may require downloading before cache lookup
can complete.

| Result | Meaning |
| :--- | :--- |
| `Cached` | A verified output was restored without compilation |
| `Stored` | A newly completed build was saved |
| `Reused` | The completed build matched an existing store entry |
| `Failed` | An incomplete build was retained |

A clean build can still produce `Reused` when its resulting contents
match an existing store entry.

> [!IMPORTANT]
> Dependency reuse is version-based. A recipe change that keeps the
> same version may continue to reuse an older dependency output.
> Update the package version when a change requires dependent builds
> to receive a new output.

### Retrying failed builds

Successful dependencies are saved individually as a transaction
progresses.

If Rust builds successfully and Mesa subsequently fails, the completed
Rust output remains available for the next transaction.

```bash
sudo gpkg -f mesa
```

Retrying can reuse successful dependency outputs. Failed compilation
processes start again.

### Inspecting the store

```bash
sudo ls /var/lib/gpkg/store
sudo du -h --max-depth=1 /var/lib/gpkg/store
sudo find /var/lib/gpkg/store -maxdepth 1 -name 'failed-*'
```

### Diagnosing unexpected rebuilds

```bash
sudo grep -E '^(Checking|Building|Restored|Failed command)' \
  /var/log/gpkg/build.log
```

```text
Checking llvm
Restored llvm from store
Checking rustc
Restored rustc from store
Checking mesa
Building mesa in chroot
```

The build log records which packages were actually restored or compiled.
A missing or invalid cached output can trigger a rebuild even when a
matching index was visible during the preview.

Inspect the log before starting another transaction, since the next
build replaces it.

### Internal layout

| Path | Purpose |
| :--- | :--- |
| `store/<hash>-<name>/` | Completed build |
| `store/failed-<name>-<id>/` | Failed build |
| `store/.keys/` | Cache index |
| `store/.retry/` | Dependency references for retries |
| `store/.pending.*/` | Entries being published |
| `store/.damaged-*/` | Quarantined damaged entries |

---

## Garbage Collection

Build artifacts accumulate over time. Garbage collection removes
obsolete and unprotected store entries.

### Preview

```bash
sudo gpkg -gn
```

```text
     Collect failed-mesa-XfdcZlPj
     Collect failed-rustc-a8Fj3kLm
     Dry run Would free ~8.42 GiB.
```

### Collect

```bash
sudo gpkg -g
```

```text
     Collect failed-mesa-XfdcZlPj
     Collect failed-rustc-a8Fj3kLm
     Confirm Remove listed entries? [y/N] y
        Done Freed ~8.42 GiB.
```

### Unattended collection

```bash
sudo gpkg -gy
```

### Retention policy

| Entry | Policy |
| :--- | :--- |
| Completed builds of installed packages | Keep |
| Dependencies referenced by pending retries | Keep |
| Most recently indexed build of other packages | Keep |
| Superseded, unprotected builds | Collect |
| Unindexed, unprotected builds | Collect |
| Failed builds | Collect |
| Abandoned pending entries | Collect |
| Quarantined damaged entries | Collect |

Reported disk usage accounts for allocated blocks and hard links.
Filesystem snapshots and shared extents can affect actual reclaimed space.

Garbage collection leaves installed packages, the repository, the base
chroot and temporary environments retained with `-d` untouched.

> [!WARNING]
> Inspect failed builds before running garbage collection. Their retained
> sources and intermediate artifacts may be deleted.

---

## Build Isolation

Each transaction gets a temporary root under `/var/tmp/gpkg.XXXXXX/`.
The default base uses host directories such as `/usr` as read-only OverlayFS
lower layers. Writes land in temporary upper layers, so gpkg can use the
host toolchain without keeping another full copy of it.

The helper starts private mount and PID namespaces, mounts `/proc`, prepares
a minimal `/dev` with private pseudo-terminals and shared memory, and runs
recipes as UID 65534. It merges staged dependencies into the chroot so later
builds in the transaction can use them.

After the build, gpkg saves the artifacts, copies selected packages onto the
host and normally removes the temporary root.

**Use trusted recipes.** Builds share the host network and can see software
in the lower layers. Host libraries can affect a build, and gpkg installs
the selected files as root.

---

## Package Updates

`gpkg-check` is gpkg's repository maintenance tool for discovering new
upstream versions, updating source checksums and generating package
update plans.

Run it from the repository checkout with Python 3.11 or newer and curl.

### Checking versions

```bash
./gpkg-check
./gpkg-check check
./gpkg-check check cmake
./gpkg-check check cmake curl ninja
```

Checking versions leaves package recipes unchanged.

### Generating an update plan

```bash
./gpkg-check lock cmake
```

The lock operation resolves available updates, downloads changed
sources where required, calculates their SHA-256 checksums and writes
the proposed changes to `gpkg-plan.json`.

### Applying updates

```bash
./gpkg-check apply
git diff -- packages
```

Apply selected entries from an existing plan.

```bash
./gpkg-check apply cmake
```

Applying a plan uses the recorded versions and checksums. gpkg-check
checks recipe fingerprints to detect changes made after the plan was
generated.

The plan allows the same recipe changes to be applied without repeating
upstream discovery. It does not guarantee byte-for-byte reproducible builds.

### Command reference

| Command | Description |
| :--- | :--- |
| `check` | Discover available versions |
| `lock` | Resolve updates and generate a plan |
| `apply` | Apply previously locked updates |
| `ci` | Generate update candidates for GitHub Actions |
| `ci-apply` | Apply an individual CI update |

### Configuration

Package update rules live in `updates.toml`.

Packages without explicit rules default to version discovery through
the Arch Linux core and extra repositories.

#### Arch Linux

```toml
[rustc]
package = "rust"
```

Use `package` when the upstream repository uses a different package name.

#### GitHub releases

```toml
[ninja]
source = "github"
repo = "ninja-build/ninja"
prefix = "v"
```

#### Regular expressions

```toml
[hello]
source = "regex"
url = "https://ftp.gnu.org/gnu/hello/"
pattern = 'hello-([0-9.]+)\.tar\.gz'
```

#### Manual updates

```toml
[gpkg]
source = "manual"
```

### Supported sources

| Source | Description |
| :--- | :--- |
| `arch` | Arch Linux package databases |
| `github` | GitHub releases |
| `regex` | Versions extracted from a web page |
| `mozilla-esr` | Mozilla ESR releases |
| `go` | Go releases |
| `sqlite` | SQLite releases |
| `node-lts` | Node.js LTS releases |
| `manual` | Exclude from automatic version discovery |

### Automatic checksums

When locking an update, gpkg-check calculates new SHA-256 checksums
for changed source URLs and fills missing checksums where supported.

Explicit `SKIP` entries remain unchanged. Existing pinned checksums for
unchanged source URLs are preserved.

> [!IMPORTANT]
> A newly calculated checksum identifies the downloaded file.
> Verify upstream authenticity before accepting an unexpected source
> change or checksum mismatch.

### Local development

```bash
./gpkg-check check cmake
./gpkg-check lock cmake
./gpkg-check apply cmake

git diff -- packages/cmake
```

The development checkout and `/var/lib/gpkg/repo` are separate
directories. Running `gpkg-check` edits the development checkout.
Running `gpkg -S` synchronizes the installed package repository.

---

## Continuous Integration

GitHub Actions checks for package updates daily at **04:17 UTC**.
The workflow can also be started manually.

```bash
gh workflow run packages.yml --ref master
```

### Update workflow

1. Discover available upstream versions.
2. Resolve updated sources and checksums.
3. Generate an independent update for each package.
4. Compile gpkg on a fresh runner.
5. Attempt to build and install the updated package.
6. Verify installation results and package metadata.
7. Open an individual pull request for the proposed update.

Packages are tested independently. A failed package does not cancel
the remaining update jobs.

Updates that fail validation or require manual review are submitted
as draft pull requests when the proposal can be generated.

| Workflow | Purpose |
| :--- | :--- |
| `packages.yml` | Schedule version checks and dispatch package updates |
| `test-package.yml` | Build, install, validate and propose individual updates |

---

## Filesystem Layout

```text
/usr/bin/
└── gpkg

/usr/libexec/
├── gpkg-build
└── gpkg-build-gc

/var/lib/gpkg/
├── .base/
├── repo/
└── store/
    ├── .keys/
    ├── .retry/
    ├── <hash>-<package>/
    └── failed-<package>-<id>/

/var/log/gpkg/
├── build.log
└── .sync.log

/var/tmp/
└── gpkg.XXXXXXXX/
```

---

## Roadmap

### Declarative system configuration with Lua

The next goal is to describe a system in Lua and let gpkg work out which
packages to build and install. The example below illustrates the proposed syntax.

```lua
return {
  packages = {
    "firefox",
    "adwaita-icon-theme",
    "xfce4-terminal",
  },
}
```

The current CLI reads Bash Pkgfiles. The Lua
configuration would describe which packages belong on a machine while each
Pkgfile would continue to describe how to build one.
