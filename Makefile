CXXFLAGS ?= -O2 -Wall -Wno-misleading-indentation
LDLIBS ?= -llz4 -lz
PREFIX ?= $(HOME)/.local

git-ever: $(wildcard src/*)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++20 -pthread src/git-ever.cpp -o $@ $(LDFLAGS) $(LDLIBS)

install: git-ever
	mkdir -p $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/man/man1
	install git-ever $(DESTDIR)$(PREFIX)/bin/git-ever
	install -m 644 man/git-ever.1 $(DESTDIR)$(PREFIX)/share/man/man1/git-ever.1

.PHONY: install
