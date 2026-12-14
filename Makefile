SDK ?= $(firstword $(wildcard $(HOME)/crosvm/win3d/.cache/kmd/sdk-*-arm64))
VERSION ?= $(shell cat "$(SDK)/sdk-version" 2>/dev/null)
INC := $(SDK)/Include/$(VERSION)
LLVM ?= -21
SOURCES := $(wildcard src/*.c)
HEADERS := $(wildcard include/*.h src/*.h src/platform/*.h)
OBJECTS := $(patsubst src/%.c,out/arm64/%.obj,$(SOURCES))

.PHONY: test driver
test: out/host-test
	./out/host-test

out/host-test: tests/uke_ufs_host_test.c src/uke_ufs_codec.c src/uke_ufs_crypto.c src/uke_ufs_scm.c src/uke_ufs_ice.c src/uke_ufs_handoff.c src/uke_ufs_vlun.c $(HEADERS)
	mkdir -p out
	$(CC) -std=c11 -Wall -Wextra -Werror $(filter %.c,$^) -o $@

driver: out/arm64/winufs.sys
	llvm-readobj$(LLVM) --coff-imports $< > out/arm64/imports.txt
	test "$$(awk '/Name:/ {print tolower($$2)}' out/arm64/imports.txt)" = storport.sys

out/arm64/%.obj: src/%.c $(HEADERS)
	mkdir -p out/arm64
	clang$(LLVM) --target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility \
	  -ffreestanding -O2 -fno-stack-protector -ivfsoverlay "$(SDK)/vfs-overlay.json" \
	  -isystem "$(INC)/km" -isystem "$(INC)/shared" -isystem "$(INC)/km/crt" \
	  -D_ARM64_ -DARM64 -DUKE_KERNEL_BUILD=1 -DNTDDI_VERSION=0x0A00000C \
	  -D_WIN32_WINNT=0x0A00 -c $< -o $@

out/arm64/winufs.sys: $(OBJECTS)
	lld-link$(LLVM) /driver /subsystem:native /entry:DriverEntry /nodefaultlib \
	  /integritycheck /out:$@ $^ "$(SDK)/Lib/$(VERSION)/km/arm64/storport.lib"
