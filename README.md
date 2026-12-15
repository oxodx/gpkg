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

```bash
gpkg [options] [package]
```

Installing a package is the default operation. Short options can be
combined to perform multiple operations in a single command.

### Operations

| Short | Long | Description |
| :---: | :--- | :--- |
| | | Install the specified package |
| `-S` | `--sync` | Synchronize the package repository |
| `-u` | `--update` | Upgrade installed packages using local recipes |
| `-r` | `--remove` | Remove an installed package |
| `-s` | `--search` | Search available packages or list all |
| `-l` | `--installed` | List installed packages |
| `-Q` | `--info` | Display package information |
| `-g` | `--gc` | Collect obsolete package store entries |

### Options

| Short | Long | Description |
| :---: | :--- | :--- |
| `-n` | `--dry-run` | Preview a transaction without making changes |
| `-y` | `--yes` | Automatically accept confirmation prompts |
| `-f` | `--force` | Force installation while allowing cache reuse |
| `-c` | `--clean` | Bypass the requested package's cached output |
| `-m` | `--with-makedepends` | Install build dependencies on the host |
| `-d` | `--debug` | Preserve temporary build directories on failure |
| `-v` | `--verbose` | Display complete build output |
| `-h` | `--help` | Display the help menu |

### Examples

```bash
# Synchronize the package repository
sudo gpkg -S

# Upgrade installed packages
sudo gpkg -u

# Synchronize and upgrade
sudo gpkg -Su

# Perform an unattended upgrade
sudo gpkg -Suy

# Install a package
sudo gpkg hello

# Synchronize before installing
sudo gpkg -S hello

# Upgrade the system and install a package
sudo gpkg -Su hello

# Retry an installation using cached outputs
sudo gpkg -f hello

# Force a clean rebuild
sudo gpkg -cf hello

# Synchronize and force a clean rebuild
sudo gpkg -Scf hello

# Include build dependencies on the host
sudo gpkg -m hello

# Remove a package
sudo gpkg -r hello

# Search available packages
gpkg -s hello

# List available packages
gpkg -s

# List installed packages
gpkg -l

# Display package information
gpkg -Q hello

# Preview an installation
gpkg -n hello

# Preview available upgrades
gpkg -un

# Preview garbage collection
sudo gpkg -gn

# Run garbage collection
sudo gpkg -g

# Debug an installation
sudo gpkg -dv hello
```

### Synchronization

Repository synchronization and package upgrades are independent
operations.

| Command | Synchronizes | Upgrades |
| :--- | :---: | :---: |
| `gpkg -S` | Yes | No |
| `gpkg -u` | No | Yes |
| `gpkg -Su` | Yes | Yes |
| `gpkg -un` | No | Preview |

The local repository is stored under `/var/lib/gpkg/repo`.

Dry runs always use the local repository and never perform a network
synchronization, even when combined with `-S`.

### Forced installations and clean builds

The `-f` and `-c` flags control separate parts of an installation.

| Command | Force installation | Reuse target cache | Reuse dependency cache |
| :--- | :---: | :---: | :---: |
| `gpkg hello` | No | Yes | Yes |
| `gpkg -f hello` | Yes | Yes | Yes |
| `gpkg -c hello` | No | No | Yes |
| `gpkg -cf hello` | Yes | No | Yes |

Use `-f` to retry an installation or reinstall a package from a valid
cached output.

Use `-c` to request a fresh build of the specified package. An already
installed package still requires `-f`.

Use `-cf` to force a fresh build regardless of installation status.

Neither flag removes existing store entries or cleans the repository.
Dependencies remain eligible for cache restoration in every case.

When combined with `-u`, these flags apply to the explicitly requested
package after the system upgrade pass.

### Transactions

Before installation, gpkg resolves dependencies and displays the
transaction plan.

```text
 Chroot only python                   3.15.3       Stored
 Chroot only ninja                    1.13.2       Stored
 Chroot only meson                    1.12.1       Stored
        Host adwaita-icon-theme       51.0         Build
     Confirm Install adwaita-icon-theme? [y/N]
```

| Destination | Description |
| :--- | :--- |
| `Host` | Selected for installation on the host |
| `Chroot only` | Available inside the build environment |

