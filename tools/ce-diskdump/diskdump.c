/* One-shot bridge for gigabeat T / Windows CE 5 ARM.
   Lists \Hard Disk\ (the OS partition) and copies its regular files into the
   MTP-visible data partition (\Hard Disk2\apps\DiskDump), then writes a UTF-16LE
   manifest so the PC-side mtp-send.exe can download nk.bin and the listing.
   Finally it restores the KeyFiler CEScript so the filer returns on next boot. */
#include "ce_abi.h"

#define PATH_CAP 260
#define LINE_CAP 320

static const WCHAR srcDir[]   = L"\\Hard Disk";
static const WCHAR dstDir[]   = L"\\Hard Disk2\\apps\\DiskDump";
static const WCHAR manifest[] = L"\\Hard Disk2\\apps\\DiskDump\\manifest.txt";
static const WCHAR scriptTarget[] = L"\\Hard Disk2\\firmware\\CEScript";
static const WCHAR scriptTmp[]    = L"\\Hard Disk2\\firmware\\DiskDump.CEScript.tmp";

static unsigned wlen(const WCHAR *s) { unsigned n = 0; while (s[n]) ++n; return n; }
static void wcpy(WCHAR *d, const WCHAR *s, unsigned cap) { unsigned i = 0; if (!cap) return; while (s[i] && i + 1 < cap) { d[i] = s[i]; ++i; } d[i] = 0; }
static void wcat(WCHAR *d, const WCHAR *s, unsigned cap) { unsigned n = wlen(d); if (n < cap) wcpy(d + n, s, cap - n); }
static int wcmp(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { ++a; ++b; } return (int)(*a) - (int)(*b); }
static void wdec(WCHAR *d, DWORD v) { WCHAR t[12]; unsigned n = 0, i = 0; do { t[n++] = (WCHAR)('0' + v % 10); v /= 10; } while (v); while (n) d[i++] = t[--n]; d[i] = 0; }
static void whex(WCHAR *d, DWORD v) { static const WCHAR h[] = L"0123456789ABCDEF"; int i; d[0] = '0'; d[1] = 'x'; for (i = 0; i < 8; ++i) d[i + 2] = h[(v >> (28 - i * 4)) & 15]; d[10] = 0; }

static void putBytes(HANDLE h, const void *data, DWORD n) {
    DWORD done = 0;
    while (done < n) {
        DWORD w = 0;
        if (!WriteFile(h, (const char *)data + done, n - done, &w, NULL) || !w) return;
        done += w;
    }
}

static void putLine(HANDLE h, const WCHAR *line) {
    static const WCHAR crlf[] = { 13, 10 };
    putBytes(h, line, wlen(line) * 2);
    putBytes(h, crlf, sizeof(crlf));
}

/* Copy the filer launcher back into CEScript so the key filer survives. */
static void restoreFilerScript(void) {
    static const char script[] = "AC_OFFLINE_FRUP_START\r\napp:\\Hard Disk2\\firmware\\KeyFiler.exe\r\n";
    HANDLE f = CreateFileW(scriptTmp, 0x40000000UL, 0, NULL, 2, 0x80, NULL);
    DWORD done = 0, total = sizeof(script) - 1;
    if (f == INVALID_HANDLE_VALUE || !f) return;
    while (done < total) {
        DWORD w = 0;
        if (!WriteFile(f, script + done, total - done, &w, NULL) || !w) break;
        done += w;
    }
    if (done == total) {
        FlushFileBuffers(f);
        CloseHandle(f);
        MoveFileW(scriptTmp, scriptTarget);
    } else {
        CloseHandle(f);
        DeleteFileW(scriptTmp);
    }
}

/* List one directory into the manifest. When copyTo is non-empty, regular files
   are copied there and the per-entry line records copied/failed. */
static void listDir(HANDLE m, const WCHAR *dir, const WCHAR *copyTo) {
    WCHAR pattern[PATH_CAP], line[LINE_CAP], full[PATH_CAP], target[PATH_CAP];
    CE_FIND_DATA fd;
    HANDLE s;
    DWORD copied = 0, failed = 0;

    wcpy(pattern, dir, PATH_CAP);
    if (wlen(dir) == 0 || dir[wlen(dir) - 1] != L'\\') wcat(pattern, L"\\", PATH_CAP);
    wcat(pattern, L"*", PATH_CAP);
    s = FindFirstFileW(pattern, &fd);
    if (s == INVALID_HANDLE_VALUE) {
        wcpy(line, L"  (list failed: ", LINE_CAP);
        whex(full, GetLastError());
        wcat(line, full, LINE_CAP);
        wcat(line, L")", LINE_CAP);
        putLine(m, line);
        return;
    }
    do {
        if (!wcmp(fd.cFileName, L".") || !wcmp(fd.cFileName, L"..")) continue;
        wcpy(line, L"  ", LINE_CAP);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) wcat(line, L"[D] ", LINE_CAP);
        wcat(line, fd.cFileName, LINE_CAP);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            putLine(m, line);
            continue;
        }
        wcat(line, L"  ", LINE_CAP);
        wdec(full, fd.nFileSizeLow);
        wcat(line, full, LINE_CAP);
        wcat(line, L" bytes  ", LINE_CAP);
        if (copyTo[0]) {
            wcpy(full, dir, PATH_CAP); wcat(full, L"\\", PATH_CAP); wcat(full, fd.cFileName, PATH_CAP);
            wcpy(target, copyTo, PATH_CAP); wcat(target, L"\\", PATH_CAP); wcat(target, fd.cFileName, PATH_CAP);
            if (CopyFileW(full, target, 0)) { wcat(line, L"copied", LINE_CAP); ++copied; }
            else { wcat(line, L"failed:", LINE_CAP); whex(full, GetLastError()); wcat(line, full, LINE_CAP); ++failed; }
        } else {
            wcat(line, L"listed", LINE_CAP);
        }
        putLine(m, line);
    } while (FindNextFileW(s, &fd));
    FindClose(s);

    if (copyTo[0]) {
        wcpy(line, L"  summary: copied=", LINE_CAP);
        wdec(full, copied); wcat(line, full, LINE_CAP);
        wcat(line, L" failed=", LINE_CAP);
        wdec(full, failed); wcat(line, full, LINE_CAP);
        putLine(m, line);
    }
}

void entry(void) {
    HANDLE m;
    CreateDirectoryW(dstDir);
    m = CreateFileW(manifest, 0x40000000UL, 0, NULL, 2, 0x80, NULL);
    if (m == INVALID_HANDLE_VALUE || !m) { restoreFilerScript(); ExitThread(1); }

    putLine(m, L"DiskDump report");
    putLine(m, L"[root]");
    listDir(m, L"\\", L"");
    putLine(m, L"");
    putLine(m, L"[Hard Disk]");
    listDir(m, srcDir, dstDir);

    FlushFileBuffers(m);
    CloseHandle(m);
    restoreFilerScript();
    ExitThread(0);
}
