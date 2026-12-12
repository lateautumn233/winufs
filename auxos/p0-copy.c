// SPDX-License-Identifier: MIT
#include <auxinstall/crypto-params.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <unistd.h>

#define TMPFS_TYPE 0x01021994
#define IMAGE "rescue.img"
static unsigned char buffer[65536];

static int copy_image(int in, int out, off_t size)
{
    while (size > 0) {
        size_t want = size < (off_t)sizeof(buffer) ? (size_t)size : sizeof(buffer);
        ssize_t n = read(in, buffer, want);
        if (n <= 0) return -1;
        for (ssize_t done = 0; done < n;) {
            ssize_t wrote = write(out, buffer + done, (size_t)(n - done));
            if (wrote <= 0) return -1;
            done += wrote;
        }
        size -= n;
    }
    return read(in, buffer, 1) == 0 ? 0 : -1;
}

static int verify(int fd, off_t size, const char *expected)
{
    struct aux_install_sha256 ctx;
    unsigned char hash[32];
    char hex[65];
    if (lseek(fd, 0, SEEK_SET) != 0) return -1;
    aux_install_sha256_init(&ctx);
    for (;;) {
        ssize_t n = read(fd, buffer, sizeof(buffer));
        if (n < 0 || n > size) return -1;
        if (!n) break;
        if (aux_install_sha256_update(&ctx, buffer, (size_t)n)) return -1;
        size -= n;
    }
    aux_install_sha256_final(&ctx, hash);
    for (unsigned i = 0; i < sizeof(hash); ++i)
        snprintf(hex + 2*i, 3, "%02x", (unsigned)hash[i]);
    return size == 0 && !strcmp(hex, expected) ? 0 : -1;
}

int main(int argc, char **argv)
{
    struct stat st;
    struct statfs fs;
    int in = -1, dir = -1, out = -1, result = 1;
    if (argc != 4 || strlen(argv[3]) != 64) {
        fprintf(stderr, "usage: p0-copy SOURCE PRIVATE_TMPFS_DIR SHA256\n");
        return 2;
    }
    in = open(argv[1], O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (in < 0 || fstat(in, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        fprintf(stderr, "P0: expected a readable regular image\n");
        goto cleanup;
    }
    dir = open(argv[2], O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (dir < 0 || fstatfs(dir, &fs) || fs.f_type != TMPFS_TYPE ||
        fs.f_bsize <= 0 || (uint64_t)st.st_size > (uint64_t)fs.f_bavail * fs.f_bsize) {
        fprintf(stderr, "P0: destination must be tmpfs with sufficient space\n");
        goto cleanup;
    }
    out = openat(dir, IMAGE, O_CREAT | O_EXCL | O_RDWR | O_NOFOLLOW, 0600);
    if (out < 0) {
        fprintf(stderr, "P0: cannot create a new RAM image\n");
        goto cleanup;
    }
    if (copy_image(in, out, st.st_size) || verify(out, st.st_size, argv[3])) {
        fprintf(stderr, "P0: copy or RAM readback failed\n");
        goto cleanup;
    }
    result = 0;
cleanup:
    if (in >= 0) close(in);
    if (out >= 0) {
        if (close(out)) result = 1;
        if (result && unlinkat(dir, IMAGE, 0)) perror("remove incomplete RAM image");
    }
    if (dir >= 0) close(dir);
    if (!result) printf("P0: RAM readback verified %s/" IMAGE "\n", argv[2]);
    return result;
}
