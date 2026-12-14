// SPDX-License-Identifier: MIT
/*
 * WinPE SCSI query: scsiq DEVICE CDBHEX [LENGTH]
 *   DEVICE  \\.\PhysicalDrive0 or \\.\Scsi0: (adapter: then CDBHEX may be prefixed with "lun:" e.g. 7:12000000240000)
 *   CDBHEX  6..16 CDB bytes in hex, a data-in command only (INQUIRY, REPORT LUNS, READ CAPACITY, MODE SENSE)
 * Sends IOCTL_SCSI_PASS_THROUGH (buffered, read only) and prints status, sense and the returned bytes.
 *   scsiq \\.\Scsi0: diag   winufs UKEDIAG0 counters (IOCTL_SCSI_MINIPORT): 24 ULONGs
 * No CRT: aarch64-w64-mingw32-clang -O2 -nostdlib -ffreestanding -fno-builtin -e mainCRTStartup scsiq.c -lkernel32 -o scsiq.exe
 */
#include <windows.h>
#include <ntddscsi.h>
#include <stddef.h>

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

static int nib(wchar_t c) {
    return c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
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

struct req {
    SCSI_PASS_THROUGH spt;
    UCHAR sense[32];
    UCHAR data[4096];
};

void mainCRTStartup(void) {
    wchar_t* argv[5];
    wchar_t* p;
    static struct req r;
    unsigned len = 255, lun = 0;
    int argc, n = 0;
    HANDLE h;
    DWORD got = 0;

    out = GetStdHandle(STD_OUTPUT_HANDLE);
    argc = split(GetCommandLineW(), argv, 5);
    if (argc < 3) {
        put("usage: scsiq DEVICE [LUN:]CDBHEX [LENGTH]\r\n");
        ExitProcess(2);
    }
    for (unsigned i = 0; i < sizeof(r); ++i) ((UCHAR*)&r)[i] = 0;
    if (argv[2][0] == L'd' && argv[2][1] == L'i') {
        static struct { SRB_IO_CONTROL h; ULONG d[24]; } m;
        const char sig[8] = {'U', 'K', 'E', 'D', 'I', 'A', 'G', '0'};
        for (int i = 0; i < 8; ++i) m.h.Signature[i] = (UCHAR)sig[i];
        m.h.HeaderLength = sizeof(m.h);
        m.h.Timeout = 10;
        m.h.ControlCode = 1;
        m.h.Length = sizeof(m.d);
        h = CreateFileW(argv[1], GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE || !DeviceIoControl(h, IOCTL_SCSI_MINIPORT, &m, sizeof(m), &m, sizeof(m), &got, NULL)) {
            put("diag failed ");
            hex(GetLastError(), 8);
            put("\r\n");
            ExitProcess(1);
        }
        for (int i = 0; i < 24; ++i) {
            hex(m.d[i], 8);
            put(i % 8 == 7 ? "\r\n" : " ");
        }
        ExitProcess(0);
    }
    p = argv[2];
    for (wchar_t* q = p; *q; ++q) {
        if (*q == L':') {
            lun = 0;
            for (wchar_t* d = p; d < q; ++d) lun = lun * 10 + (*d - L'0');
            p = q + 1;
            break;
        }
    }
    while (p[0] && p[1] && n < 16) {
        int a = nib(p[0]), b = nib(p[1]);
        if (a < 0 || b < 0) break;
        r.spt.Cdb[n++] = (UCHAR)(a << 4 | b);
        p += 2;
    }
    if (argc > 3) {
        len = 0;
        for (wchar_t* d = argv[3]; *d >= L'0' && *d <= L'9'; ++d) len = len * 10 + (*d - L'0');
    }
    if (n < 6 || len > sizeof(r.data)) {
        put("bad CDB or length\r\n");
        ExitProcess(2);
    }
    r.spt.Length = sizeof(r.spt);
    r.spt.Lun = (UCHAR)lun;
    r.spt.CdbLength = (UCHAR)n;
    r.spt.SenseInfoLength = sizeof(r.sense);
    r.spt.DataIn = SCSI_IOCTL_DATA_IN;
    r.spt.DataTransferLength = len;
    r.spt.TimeOutValue = 10;
    r.spt.DataBufferOffset = offsetof(struct req, data);
    r.spt.SenseInfoOffset = offsetof(struct req, sense);
    h = CreateFileW(argv[1], GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        put("open failed ");
        hex(GetLastError(), 8);
        put("\r\n");
        ExitProcess(1);
    }
    if (!DeviceIoControl(h, IOCTL_SCSI_PASS_THROUGH, &r, sizeof(r), &r, sizeof(r), &got, NULL)) {
        put("ioctl failed ");
        hex(GetLastError(), 8);
        put("\r\n");
        ExitProcess(1);
    }
    put("scsi status ");
    hex(r.spt.ScsiStatus, 2);
    put(" data ");
    hex(r.spt.DataTransferLength, 4);
    put(" sense");
    for (int i = 0; i < 18; ++i) {
        put(" ");
        hex(r.sense[i], 2);
    }
    put("\r\n");
    for (unsigned i = 0; i < r.spt.DataTransferLength && i < len; ++i) {
        if (i % 16 == 0) {
            if (i) put("\r\n");
            hex(i, 4);
            put(":");
        }
        put(" ");
        hex(r.data[i], 2);
    }
    put("\r\n");
    ExitProcess(0);
}
