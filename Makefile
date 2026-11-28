# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Walter Dal Mut
#
# Honours CC, CFLAGS, LDFLAGS, DESTDIR and PREFIX, so Buildroot, Yocto and a
# plain cross build all use it the same way:
#
#   make
#   make check
#   make CC=aarch64-linux-gnu-gcc
#   make DESTDIR=/tmp/root PREFIX=/usr install

CC      ?= cc
CFLAGS  ?= -O2
PREFIX  ?= /usr/local
INSTALL ?= install

override CFLAGS += -std=c99 -Wall -Wextra -Werror

all: som-id

som-id: src/main.c src/som_id.c src/som_id.h
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ src/main.c src/som_id.c $(LDFLAGS)

tests/test: tests/test.c src/som_id.c src/som_id.h
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test.c src/som_id.c $(LDFLAGS)

test: tests/test
	./tests/test

check: test som-id
	./tests/test-cli.sh .

install: som-id
	$(INSTALL) -D -m 0755 som-id $(DESTDIR)$(PREFIX)/bin/som-id

clean:
	rm -f som-id tests/test

.PHONY: all test check install clean
