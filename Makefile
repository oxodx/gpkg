CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic
PREFIX ?= /usr

LUA = .gpkg-lua-5.4.8
LUA_SHA = 4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae

.PHONY: all clean install uninstall

all: gpkg $(LUA)

gpkg: main.c
	$(CC) $(CFLAGS) -DHELPER=\"$(PREFIX)/libexec/gpkg-build\" -o $@ $<

$(LUA):
	@echo "Bootstrapping Lua 5.4.8"
	@set -eu; \
	d=$$(mktemp -d .lua-build.XXXXXXXX); \
	trap 'rm -rf "$$d"' EXIT; \
	curl -fsSL --retry 3 \
	    https://www.lua.org/ftp/lua-5.4.8.tar.gz \
	    -o "$$d/lua.tgz"; \
	echo "$(LUA_SHA)  $$d/lua.tgz" | sha256sum -c -; \
	tar -xzf "$$d/lua.tgz" -C "$$d" --strip-components=1; \
	$(MAKE) -C "$$d/src" CC="$(CC)" MYCFLAGS=-DLUA_USE_POSIX lua; \
	mv "$$d/src/lua" "$@"

install: gpkg $(LUA)
	if [ -z "$(DESTDIR)" ]; then bash ./chroot-build --init; fi
	install -Dm755 $(LUA) $(DESTDIR)$(PREFIX)/libexec/gpkg-build-lua
	install -Dm755 gpkg $(DESTDIR)$(PREFIX)/bin/gpkg
	install -Dm755 chroot-build $(DESTDIR)$(PREFIX)/libexec/gpkg-build
	install -Dm644 gpkg-gc.py $(DESTDIR)$(PREFIX)/libexec/gpkg-build-gc
	install -Dm644 gpkg-config.lua $(DESTDIR)$(PREFIX)/libexec/gpkg-build-config.lua

	install -Dm644 gpkg-profiles.py $(DESTDIR)$(PREFIX)/libexec/gpkg-build-profiles

	install -Dm644 gpkg-system.py $(DESTDIR)$(PREFIX)/libexec/gpkg-build-system

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/libexec/gpkg-build-system
	rm -f $(DESTDIR)$(PREFIX)/libexec/gpkg-build-profiles
	rm -f $(DESTDIR)$(PREFIX)/libexec/gpkg-build-lua
	rm -f $(DESTDIR)$(PREFIX)/libexec/gpkg-build-config.lua
	rm -f $(DESTDIR)$(PREFIX)/bin/gpkg
	rm -f $(DESTDIR)$(PREFIX)/libexec/gpkg-build $(DESTDIR)$(PREFIX)/libexec/gpkg-build-gc

clean:
	rm -f gpkg $(LUA)
