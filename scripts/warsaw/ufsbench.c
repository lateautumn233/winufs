// Android baseline for the Windows DiskSpd numbers (docs/vhdx-disk-perf.md): O_DIRECT I/O on one file,
// N threads with one request each (queue depth = threads), sequential or random, read or write.
//   aarch64-linux-gnu-gcc -O2 -static -pthread -o ufsbench ufsbench.c
//   ufsbench FILE SIZE_MB BLOCK_KB THREADS SECONDS r|w seq|rand [fsync]
// Writes go to FILE only (created and filled first if shorter than SIZE_MB). Prints MiB/s, IOPS and the
// latency average / p50 / p99 / max in ms.
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAXLAT (1 << 20)

static int fd, writing, random_io, sync_each;
static uint64_t size, block;
static volatile int stop;
static uint64_t seq_next;
static pthread_mutex_t seq_lock = PTHREAD_MUTEX_INITIALIZER;

struct worker {
    pthread_t t;
    uint64_t ios, seed;
    uint32_t *lat_us, nlat;
};

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint64_t rnd(uint64_t *s) {
    *s ^= *s << 13, *s ^= *s >> 7, *s ^= *s << 17;
    return *s;
}

static void *run(void *arg) {
    struct worker *w = arg;
    void *buf;
    uint64_t blocks = size / block;
    if (posix_memalign(&buf, 4096, block)) return NULL;
    memset(buf, 0x5a, block);
    while (!stop) {
        uint64_t off;
        if (random_io) {
            off = rnd(&w->seed) % blocks * block;
        } else {
            pthread_mutex_lock(&seq_lock);
            off = seq_next;
            seq_next = (seq_next + block) % (blocks * block);
            pthread_mutex_unlock(&seq_lock);
        }
        uint64_t t0 = now_ns();
        ssize_t n = writing ? pwrite(fd, buf, block, (off_t)off) : pread(fd, buf, block, (off_t)off);
        if (n != (ssize_t)block) {
            perror(writing ? "pwrite" : "pread");
            exit(1);
        }
        if (writing && sync_each) fdatasync(fd);
        uint64_t us = (now_ns() - t0) / 1000;
        if (w->nlat < MAXLAT) w->lat_us[w->nlat++] = us > 0xffffffffu ? 0xffffffffu : (uint32_t)us;
        w->ios++;
    }
    free(buf);
    return NULL;
}

static int cmp(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

int main(int argc, char **argv) {
    if (argc < 8) {
        fprintf(stderr, "usage: %s FILE SIZE_MB BLOCK_KB THREADS SECONDS r|w seq|rand [fsync]\n", argv[0]);
        return 2;
    }
    size = strtoull(argv[2], NULL, 0) << 20;
    block = strtoull(argv[3], NULL, 0) << 10;
    int threads = atoi(argv[4]), secs = atoi(argv[5]);
    writing = argv[6][0] == 'w';
    random_io = argv[7][0] == 'r';
    sync_each = argc > 8;

    fd = open(argv[1], O_RDWR | O_CREAT | O_DIRECT, 0600);
    if (fd < 0) {
        perror("open");
        return 1;
    }
    struct stat st;
    fstat(fd, &st);
    if ((uint64_t)st.st_size < size) {
        // fill once so reads hit real data and writes overwrite allocated blocks
        void *b;
        if (posix_memalign(&b, 4096, 1 << 20)) return 1;
        memset(b, 0xa5, 1 << 20);
        for (uint64_t o = 0; o < size; o += 1 << 20)
            if (pwrite(fd, b, 1 << 20, (off_t)o) != 1 << 20) {
                perror("fill");
                return 1;
            }
        fsync(fd);
        free(b);
    }

    struct worker *w = calloc((size_t)threads, sizeof(*w));
    for (int i = 0; i < threads; ++i) {
        w[i].seed = 0x9E3779B97F4A7C15ull * (uint64_t)(i + 1);
        w[i].lat_us = malloc(sizeof(uint32_t) * MAXLAT);
        pthread_create(&w[i].t, NULL, run, &w[i]);
    }
    uint64_t t0 = now_ns();
    sleep((unsigned)secs);
    stop = 1;
    uint64_t total = 0, nlat = 0;
    for (int i = 0; i < threads; ++i) {
        pthread_join(w[i].t, NULL);
        total += w[i].ios;
        nlat += w[i].nlat;
    }
    double el = (double)(now_ns() - t0) / 1e9;
    uint32_t *all = malloc(sizeof(uint32_t) * (nlat ? nlat : 1));
    uint64_t k = 0, sum = 0;
    for (int i = 0; i < threads; ++i)
        for (uint32_t j = 0; j < w[i].nlat; ++j) all[k++] = w[i].lat_us[j], sum += w[i].lat_us[j];
    qsort(all, nlat, sizeof(uint32_t), cmp);
    printf("%s %s %lluK x%d: %.1f MiB/s  %.0f IOPS  avg %.3f p50 %.3f p99 %.3f max %.3f ms\n",
           random_io ? "rand" : "seq", writing ? (sync_each ? "write+fdatasync" : "write") : "read",
           (unsigned long long)(block >> 10), threads, (double)total * (double)block / el / 1048576.0,
           (double)total / el, nlat ? (double)sum / (double)nlat / 1000.0 : 0.0,
           nlat ? all[nlat / 2] / 1000.0 : 0.0, nlat ? all[nlat * 99 / 100] / 1000.0 : 0.0,
           nlat ? all[nlat - 1] / 1000.0 : 0.0);
    return 0;
}
