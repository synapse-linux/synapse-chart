# SPDX-License-Identifier: GPL-3.0-or-later
CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
LIBDIR ?= $(PREFIX)/lib
BUILD_DIR ?= build
VERSION := 0.1.0-alpha.1

BASE_CPPFLAGS = -D_FORTIFY_SOURCE=3 -DSYNAPSE_CHART_VERSION='"$(VERSION)"'
BASE_CFLAGS = -O2 -g -std=c17 -Wall -Wextra -Wpedantic -Werror -fstack-protector-strong -fPIE -march=x86-64 -mtune=generic
BASE_LDFLAGS = -Wl,-z,relro,-z,now -pie
PKGS = json-c libarchive libcrypto ncursesw
MATH_LIBS = -lm

CORE_ROOT ?=
ifeq ($(strip $(CORE_ROOT)),)
CORE_CFLAGS = $(shell $(PKG_CONFIG) --cflags synapse-core)
CORE_LIBS = $(shell $(PKG_CONFIG) --libs synapse-core)
TEST_ENV =
else
CORE_CFLAGS = -I$(CORE_ROOT)$(PREFIX)/include
CORE_LIBS = -L$(CORE_ROOT)$(LIBDIR) -lsynapse-core
TEST_ENV = LD_LIBRARY_PATH=$(CORE_ROOT)$(LIBDIR)
endif
CORE_REPRO_FLAGS = $(if $(strip $(CORE_ROOT)),-ffile-prefix-map=$(abspath $(CORE_ROOT))=core \
	-fdebug-prefix-map=$(abspath $(CORE_ROOT))=core \
	-fmacro-prefix-map=$(abspath $(CORE_ROOT))=core,)

CPPFLAGS ?=
CFLAGS ?=
LDFLAGS ?=
LDLIBS ?=
SOURCES = src/main.c src/model.c src/dsl.c src/knowledge.c src/scene.c src/render.c src/tui.c
OBJECTS = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SOURCES))
TARGET = $(BUILD_DIR)/synapse-chart
REPRO_FLAGS = -ffile-prefix-map=$(abspath $(BUILD_DIR))=build \
	-fdebug-prefix-map=$(abspath $(BUILD_DIR))=build \
	-fmacro-prefix-map=$(abspath $(BUILD_DIR))=build \
	-ffile-prefix-map=$(CURDIR)=. -fdebug-prefix-map=$(CURDIR)=. -fmacro-prefix-map=$(CURDIR)=.

.PHONY: all clean test install
all: $(TARGET)

$(BUILD_DIR):
	install -d -m 0755 "$@"

$(BUILD_DIR)/%.o: src/%.c src/chart_internal.h | $(BUILD_DIR)
	$(CC) $(BASE_CPPFLAGS) $(CPPFLAGS) $(BASE_CFLAGS) $(CFLAGS) $(REPRO_FLAGS) \
		$(CORE_REPRO_FLAGS) $(CORE_CFLAGS) $(shell $(PKG_CONFIG) --cflags $(PKGS)) -c -o "$@" "$<"

$(TARGET): $(OBJECTS)
	$(CC) -o "$@" $(OBJECTS) $(BASE_LDFLAGS) $(LDFLAGS) $(CORE_LIBS) \
		$(shell $(PKG_CONFIG) --libs $(PKGS)) $(MATH_LIBS) $(LDLIBS)

test: $(TARGET)
	$(TEST_ENV) ./tests/run.sh "$(abspath $(TARGET))"

install: $(TARGET)
	install -D -m 0755 "$(TARGET)" "$(DESTDIR)$(BINDIR)/synapse-chart"
	install -D -m 0644 data/org.synapse.Chart.desktop "$(DESTDIR)$(DATADIR)/applications/org.synapse.Chart.desktop"
	install -D -m 0644 data/application-vnd.synapse.chart.xml "$(DESTDIR)$(DATADIR)/mime/packages/application-vnd.synapse.chart.xml"
	install -D -m 0644 README.md "$(DESTDIR)$(DATADIR)/doc/synapse-chart/README.md"
	install -D -m 0644 CHANGELOG.md "$(DESTDIR)$(DATADIR)/doc/synapse-chart/CHANGELOG.md"
	install -D -m 0644 docs/architecture.md "$(DESTDIR)$(DATADIR)/doc/synapse-chart/architecture.md"
	install -D -m 0644 docs/json-contracts.md "$(DESTDIR)$(DATADIR)/doc/synapse-chart/json-contracts.md"
	install -D -m 0644 docs/provenance.md "$(DESTDIR)$(DATADIR)/doc/synapse-chart/provenance.md"
	install -D -m 0644 docs/PROVENANCE.lock.json "$(DESTDIR)$(DATADIR)/doc/synapse-chart/PROVENANCE.lock.json"
	install -D -m 0644 LICENSE "$(DESTDIR)$(DATADIR)/licenses/synapse-chart/LICENSE"

clean:
	rm -rf "$(BUILD_DIR)"
