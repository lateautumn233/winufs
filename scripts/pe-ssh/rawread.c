// SPDX-License-Identifier: MIT
/*
 * WinPE raw disk reader: rawread DEVICE OFFSET LENGTH [DUMP]
 *   DEVICE  e.g. \\.\PhysicalDrive0 (opened read-only, sharing read/write)
 *   OFFSET  byte offset, LENGTH bytes; both multiples of 4096 (UFS logical block)
 *   DUMP    number of bytes to hex dump from the start (default 64); the F2FS superblock check always runs
 * Prints, per 4 KiB block, whether it looks like ciphertext (byte entropy) and, at offset 1024 of the first
 * block, the F2FS magic 0xF2F52010. No CRT: build with
 *   aarch64-w64-mingw32-clang -O2 -nostdlib -ffreestanding -fno-builtin -e mainCRTStartup rawread.c -lkernel32 -o rawread.exe
 */
#include <windows.h>

static HANDLE out;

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
    char b[24];
    int i = 23;
    b[i] = 0;
    do {
        b[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    put(b + i);
}

static unsigned long long num(const wchar_t* s) {
    unsigned long long v = 0;
    if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) {
        for (s += 2; *s; ++s) {
            wchar_t c = *s;
            v = v * 16 + (c >= L'a' ? c - L'a' + 10 : c >= L'A' ? c - L'A' + 10 : c - L'0');
        }
        return v;
    }
    for (; *s >= L'0' && *s <= L'9'; ++s) v = v * 10 + (*s - L'0');
    return v;
}

/* argv from the command line (quotes not needed for these arguments) */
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

void mainCRTStartup(void) {
    wchar_t* argv[6];
    int argc;
    unsigned long long off, len, dump = 64;
    HANDLE h;
    unsigned char* buf;
    LARGE_INTEGER pos;
    DWORD got = 0;

    out = GetStdHandle(STD_OUTPUT_HANDLE);
    argc = split(GetCommandLineW(), argv, 6);
    if (argc < 4) {
        put("usage: rawread DEVICE OFFSET LENGTH [DUMP]\r\n");
        ExitProcess(2);
    }
    off = num(argv[2]);
    len = num(argv[3]);
    if (argc > 4) dump = num(argv[4]);
    if (!len || len > (16u << 20) || (off | len) & 4095u) {
        put("offset and length must be 4096-aligned, length <= 16 MiB\r\n");
        ExitProcess(2);
    }
    h = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        put("open failed ");
        dec(GetLastError());
        put("\r\n");
        ExitProcess(1);
    }
    buf = VirtualAlloc(NULL, (SIZE_T)len, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    pos.QuadPart = (LONGLONG)off;
    if (!buf || !SetFilePointerEx(h, pos, NULL, FILE_BEGIN) || !ReadFile(h, buf, (DWORD)len, &got, NULL) ||
        got != len) {
        put("read failed ");
        dec(GetLastError());
        put(" got ");
        dec(got);
        put("\r\n");
        ExitProcess(1);
    }
    put("offset 0x");
    hex(off, 12);
    put(" length ");
    dec(len);
    put("\r\n");
    for (unsigned long long b = 0; b < len; b += 4096) {
        unsigned short count[256];
        unsigned distinct = 0, zero = 0;
        for (int i = 0; i < 256; ++i) count[i] = 0;
        for (int i = 0; i < 4096; ++i) count[buf[b + i]]++;
        for (int i = 0; i < 256; ++i) distinct += count[i] != 0;
        zero = count[0];
        put("block ");
        dec(b / 4096);
        put(": distinct bytes ");
        dec(distinct);
        put(", zero bytes ");
        dec(zero);
        put(distinct > 240 && zero < 64 ? " (random-looking)\r\n" : "\r\n");
    }
    if (len >= 2048) {
        unsigned magic = buf[1024] | buf[1025] << 8 | buf[1026] << 16 | (unsigned)buf[1027] << 24;
        put("u32 at 1024: 0x");
        hex(magic, 8);
        put(magic == 0xF2F52010u ? " F2FS superblock\r\n" : "\r\n");
    }
    for (unsigned long long i = 0; i < dump && i < len; ++i) {
        if (i % 16 == 0) {
            if (i) put("\r\n");
            hex(i, 4);
            put(":");
        }
        put(" ");
        hex(buf[i], 2);
    }
    put("\r\n");
    CloseHandle(h);
    ExitProcess(0);
}
