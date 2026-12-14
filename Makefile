CC=gcc
CFLAGS=-O2 -Wall -Wextra -Wpedantic
PREFIX=/usr/local

.PHONY: all clean install uninstall

all: gpkg

gpkg: main.c
	$(CC) $(CFLAGS) -o $@ $<

install: gpkg
	install -Dm755 gpkg $(DESTDIR)$(PREFIX)/bin/gpkg

uninstall:
	rm -rf $(DESTDIR)$(PREFIX)/bin/gpkg

clean:
	rm -f gpkg
