// SPDX-License-Identifier: MIT
/*
 * WinPE write test of a VHDX on the winufs userdata disk (docs/vhdx-write-plan.md, step 2):
 *   vhdxw list                         every \\.\PhysicalDriveN: INQUIRY vendor/product, size
 *   vhdxw fill DEVICE OFFMB LENMB SEED write the pattern, flush, read back and compare
 *   vhdxw verify DEVICE OFFMB LENMB SEED read and compare only
 *   vhdxw guard VLUNDEVICE [LUN]       writes just outside the winufs writable ranges (VPD 0xC2) must fail with
 *                                      DATA PROTECT; each block is read first and written back unchanged, so
 *                                      even a write that got through would leave the medium as it was. Use the
 *                                      adapter (\\.\Scsi0: and the virtual LUN): disk.sys refuses pass-through
 *                                      writes over a mounted volume before they reach the miniport
 * Pattern: the 64-bit little-endian word at disk byte offset o is (o / 8) * 0x9E3779B97F4A7C15 ^ SEED.
 * No CRT: aarch64-w64-mingw32-clang -O2 -nostdlib -ffreestanding -fno-builtin -e mainCRTStartup vhdxw.c -lkernel32 -o vhdxw.exe
 */
#include <windows.h>
#include <winioctl.h>
#include <ntddscsi.h>
#include <stddef.h>

#define CHUNK (1u << 20)

static HANDLE out;
static UCHAR lun;

static void put(const char* s) {
    DWORD n = 0, len = 0;
    while (s[len]) len++;
    WriteFile(out, s, len, &n, NULL);
}

static void hex(unsigned long long v, int digits) {
    char b[17];
    for (int i = digits - 1; i >= 0; --i) {
        b[i] = "0123456789abcdef"[v & 15];
        v >>= 4;
    }
    b[digits] = 0;
    put(b);
}

static void dec(unsigned long long v) {
    char b[21];
    int i = 20;
    b[i] = 0;
    do {
        b[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    put(b + i);
}

static void fail(const char* what) {
    put(what);
    put(" failed ");
    hex(GetLastError(), 8);
    put("\r\n");
    ExitProcess(1);
}

static int split(wchar_t* cmd, wchar_t** argv, int max) {
    int argc = 0;
    while (*cmd && argc < max) {
        while (*cmd == L' ' || *cmd == L'\t') *cmd++ = 0;
        if (!*cmd) break;
        if (*cmd == L'"') {
            argv[argc++] = ++cmd;
            while (*cmd && *cmd != L'"') cmd++;
            if (*cmd) *cmd++ = 0;
        } else {
            argv[argc++] = cmd;
            while (*cmd && *cmd != L' ' && *cmd != L'\t') cmd++;
        }
    }
    return argc;
}

static unsigned long long num(const wchar_t* s) {
    unsigned long long v = 0;
    if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) {
        for (s += 2; *s; ++s) {
            wchar_t c = *s;
            int d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 :
                    c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
            if (d < 0) break;
            v = v << 4 | (unsigned)d;
        }
        return v;
    }
    for (; *s >= L'0' && *s <= L'9'; ++s) v = v * 10 + (unsigned)(*s - L'0');
    return v;
}

static HANDLE open_disk(const wchar_t* name, DWORD flags) {
    return CreateFileW(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                       flags, NULL);
}

struct req {
    SCSI_PASS_THROUGH spt;
    UCHAR sense[32];
    UCHAR data[2 * 4096];
};

/* SCSI pass-through; returns the sense key (0 = good), or -1 when the ioctl itself failed */
static int scsi(HANDLE h, struct req* r, const UCHAR* cdb, UCHAR n, int dataOut, ULONG len) {
    DWORD got = 0;
    for (unsigned i = 0; i < offsetof(struct req, data); ++i) ((UCHAR*)r)[i] = 0;
    r->spt.Length = sizeof(r->spt);
    r->spt.Lun = lun;
    r->spt.CdbLength = n;
    for (UCHAR i = 0; i < n; ++i) r->spt.Cdb[i] = cdb[i];
    r->spt.SenseInfoLength = sizeof(r->sense);
    r->spt.DataIn = dataOut ? SCSI_IOCTL_DATA_OUT : SCSI_IOCTL_DATA_IN;
    r->spt.DataTransferLength = len;
    r->spt.TimeOutValue = 10;
    r->spt.DataBufferOffset = offsetof(struct req, data);
    r->spt.SenseInfoOffset = offsetof(struct req, sense);
    if (!DeviceIoControl(h, IOCTL_SCSI_PASS_THROUGH, r, sizeof(*r), r, sizeof(*r), &got, NULL)) return -1;
    if (r->spt.ScsiStatus == 0) return 0;
    return (r->sense[2] & 0xF) ? (r->sense[2] & 0xF) : 0x10 | r->spt.ScsiStatus;
}

static ULONG be32(const UCHAR* p) { return (ULONG)p[0] << 24 | (ULONG)p[1] << 16 | (ULONG)p[2] << 8 | p[3]; }
static ULONGLONG be64(const UCHAR* p) { return (ULONGLONG)be32(p) << 32 | be32(p + 4); }

static void list(void) {
    static struct req r;
    static const UCHAR inq[6] = {0x12, 0, 0, 0, 36, 0};
    for (int i = 0; i < 16; ++i) {
        wchar_t name[] = L"\\\\.\\PhysicalDrive00";
        DISK_GEOMETRY_EX g;
        DWORD got = 0;
        HANDLE h;
        name[17] = (wchar_t)(L'0' + i / 10);
        name[18] = (wchar_t)(L'0' + i % 10);
        if (i < 10) {
            name[17] = (wchar_t)(L'0' + i);
            name[18] = 0;
        }
        h = open_disk(name, 0);
        if (h == INVALID_HANDLE_VALUE) continue;
        put("PhysicalDrive");
        dec((unsigned)i);
        if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &g, sizeof(g), &got, NULL)) {
            put(" ");
            dec((unsigned long long)g.DiskSize.QuadPart >> 20);
            put(" MiB sector ");
            dec(g.Geometry.BytesPerSector);
        }
        if (scsi(h, &r, inq, 6, 0, 36) == 0) {
            char id[25];
            for (int j = 0; j < 24; ++j) id[j] = (char)(r.data[8 + j] >= 32 && r.data[8 + j] < 127 ? r.data[8 + j] : '.');
            id[24] = 0;
            put(" '");
            put(id);
            put("'");
        }
        put("\r\n");
        CloseHandle(h);
    }
}

