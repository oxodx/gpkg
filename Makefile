CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic
PREFIX ?= /usr

.PHONY: all clean install uninstall

all: gpkg

gpkg: main.c
	$(CC) $(CFLAGS) -DHELPER=\"$(PREFIX)/libexec/gpkg-build\" -o $@ $<

install: gpkg
	if [ -z "$(DESTDIR)" ]; then bash ./chroot-build --init; fi
	install -Dm755 gpkg $(DESTDIR)$(PREFIX)/bin/gpkg
	install -Dm755 chroot-build $(DESTDIR)$(PREFIX)/libexec/gpkg-build

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/gpkg
	rm -f $(DESTDIR)$(PREFIX)/libexec/gpkg-build

clean:
	rm -f gpkg
