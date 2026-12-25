ifneq ($(OS),Windows_NT)
    PLAT := $(shell uname -s | tr '[:upper:]' '[:lower:]')
else
    PLAT := win32
endif

SRCDIR ?= src
OBJDIR ?= obj
OUTDIR ?= .

SYSROOT ?= /usr
SYSBIN ?= $(SYSROOT)/bin

ifneq ($(DEBUG),y)
    OBJDIR := $(OBJDIR)/release
else
    OBJDIR := $(OBJDIR)/debug
    ifeq ($(ASAN),y)
        OBJDIR := $(OBJDIR)_asan
    endif
endif
OBJDIR := $(OBJDIR)/$(PLAT)

SOURCES := $(wildcard $(SRCDIR)/*.c)
OBJECTS := $(patsubst $(SRCDIR)/%.c,$(OBJDIR)/%.o,$(SOURCES))

ifeq ($(PLAT),win32)
    BIN_SUF := .exe
else
    BIN_SUF :=
endif
BIN := $(OUTDIR)/fabricate$(BIN_SUF)

CC ?= gcc
LD := $(CC)
_CC := $(TOOLCHAIN)$(CC)
_LD := $(TOOLCHAIN)$(LD)

_CFLAGS := $(CFLAGS) -std=c99 -Wall -Wextra -Wuninitialized -Wundef
_CPPFLAGS := $(CPPFLAGS) -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
_LDFLAGS := $(LDFLAGS)
_LDLIBS := $(LDLIBS)

ifneq ($(DEBUG),y)
    _CPPFLAGS += -DNDEBUG
else
    _CFLAGS += -g -Wdouble-promotion
    O ?= g
    ifeq ($(ASAN),y)
        _CFLAGS += -fsanitize=address -fno-omit-frame-pointer
        _LDFLAGS += -fsanitize=address
    endif
endif
_CFLAGS += -O$(O)

.SECONDEXPANSION:

define mkdir
if [ ! -d '$(1)' ]; then echo 'Creating $(1)/...'; mkdir -p '$(1)'; fi; true
endef
define rm
if [ -e '$(1)' -o -L '$(1)' ]; then echo 'Removing $(1)...'; rm -f '$(1)'; fi; true
endef
define rmdir
if [ -d '$(1)' ]; then echo 'Removing $(1)/...'; rm -rf '$(1)'; fi; true
endef

deps.filter := %.c %.h
deps.option := -MM
define deps
$$(filter $$(deps.filter),,$$(shell $(_CC) $(CFLAGS) $(CPPFLAGS) -E $(deps.option) $(1)))
endef

build: $(BIN)
	@:

$(OUTDIR) $(OBJDIR):
	@$(call mkdir,$@)

$(OBJDIR)/%.o: $(SRCDIR)/%.c $(call deps,$(SRCDIR)/%.c) | $(OBJDIR)
	@echo Compiling $<...
	@$(_CC) -c $(_CFLAGS) $(_CPPFLAGS) $< -o $@
	@echo Compiled $<

$(BIN): $(OBJECTS) | $(OUTDIR)
	@echo Linking $@...
	@$(_LD) $(_LDFLAGS) $^ $(_LDLIBS) -o $@
	-@cd -- $(OUTDIR); [ -e fab$(BIN_SUF) -o -L fab$(BIN_SUF) ] || ln -s -- fabricate$(BIN_SUF) fab$(BIN_SUF)
	@echo Linked $@

clean:
	@$(call rmdir,$(OBJDIR))

distclean: clean
	@$(call rm,$(BIN))
	-@$(call rm,fab$(BIN_SUF))

.PHONY: build clean distclean
