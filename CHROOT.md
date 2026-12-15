# Chroot builds

Run `make` and install as root with `make install`. Install both gpkg and
its helper. Linux must support mount and PID namespaces. The host needs
Bash, GNU coreutils, util-linux and Git for repository synchronization.

Prepare a trusted, root-owned build filesystem at `/var/lib/gpkg/.base`.
Use a clean root matching your target distribution and ABI. For example,
on Arch with arch-install-scripts, as root:

```sh
mkdir -p /var/lib/gpkg/.base
pacstrap -K /var/lib/gpkg/.base base base-devel curl git ca-certificates
```

Include any extra compilers, headers or system libraries your recipes assume.
Ensure /etc/resolv.conf inside the base works independently, /bin/bash
is executable, and /gpkg is unused. Leave the base unmounted from live
/proc, /sys and /dev. Allow space in /var/tmp for a temporary copy and
source builds. A failed chroot setup stops the transaction.

```bash
depends=(runtime-library)
makedepends=(compiler-tool)
```

Use literal package names from the gpkg repository. Keep name and version
literal and place metadata before build(). The host reads declarations
without running Bash. Info displays the raw source expression. Sources are
expanded and fetched inside the chroot.

* `gpkg install app` installs the target and missing runtime dependencies.
  A build tool and its private dependencies stay in the temporary root.
* `gpkg install --with-makedepends app` also installs missing build dependencies.
* `gpkg update` uses the default isolation. Each transaction starts clean,
  including when using the legacy --clean flag.

Existing recipes are unchanged. Entries in depends still count as runtime
requirements. No automatic dependency detection or removal is performed.
The repository of recipes and the latest build log remain on the host.
Source trees, caches and temporary installations are discarded on normal
exit or handled failure. Host-installed dependencies are rebuilt inside
the clean root to make them available there.

Use trusted recipes only. Builds run as UID 65534 with shared networking.
Chroot limits filesystem visibility but does not secure an untrusted
package. Selected staged files are installed as root.
