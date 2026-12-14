// SPDX-License-Identifier: MIT
/*
 * Android (root): put a VHDX on /data as a pinned f2fs file, for booting Windows from it with in-place writes.
 *   vhdxput SRC DST
 * DST new: created, pinned (F2FS_IOC_SET_PIN_FILE, so f2fs GC never moves its blocks), fallocated to SRC's
 * size, then SRC is copied into it. DST existing: must be pinned and exactly SRC's size; overwritten in place
 * (never truncated, so it keeps its blocks). Prints the extent count (FIEMAP) at the end.
 * Build: $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android30-clang -O2 -static vhdxput.c -o vhdxput
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fiemap.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define F2FS_IOC_SET_PIN_FILE _IOW(0xf5, 13, uint32_t)
#define CHUNK (4u << 20)

static int die(const char *what) {
    fprintf(stderr, "vhdxput: %s: %s\n", what, strerror(errno));
    return 1;
}

int main(int argc, char **argv) {
    struct stat ss, ds;
    uint32_t pin = 1;
    int flags = 0;
    char *buf;
    int src, dst, fresh = 0;
    off_t off = 0;

    if (argc != 3) {
        fprintf(stderr, "usage: vhdxput SRC DST\n");
        return 2;
    }
    src = open(argv[1], O_RDONLY);
    if (src < 0 || fstat(src, &ss)) return die(argv[1]);
    if (ss.st_size <= 0 || ss.st_size % 4096) {
        fprintf(stderr, "vhdxput: %s: size %lld is not a multiple of 4096\n", argv[1], (long long)ss.st_size);
        return 1;
    }
    dst = open(argv[2], O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (dst >= 0) {
        fresh = 1;
        if (ioctl(dst, F2FS_IOC_SET_PIN_FILE, &pin)) return die("pin");
        if (fallocate(dst, 0, 0, ss.st_size)) return die("fallocate");
    } else {
        if (errno != EEXIST) return die(argv[2]);
        dst = open(argv[2], O_WRONLY);   /* no O_TRUNC: the blocks must stay */
        if (dst < 0 || fstat(dst, &ds)) return die(argv[2]);
        if (ds.st_size != ss.st_size) {
            fprintf(stderr, "vhdxput: %s has %lld bytes, %s %lld: delete it first\n", argv[2],
                    (long long)ds.st_size, argv[1], (long long)ss.st_size);
            return 1;
        }
    }
    /* f2fs reports a pinned file as NOCOW; F2FS_IOC_GET_PIN_FILE returns the GC failure count (0 when fresh) */
    if (ioctl(dst, FS_IOC_GETFLAGS, &flags)) return die("getflags");
    if (!(flags & FS_NOCOW_FL)) {
        fprintf(stderr, "vhdxput: %s is not pinned\n", argv[2]);
        return 1;
    }
    buf = malloc(CHUNK);
    if (!buf) return die("malloc");
    while (off < ss.st_size) {
        ssize_t n = pread(src, buf, CHUNK, off), w;
        if (n <= 0) return die("read");
        w = pwrite(dst, buf, (size_t)n, off);
        if (w != n) return die("write");
        off += n;
        if ((off & ((1 << 30) - 1)) == 0) fprintf(stderr, "%lld MiB\n", (long long)(off >> 20));
    }
    if (fsync(dst)) return die("fsync");
    {
        struct fiemap fm;
        memset(&fm, 0, sizeof(fm));
        fm.fm_length = FIEMAP_MAX_OFFSET;
        fm.fm_flags = FIEMAP_FLAG_SYNC;
        if (ioctl(dst, FS_IOC_FIEMAP, &fm) == 0)
            printf("%s: %lld bytes, %s, pinned, %u extents\n", argv[2], (long long)ss.st_size,
                   fresh ? "new" : "rewritten in place", fm.fm_mapped_extents);
    }
    close(dst);
    close(src);
    return 0;
}