| Action | Description |
| :--- | :--- |
| `Build` | No matching stored entry was identified during planning |
| `Stored` | A potentially reusable store entry exists |
| `Rebuild` | Cache restoration has been explicitly disabled |
| `Unknown` | The store index could not be fully inspected |

Cache availability is verified during execution. A stored package may
still require rebuilding if its inputs have changed.

### Debugging

By default, gpkg displays the last three lines of build output.

Use `-v` to stream the complete output or `-d` to retain the temporary
build environment when a transaction fails.

```bash
sudo gpkg -dv hello
```

| Path | Purpose |
| :--- | :--- |
| `/var/log/gpkg/build.log` | Latest build log |
| `/var/log/gpkg/.sync.log` | Repository synchronization log |
| `/var/tmp/gpkg.XXXXXX/` | Temporary transaction directory |
| `/var/lib/gpkg/store/` | Persistent package artifacts |

```bash
sudo less /var/log/gpkg/build.log
sudo tail -f /var/log/gpkg/build.log
```

---

## Pkgfile Format

Each recipe lives in `packages/<name>/Pkgfile`. Put metadata before
`build()`. The host reads literal names, versions and dependency arrays.
Bash expands the source expressions inside the chroot.

```bash
name=hello
version=2.12.1
source=("https://ftp.gnu.org/gnu/hello/hello-${version}.tar.gz")
sha256=("SKIP")
depends=()
makedepends=()

build() {
  cd "$SRC/hello-$version"
  ./configure --prefix=/usr
  make -j"$(nproc)"
  make DESTDIR="$PKG" install
}
```

### Sources

`source` accepts a single string or a Bash array. Place local files next to
the Pkgfile and reference them by filename. For a recipe that ships a patch,
use an array.

```bash
source=(
  "https://ftp.gnu.org/gnu/hello/hello-${version}.tar.gz"
  "fix-build.patch"
)
sha256=("SKIP" "SKIP")
```

gpkg copies each input into the build directory and extracts recognized tar
archives there. Local patches are available as `$SRC/fix-build.patch`.
Apply them explicitly in `build()`. Check the archive's top-level directory
before writing the first `cd`, since capitalization matters.

### Source verification

Every Pkgfile must explicitly declare `sha256`.

The checksum is verified after downloading or copying the source
and before extracting its contents.

```bash
source="https://example.org/$name-$version.tar.xz"
sha256="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
```

Replace the example digest with the actual SHA-256 checksum of the
source archive.

Multiple sources require one checksum per entry, in the same order.

```bash
source=(
  "https://example.org/$name-$version.tar.xz"
  "fix-build.patch"
)

sha256=(
  "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
  "SKIP"
)
```

Generate a checksum from a trusted local file using:

```bash
sha256sum hello-2.12.1.tar.gz
```

Whenever possible, compare against a checksum published by the
upstream project.

To explicitly disable verification for a source:

```bash
sha256=SKIP
```

Recipes without source files must also declare `sha256=SKIP`.

| Value | Result |
| :--- | :--- |
| Valid SHA-256 digest | Verify source |
| `SKIP` | Skip verification |
| Missing declaration | Reject |
| Empty declaration | Reject |
| Malformed digest | Reject |
| Checksum mismatch | Reject |
| Incorrect number of checksums | Reject |

> [!WARNING]
> `SKIP` disables source integrity verification for the corresponding
> input. Use it only when you intentionally accept unverified sources.

Source checksums and package store hashes serve separate purposes.
Source checksums validate recipe inputs. Store hashes identify the
resulting build artifacts.

### Dependencies

```bash
depends=(libnotify)
makedepends=(meson ninja)
```

Use package names from the gpkg repository. Put libraries and programs needed
at runtime in `depends`. Put tools needed only to produce the package in
`makedepends`. Dependencies reached exclusively through a build tool stay
inside the chroot by default. If a runtime dependency also needs one of them,
gpkg includes it in the host installation plan.

### Build function

| Variable | Chroot path | Purpose |
| --- | --- | --- |
| `$SRC` | `/gpkg/<name>/build` | Working directory with source copies and extracted trees |
| `$PKG` | `/gpkg/<name>/pkg` | Staging root for the files to install |
| `$HOME` | `/gpkg/<name>/home` | Temporary home for build tools |