static void pattern(ULONGLONG* p, ULONGLONG offset, ULONG bytes, ULONGLONG seed) {
    for (ULONG i = 0; i < bytes / 8; ++i) p[i] = (offset / 8 + i) * 0x9E3779B97F4A7C15ull ^ seed;
}

static void fill(const wchar_t* dev, ULONGLONG offMb, ULONGLONG lenMb, ULONGLONG seed, int write) {
    ULONGLONG* buf = VirtualAlloc(NULL, 2 * CHUNK, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    ULONGLONG* want = buf + CHUNK / 8;
    HANDLE h = open_disk(dev, FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH);
    ULONGLONG bad = 0, firstBad = ~0ull;
    DWORD n = 0;
    LARGE_INTEGER pos;
    if (!buf) fail("alloc");
    if (h == INVALID_HANDLE_VALUE) fail("open");
    if (write) {
        for (ULONGLONG m = 0; m < lenMb; ++m) {
            ULONGLONG o = (offMb + m) << 20;
            pattern(buf, o, CHUNK, seed);
            pos.QuadPart = (LONGLONG)o;
            if (!SetFilePointerEx(h, pos, NULL, FILE_BEGIN) || !WriteFile(h, buf, CHUNK, &n, NULL) || n != CHUNK) {
                put("write at MiB ");
                dec(offMb + m);
                put(" ");
                fail("write");
            }
        }
        if (!FlushFileBuffers(h)) fail("flush");
        put("wrote ");
        dec(lenMb);
        put(" MiB, flushed\r\n");
    }
    for (ULONGLONG m = 0; m < lenMb; ++m) {
        ULONGLONG o = (offMb + m) << 20;
        pos.QuadPart = (LONGLONG)o;
        if (!SetFilePointerEx(h, pos, NULL, FILE_BEGIN) || !ReadFile(h, buf, CHUNK, &n, NULL) || n != CHUNK) fail("read");
        pattern(want, o, CHUNK, seed);
        for (ULONG i = 0; i < CHUNK / 8; ++i) {
            if (buf[i] != want[i]) {
                if (firstBad == ~0ull) firstBad = o + 8ull * i;
                bad++;
            }
        }
    }
    put("verify ");
    dec(lenMb);
    put(" MiB: ");
    if (bad) {
        dec(bad);
        put(" words differ, first at byte ");
        dec(firstBad);
        put("\r\n");
        ExitProcess(1);
    }
    put("all equal\r\n");
    CloseHandle(h);
}

/* Read count blocks at vlba, write them back unchanged; print the result. Returns the write's sense key. */
static int guard_one(HANDLE h, struct req* r, ULONGLONG vlba, ULONG count, const char* what) {
    UCHAR cdb[10] = {0};
    int k;
    cdb[2] = (UCHAR)(vlba >> 24); cdb[3] = (UCHAR)(vlba >> 16); cdb[4] = (UCHAR)(vlba >> 8); cdb[5] = (UCHAR)vlba;
    cdb[8] = (UCHAR)count;
    cdb[0] = 0x28;
    k = scsi(h, r, cdb, 10, 0, 4096 * count);
    put(what);
    put(": vlba ");
    dec(vlba);
    put(" +");
    dec(count);
    if (k != 0) {
        put(" read sense ");
        hex((unsigned)k, 2);
        put(" (skipped)\r\n");
        return k;
    }
    cdb[0] = 0x2A;
    k = scsi(h, r, cdb, 10, 1, 4096 * count);
    if (k < 0) {
        put(" write ioctl failed ");
        hex(GetLastError(), 8);
        put(" (not sent)\r\n");
        return k;
    }
    put(" write sense ");
    hex((unsigned)(k & 0xFF), 2);
    if (k > 0) {
        put(" asc ");
        hex(r->sense[12], 2);
    }
    put(k == 7 ? " DATA PROTECT (ok)\r\n" : " NOT REFUSED\r\n");
    return k;
}

static void counters(HANDLE h, struct req* r, ULONG* count, ULONGLONG* base, ULONG* start, ULONG* blocks) {
    static const UCHAR vpd[6] = {0x12, 1, 0xC2, 0, 40, 0};
    if (scsi(h, r, vpd, 6, 0, 40) != 0 || r->data[1] != 0xC2) {
        put("no VPD page 0xC2\r\n");
        ExitProcess(1);
    }
    *count = be32(r->data + 4);
    *base = be64(r->data + 24);
    *start = be32(r->data + 32);
    *blocks = be32(r->data + 36);
    put("0xC2: ranges ");
    dec(*count);
    put(" accepted ");
    dec(be32(r->data + 8));
    put(" refused ");
    dec(be32(r->data + 12));
    put(" first refused ");
    hex(be64(r->data + 16), 16);
    put(" base ");
    dec(*base);
    put("\r\n");
}

static void guard(const wchar_t* dev) {
    static struct req r;
    HANDLE h = open_disk(dev, 0);
    ULONG count, start, blocks;
    ULONGLONG base;
    int bad = 0;
    if (h == INVALID_HANDLE_VALUE) fail("open");
    counters(h, &r, &count, &base, &start, &blocks);
    if (!count) {
        put("no writable ranges\r\n");
        ExitProcess(1);
    }
    put("first range: block ");
    dec(start);
    put(" +");
    dec(blocks);
    put("\r\n");
    /* the block before the range, and two blocks across its end (merged ranges never touch) */
    bad |= guard_one(h, &r, base + start - 1, 1, "before range") != 7;
    bad |= guard_one(h, &r, base + start + blocks - 1, 2, "across end") != 7;
    bad |= guard_one(h, &r, 2, 1, "GPT entries") != 7;
    counters(h, &r, &count, &base, &start, &blocks);
    put(bad ? "GUARD FAILED\r\n" : "guard ok\r\n");
    ExitProcess(bad ? 1 : 0);
}

void mainCRTStartup(void) {
    wchar_t* argv[6];
    int argc;
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    argc = split(GetCommandLineW(), argv, 6);
    if (argc >= 2 && argv[1][0] == L'l') {
        list();
        ExitProcess(0);
    }
    if (argc >= 3 && argv[1][0] == L'g') {
        if (argc >= 4) lun = (UCHAR)num(argv[3]);
        guard(argv[2]);
    }
    if (argc >= 6 && (argv[1][0] == L'f' || argv[1][0] == L'v')) {
        fill(argv[2], num(argv[3]), num(argv[4]), num(argv[5]), argv[1][0] == L'f');
        ExitProcess(0);
    }
    put("usage: vhdxw list | fill|verify DEVICE OFFMB LENMB SEED | guard VLUNDEVICE [LUN]\r\n");
    ExitProcess(2);
}
