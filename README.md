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
`/usr/libexec/gpkg-build`. A direct `sudo make install` also initializes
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
gpkg [options] [package]
```

Installation is the default operation. Short options can be combined
into a single argument.

### Operations

| Short | Long | Description |
| --- | --- | --- |
| | | Install the specified package |
| `-S` | `--sync` | Synchronize the package database |
| `-u` | `--update` | Upgrade installed packages using local recipes |
| `-r` | `--remove` | Remove an installed package |
| `-s` | `--search` | Search or list available packages |
| `-l` | `--installed` | List installed packages |
| `-Q` | `--info` | Show package information |
| `-h` | `--help` | Display available operations and options |

### Options

| Short | Long | Description |
| --- | --- | --- |
| `-d` | `--debug` | Preserve failed build environments |
| `-f` | `--force` | Force recompilation of the named package |
| `-m` | `--with-makedepends` | Install build dependencies on the host |
| `-n` | `--dry-run` | Preview changes using cached recipes |
| `-v` | `--verbose` | Stream full build output |
| `-y` | `--yes` | Automatically accept confirmation prompts |

### Examples

```bash
# Synchronize the package database
sudo gpkg -S

# Synchronize and upgrade the system
sudo gpkg -Su

# Perform an unattended system upgrade
sudo gpkg -Suy

# Install a package
sudo gpkg firefox

# Synchronize before installing
sudo gpkg -S firefox

# Upgrade the system and install a package
sudo gpkg -Su firefox

# Force recompilation
sudo gpkg -f firefox

# Install build dependencies on the host
sudo gpkg -m firefox

# Remove a package
sudo gpkg -r firefox

# Search available packages
gpkg -s firefox

# List all available packages
gpkg -s

# List installed packages
gpkg -l

# Display package information
gpkg -Q firefox

# Preview an installation
gpkg -n firefox

# Preview available upgrades
gpkg -un

# Debug an installation with verbose output
sudo gpkg -dv firefox
```

### Synchronization

Repository synchronization is explicit. gpkg uses the locally available
package database for all operations unless `-S` is specified.

The package database resides in `/var/lib/gpkg/repo`.

| Command | Behavior |
| --- | --- |
| `gpkg -S` | Synchronize the package database |
| `gpkg -u` | Upgrade using local recipes |
| `gpkg -Su` | Synchronize and upgrade |
| `gpkg -Suy` | Synchronize and upgrade without confirmation |
| `gpkg firefox` | Install using local recipes |
| `gpkg -S firefox` | Synchronize and install Firefox |
| `gpkg -u firefox` | Upgrade and install Firefox using local recipes |
| `gpkg -Su firefox` | Synchronize, upgrade and install Firefox |
| `gpkg -un` | Preview available upgrades |
| `gpkg -Sun` | Preview upgrades without synchronizing or modifying the system |

On a fresh installation, initialize the package database with:

```bash
sudo gpkg -S
```

Subsequent installations, upgrades and searches use the existing
database without automatically refreshing it.

```bash
# Refresh repository metadata
sudo gpkg -S

# Inspect available upgrades
gpkg -un

# Perform upgrades
sudo gpkg -u
```

Alternatively, combine synchronization and upgrades into a single
operation:

```bash
sudo gpkg -Su
```

Installing packages may still require network access to download
upstream sources. Repository synchronization and source fetching
are independent operations.

### Transactions

Before installation, gpkg resolves runtime and build dependencies and
displays the resulting transaction.

```text
 Chroot only python                   3.15.3
 Chroot only ninja                    1.13.2
 Chroot only meson                    1.12.1
        Host adwaita-icon-theme       51.0
     Confirm Install adwaita-icon-theme? [y/N]
```

| Target | Description |
| --- | --- |
| `Host` | Package files will be installed on the host |
| `Chroot only` | Package is available inside the build environment and retained in the store |

Build dependencies remain isolated by default. Passing `-m` explicitly
includes them in the host installation for the named package.

### Debugging

```bash
sudo gpkg -dv python
sudo less /var/log/gpkg/build.log
sudo ls /var/lib/gpkg/store
```

The `-v` option streams compilation output directly to the terminal.
The `-d` option preserves the temporary build directory when a transaction
fails. Private mounts are released when the build environment exits.

Failed package artifacts are also retained in the package store.

---

## Pkgfile Format

Each recipe lives in `packages/<name>/Pkgfile`. Put metadata before
`build()`. The host reads literal names, versions and dependency arrays.
Bash expands the source expressions inside the chroot.

```bash
name=hello
version=2.12.1
source=("https://ftp.gnu.org/gnu/hello/hello-${version}.tar.gz")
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
```

gpkg copies each input into the build directory and extracts recognized tar
archives there. Local patches are available as `$SRC/fix-build.patch`.
Apply them explicitly in `build()`. Check the archive's top-level directory
before writing the first `cd`, since capitalization matters.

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

gpkg computes a SHA-256 digest over a sorted archive of all three directories
with normalized timestamps and ownership. The terminal shows the first 12
hexadecimal characters. The directory name uses all 64.

A change to a build artifact can produce a new entry even when the version
and installed binary stay the same. `Reused` means gpkg found an identical
entry **after** building. Completed entries are read-only by default.
The host receives separate copies of the staged files.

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
entries intact. Budget space for build dependencies and failed attempts too.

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