Configure the final prefix as `/usr` and stage the installation under
`$PKG`. For example, `$PKG/usr/bin/hello` becomes `out/usr/bin/hello` in
the store and `/usr/bin/hello` on the host when selected for installation.

---

## Package Store

```text
/var/lib/gpkg/store/
├── <sha256>-hello/
│   ├── src/
│   │   └── hello-2.12.1.tar.gz
│   ├── build/
│   │   ├── hello-2.12.1.tar.gz
│   │   └── hello-2.12.1/
│   └── out/
│       └── usr/bin/hello
└── failed-python-<id>/
    ├── src/
    ├── build/
    └── out/
```

`src/` holds the original inputs. `build/` keeps the working tree, including
any object files and logs left by the recipe. `out/` mirrors the staged
installation tree.

### Content-addressed storage

Each successful build receives a SHA-256 digest calculated from its
source files, build artifacts, staged output and saved file permissions.

The terminal displays the first 12 hexadecimal characters of the digest.
The store directory uses the complete 64-character hash.

Completed entries are read-only by default. Files selected for host
installation are copied separately.

Two builds of the same package version can produce different store
entries when their contents differ.

### Build cache

gpkg maintains an index of reusable build outputs inside the package
store.

Cache validation accounts for recipe contents, source inputs, dependency
outputs and build environment information.

```text
      Cached python                   69d234cb4ceb
      Cached ninja                    a717c9c1470e
      Stored meson                    0722f87fdfa3
      Reused adwaita-icon-theme       4f5c21390b8c
        Done Transaction completed successfully.
```

| Status | Description |
| :--- | :--- |
| `Cached` | A verified output was restored without compilation |
| `Stored` | A new build was added to the store |
| `Reused` | A completed build matched an existing store entry |
| `Failed` | An incomplete build was retained for inspection |

A clean build can still produce `Reused` when its resulting contents
match an existing entry.

### Retrying failed transactions

Successful dependencies are stored individually as the transaction
progresses.

If Meson fails after Python and Ninja have successfully built, those
completed dependencies remain available for subsequent attempts.

```bash
sudo gpkg meson
```

gpkg attempts to restore matching dependencies during the next
transaction.

Source downloads may still be required to validate cache inputs.
Retrying a transaction does not resume a failed compiler process.

### Store layout

| Path | Purpose |
| :--- | :--- |
| `store/<hash>-<name>/` | Completed package |
| `store/failed-<name>-<id>/` | Failed build |
| `store/.keys/` | Build cache index |
| `store/.retry/` | Dependency references for retries |
| `store/.pending.*/` | Entries being published |
| `store/.damaged-*/` | Quarantined damaged entries |

### Inspecting a failed build

```bash
sudo less /var/log/gpkg/build.log
sudo find /var/lib/gpkg/store -maxdepth 1 -name 'failed-*'
sudo du -h --max-depth=1 /var/lib/gpkg/store
```

Check the log before starting another build, since gpkg replaces it on the
next transaction. If a download fails, `src/` may contain a partial file
while `build/` and `out/` are still empty. If compilation fails, look in
`build/` for the compiler output and configuration logs.

The store is root-only by default. Removing a package leaves its store
entries intact.

---

## Garbage Collection

Build artifacts accumulate over time. gpkg provides a garbage collector
to reclaim storage occupied by obsolete entries.

### Preview

```bash
sudo gpkg -gn
```

```text
     Collect failed-python-XfdcZlPj
     Collect failed-rustc-a8Fj3kLm
     Dry run Would free ~8.42 GiB.
```

### Collect

```bash
sudo gpkg -g
```

```text
     Collect failed-python-XfdcZlPj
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

Garbage collection operates on the package store. It does not uninstall
packages, remove the repository or delete the base chroot.

Disk usage estimates account for allocated blocks and hard links.
Filesystem snapshots and shared extents may affect the actual space
reclaimed.

Temporary build environments retained using `-d` are outside the store.

> [!IMPORTANT]
> Inspect failed builds before running garbage collection. Their retained
> sources, intermediate objects and diagnostic files may be removed.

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

