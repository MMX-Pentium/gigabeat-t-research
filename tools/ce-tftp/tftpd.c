/* Root-exposing TFTP server for the gigabeat T (Windows CE 5.0 / ARM).

   The process starts with its window hidden and is launched from the
   key-only filer. It publishes the whole device namespace under "\" for
   both read (RRQ) and write (WRQ) with no authentication, matching the
   request. Winsock is loaded from \Windows\ws2.dll at run time so the PE
   import table stays coredll-only, exactly like the other CE tools here.

   TFTP has no directory listing, so two conveniences are added on top of
   RFC 1350/2347/2348/2349: requesting a directory name returns a listing
   of that directory, and requesting INDEX returns a recursive listing of
   the whole root. Both are ordinary (read-only) transfers to the client. */
#include "ce_abi.h"

#define TFTP_PORT 69
#define DEF_BLK 512
#define MAX_BLK 8192
#define MAX_RETRY 5
#define PROC_TMO 3000
#define RX_CAP (MAX_BLK + 4)
#define REQ_CAP 1024
#define LIST_CAP (128 * 1024)
#define PATH_CAP 260
#define SRC_NONE 0
#define SRC_FILE 1
#define SRC_MEM 2

/* ---- Winsock 2 subset, resolved at run time ---- */
typedef unsigned int SOCKET;
typedef struct { unsigned short family, port; unsigned char addr[4], zero[8]; } SOCKADDR;
typedef struct { unsigned int count; SOCKET item[64]; } FDSET;
typedef struct { long sec, usec; } TIMEVAL;
typedef int (*STARTUP_FN)(unsigned short, void *);
typedef int (*WSERR_FN)(void);
typedef SOCKET (*SOCK_FN)(int, int, int);
typedef int (*BIND_FN)(SOCKET, const SOCKADDR *, int);
typedef int (*CONN_FN)(SOCKET, const SOCKADDR *, int);
typedef int (*SEND_FN)(SOCKET, const char *, int, int);
typedef int (*RECV_FN)(SOCKET, char *, int, int);
typedef int (*RECVF_FN)(SOCKET, char *, int, int, SOCKADDR *, int *);
typedef int (*SELECT_FN)(int, FDSET *, FDSET *, FDSET *, TIMEVAL *);
typedef int (*CLOSE_FN)(SOCKET);
typedef unsigned short (*SWAP_FN)(unsigned short);
typedef int (*NAME_FN)(SOCKET, SOCKADDR *, int *);

static STARTUP_FN pStartup;
static WSERR_FN pWsError;
static SOCK_FN pSocket;
static BIND_FN pBind;
static CONN_FN pConnect;
static SEND_FN pSend;
static RECV_FN pRecv;
static RECVF_FN pRecvFrom;
static SELECT_FN pSelect;
static CLOSE_FN pClose;
static SWAP_FN pHtons;
static SWAP_FN pNtohs;
static NAME_FN pSockName;
static unsigned char wsaData[512];

#define INVALID_SOCKET ((SOCKET)0xffffffffUL)
#define AF_INET 2
#define SOCK_DGRAM 2

typedef struct {
    int kind;
    HANDLE file;
    const unsigned char *buf;
    unsigned size, pos;
    DWORD hi, lo;
} SOURCE;

typedef struct {
    int blkReq, tsizeReq, timeoutReq, timeout;
    unsigned short blksize;
    unsigned tsize;
} OPTS;

static unsigned char rxbuf[RX_CAP];
static unsigned char rspbuf[MAX_BLK + 4];
static unsigned char listing[LIST_CAP];
static unsigned char reqbuf[REQ_CAP];
static char namebuf[REQ_CAP];
static WCHAR pathbuf[PATH_CAP];
static unsigned replyLen;
static unsigned listlen, listFull;
static unsigned rrqCount, wrqCount;
static unsigned sentBytes, recvBytes;

static HWND window;
static HBRUSH background, highlight;
static HANDLE aliveEvent, stopEvent, worker;
static int stopFlag, finished;
static char ipText[20];
static WCHAR stateText[48];

/* ---- small freestanding helpers ---- */
static unsigned wlen(const WCHAR *s) { unsigned n = 0; while (s[n]) ++n; return n; }
static void zero(void *p, unsigned n) { unsigned char *b = (unsigned char *)p; while (n) { *b++ = 0; --n; } }
static void wcopy(WCHAR *d, const WCHAR *s, unsigned cap) { unsigned i = 0; if (!cap) return; while (s[i] && i + 1 < cap) { d[i] = s[i]; ++i; } d[i] = 0; }
static void wapp(WCHAR *d, const WCHAR *s, unsigned cap) { unsigned n = wlen(d); if (n < cap) wcopy(d + n, s, cap - n); }
static void wascii(WCHAR *d, const char *s, unsigned cap) { unsigned i = 0; if (!cap) return; while (s[i] && i + 1 < cap) { d[i] = (WCHAR)(unsigned char)s[i]; ++i; } d[i] = 0; }
static void wnum(WCHAR *d, unsigned v) { WCHAR t[12]; unsigned n = 0, i = 0; do { t[n++] = (WCHAR)('0' + v % 10); v /= 10; } while (v); while (n) d[i++] = t[--n]; d[i] = 0; }
static unsigned put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; return 2; }
static unsigned get16(const unsigned char *p) { return ((unsigned)p[0] << 8) | p[1]; }
static int eqi(const char *a, const char *b) {
    while (*a && *b) { char x = *a++, y = *b++; if (x >= 'A' && x <= 'Z') x = (char)(x + 32); if (y >= 'A' && y <= 'Z') y = (char)(y + 32); if (x != y) return 0; }
    return *a == 0 && *b == 0;
}
static int eqn(const char *a, const char *b, int n) {
    int i; for (i = 0; i < n; ++i) { char x = a[i], y = b[i]; if (x >= 'A' && x <= 'Z') x = (char)(x + 32); if (y >= 'A' && y <= 'Z') y = (char)(y + 32); if (x != y) return 0; } return 1;
}
static unsigned parseUInt(const char *s) {
    unsigned v = 0; int digits = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (unsigned)(*s - '0'); ++s; ++digits; if (v > 1000000000U) return 0xffffffffU; }
    return digits ? v : 0;
}

/* ---- TFTP wire helpers ---- */
static void send_error(SOCKET s, unsigned code, const char *msg) {
    unsigned n = 0;
    put16(rspbuf, 5); put16(rspbuf + 2, code);
    while (msg[n] && n < 240) { rspbuf[4 + n] = (unsigned char)msg[n]; ++n; }
    rspbuf[4 + n] = 0;
    pSend(s, (const char *)rspbuf, (int)(5 + n), 0);
}

static void send_ack(SOCKET s, unsigned short block) {
    put16(rspbuf, 4); put16(rspbuf + 2, block);
    replyLen = 4;
    pSend(s, (const char *)rspbuf, 4, 0);
}

static int wait_packet(SOCKET s, unsigned char *buf, int cap, int ms) {
    FDSET set; TIMEVAL tv; int r;
    set.count = 1; set.item[0] = s;
    tv.sec = ms / 1000; tv.usec = (ms % 1000) * 1000;
    r = pSelect(0, &set, NULL, NULL, &tv);
    if (r <= 0) return r;
    r = pRecv(s, (char *)buf, cap, 0);
    return r <= 0 ? -1 : r;
}

/* 1 = matching ACK, 0 = timeout, -1 = peer sent ERROR */
static int await_ack(SOCKET s, unsigned short want) {
    unsigned char p[64];
    int n = wait_packet(s, p, (int)sizeof(p), PROC_TMO);
    if (n < 4) return 0;
    if (get16(p) == 5) return -1;
    return (get16(p) == 4 && get16(p + 2) == want) ? 1 : 0;
}

static int data_round(SOCKET s, unsigned char *pkt, int total, unsigned short block) {
    int i;
    for (i = 0; i < MAX_RETRY; ++i) {
        int r;
        if (pSend(s, (const char *)pkt, total, 0) != total) return 0;
        SystemIdleTimerReset();
        r = await_ack(s, block);
        if (r > 0) return 1;
        if (r < 0) return 0;
    }
    return 0;
}

static int oack_round(SOCKET s, int total) {
    int i;
    for (i = 0; i < MAX_RETRY; ++i) {
        int r;
        if (pSend(s, (const char *)rspbuf, total, 0) != total) return 0;
        r = await_ack(s, 0);
        if (r > 0) return 1;
        if (r < 0) return 0;
    }
    return 0;
}

/* ---- paths ---- */
static int normalize(const char *name, int nlen, WCHAR *out, unsigned cap) {
    unsigned i, o = 0; int last = 1;
    if (cap < 3) return -1;
    out[o++] = L'\\';
    for (i = 0; i < (unsigned)nlen && i < REQ_CAP; ++i) {
        char c = name[i];
        if (c == 0) break;
        if (c == '/' || c == '\\') { if (last) continue; last = 1; if (o + 1 >= cap) return -1; out[o++] = L'\\'; }
        else if (c == ':') return -1;
        else { if (o + 1 >= cap) return -1; out[o++] = (WCHAR)(unsigned char)c; last = 0; }
    }
    if (o > 1 && out[o - 1] == L'\\') --o;
    out[o] = 0;
    return (int)o;
}

static int has_bad_component(const WCHAR *p) {
    unsigned i = 1;
    while (p[i]) {
        unsigned s = i;
        while (p[i] && p[i] != L'\\') ++i;
        if (i - s == 1 && p[s] == L'.') return 1;
        if (i - s == 2 && p[s] == L'.' && p[s + 1] == L'.') return 1;
        if (p[i]) ++i;
    }
    return 0;
}

/* 1 = usable path, 0 = plain root, -1 = refused */
static int resolve(const char *name, int nlen) {
    int r = normalize(name, nlen, pathbuf, PATH_CAP);
    if (r < 0) return -1;
    if (r == 0) return 0;
    if (has_bad_component(pathbuf)) return -1;
    return 1;
}

static int is_index_name(const char *name, int nlen) {
    if (nlen == 5) return eqn(name, "index", 5);
    if (nlen == 9) return eqn(name, "index.txt", 9);
    return 0;
}

/* ---- generated listings ---- */
static void lputc(char c) { if (listlen < LIST_CAP) listing[listlen++] = (unsigned char)c; else listFull = 1; }
static void lputs(const char *s) { while (*s) lputc(*s++); }
static void lput_utf8(const WCHAR *s) {
    while (*s) {
        unsigned c = *s++;
        if (c < 0x80) lputc((char)c);
        else if (c < 0x800) { lputc((char)(0xc0 | (c >> 6))); lputc((char)(0x80 | (c & 0x3f))); }
        else { lputc((char)(0xe0 | (c >> 12))); lputc((char)(0x80 | ((c >> 6) & 0x3f))); lputc((char)(0x80 | (c & 0x3f))); }
    }
}
static void lput64(DWORD hi, DWORD lo) {
    char tmp[24]; unsigned n = 0; int bit;
    if (!hi && !lo) { lputc('0'); return; }
    do {
        DWORD qh = 0, ql = 0, rem = 0;
        for (bit = 31; bit >= 0; --bit) { rem = (rem << 1) | ((hi >> bit) & 1); if (rem >= 10) { rem -= 10; qh |= 1UL << bit; } }
        for (bit = 31; bit >= 0; --bit) { rem = (rem << 1) | ((lo >> bit) & 1); if (rem >= 10) { rem -= 10; ql |= 1UL << bit; } }
        tmp[n++] = (char)('0' + rem); hi = qh; lo = ql;
    } while (hi || lo);
    while (n) lputc(tmp[--n]);
}
static void join_path(const WCHAR *dir, const WCHAR *name, WCHAR *out, unsigned cap) {
    unsigned n;
    wcopy(out, dir, cap);
    n = wlen(out);
    if (n && out[n - 1] != L'\\') wapp(out, L"\\", cap);
    wapp(out, name, cap);
}
static int is_dot(const WCHAR *s) { return s[0] == L'.' && (s[1] == 0 || (s[1] == L'.' && s[2] == 0)); }

static void list_dir(const WCHAR *dir, int recurse, int depth) {
    CE_FIND_DATA fd;
    WCHAR pattern[PATH_CAP], child[PATH_CAP];
    HANDLE h;
    unsigned dlen;
    if (depth > 8) { lputs("  <depth limit reached>\r\n"); return; }
    dlen = wlen(dir);
    if (dlen + 3 >= PATH_CAP) { lputs("  <path too long>\r\n"); return; }
    wcopy(pattern, dir, PATH_CAP);
    if (dlen == 0 || pattern[dlen - 1] != L'\\') wapp(pattern, L"\\", PATH_CAP);
    wapp(pattern, L"*", PATH_CAP);
    h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) { lputs("  <cannot list>\r\n"); return; }
    do {
        if (is_dot(fd.cFileName)) continue;
        if (listlen + PATH_CAP * 3 >= LIST_CAP) { listFull = 1; break; }
        join_path(dir, fd.cFileName, child, PATH_CAP);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) lputs("D ");
        else { lputs("F "); lput64(fd.nFileSizeHigh, fd.nFileSizeLow); lputs(" "); }
        lput_utf8(child);
        lputs("\r\n");
        if (recurse && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) list_dir(child, 1, depth + 1);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void zero_source(SOURCE *s) { zero(s, sizeof(SOURCE)); }
static void close_source(SOURCE *s) { if (s->kind == SRC_FILE && s->file) CloseHandle(s->file); s->kind = SRC_NONE; s->file = NULL; }

static void gen_listing(const WCHAR *dir, int recurse, SOURCE *src) {
    listlen = 0; listFull = 0;
    list_dir(dir ? dir : L"\\", recurse, 0);
    if (listFull) lputs("\r\n<listing truncated by server>\r\n");
    zero_source(src);
    src->kind = SRC_MEM;
    src->buf = listing;
    src->size = listlen;
    src->lo = listlen;
}

static int open_source(const char *name, int nlen, SOURCE *src) {
    DWORD attrs, hi = 0;
    zero_source(src);
    if (nlen == 0) { gen_listing(NULL, 0, src); return 1; }
    if (is_index_name(name, nlen)) { gen_listing(NULL, 1, src); return 1; }
    { int r = resolve(name, nlen); if (r <= 0) return -1; }
    attrs = GetFileAttributesW(pathbuf);
    if (attrs == 0xffffffffUL) return 0;
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) { gen_listing(pathbuf, 0, src); return 1; }
    src->file = CreateFileW(pathbuf, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (src->file == INVALID_HANDLE_VALUE || !src->file) { src->file = NULL; return 0; }
    src->kind = SRC_FILE;
    src->lo = GetFileSize(src->file, &hi);
    src->hi = hi;
    return 1;
}

static int source_read(SOURCE *src, unsigned char *dst, unsigned n) {
    if (src->kind == SRC_MEM) {
        unsigned left = src->pos < src->size ? src->size - src->pos : 0;
        unsigned i;
        if (n > left) n = left;
        for (i = 0; i < n; ++i) dst[i] = src->buf[src->pos + i];
        src->pos += n;
        return (int)n;
    }
    if (src->kind == SRC_FILE) {
        DWORD done = 0;
        if (!ReadFile(src->file, dst, n, &done, NULL)) return -1;
        if (done > n) return -1;
        return (int)done;
    }
    return 0;
}

/* ---- options ---- */
static void parse_opts(const unsigned char *req, int len, int start, OPTS *o) {
    int i = start;
    o->blkReq = 0; o->tsizeReq = 0; o->timeoutReq = 0;
    o->blksize = DEF_BLK; o->timeout = 5; o->tsize = 0;
    while (i < len) {
        char key[24], val[24];
        int k = 0, v = 0;
        while (i < len && req[i] && k < 23) key[k++] = (char)req[i++];
        key[k] = 0;
        if (i < len && req[i] == 0) ++i; else break;
        if (!key[0]) break;
        while (i < len && req[i] && v < 23) val[v++] = (char)req[i++];
        val[v] = 0;
        if (i < len && req[i] == 0) ++i;
        if (eqi(key, "blksize")) {
            unsigned b = parseUInt(val);
            if (b >= 8) { o->blkReq = 1; o->blksize = (unsigned short)(b > MAX_BLK ? MAX_BLK : b); }
        } else if (eqi(key, "tsize")) {
            o->tsizeReq = 1; o->tsize = parseUInt(val);
        } else if (eqi(key, "timeout")) {
            unsigned t = parseUInt(val);
            if (t >= 1 && t <= 30) { o->timeoutReq = 1; o->timeout = (int)t; }
        }
    }
}

static int append_num(unsigned char *p, int n, unsigned v) {
    char t[12]; unsigned j = 0;
    do { t[j++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (j) p[n++] = (unsigned char)t[--j];
    p[n++] = 0;
    return n;
}

static int build_oack(const OPTS *o, DWORD hi, DWORD lo) {
    int n = 2;
    rspbuf[0] = 0; rspbuf[1] = 6;
    if (o->blkReq) { const char *k = "blksize"; while (*k) rspbuf[n++] = (unsigned char)*k++; rspbuf[n++] = 0; n = append_num(rspbuf, n, o->blksize); }
    if (o->tsizeReq) {
        const char *k = "tsize"; char v[24]; unsigned j = 0; DWORD a = hi, b = lo;
        while (*k) rspbuf[n++] = (unsigned char)*k++; rspbuf[n++] = 0;
        if (!a && !b) v[j++] = '0';
        while (a || b) {
            unsigned rem = 0; int bit; DWORD qa = 0, qb = 0;
            for (bit = 31; bit >= 0; --bit) { rem = (rem << 1) | ((a >> bit) & 1); if (rem >= 10) { rem -= 10; qa |= 1UL << bit; } }
            for (bit = 31; bit >= 0; --bit) { rem = (rem << 1) | ((b >> bit) & 1); if (rem >= 10) { rem -= 10; qb |= 1UL << bit; } }
            v[j++] = (char)('0' + rem); a = qa; b = qb;
        }
        while (j) rspbuf[n++] = (unsigned char)v[--j];
        rspbuf[n++] = 0;
    }
    if (o->timeoutReq) { const char *k = "timeout"; while (*k) rspbuf[n++] = (unsigned char)*k++; rspbuf[n++] = 0; n = append_num(rspbuf, n, (unsigned)o->timeout); }
    return n;
}

/* ---- transfer directions ---- */
static int write_all(HANDLE f, const unsigned char *p, unsigned n) {
    unsigned done = 0;
    while (done < n) {
        DWORD w = 0;
        if (!WriteFile(f, (const void *)(p + done), n - done, &w, NULL) || w == 0 || w > n - done) return 0;
        done += w;
    }
    return 1;
}

static SOCKET peer_socket(const SOCKADDR *peer) {
    SOCKET s = pSocket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return s;
    if (pConnect(s, peer, (int)sizeof(SOCKADDR)) != 0) { pClose(s); return INVALID_SOCKET; }
    return s;
}

static void do_read(const char *name, int nlen, const SOCKADDR *peer, const OPTS *o) {
    SOURCE src;
    SOCKET s;
    unsigned short block = 1;
    unsigned blk = o->blksize;
    int opened;
    s = peer_socket(peer);
    if (s == INVALID_SOCKET) return;
    opened = open_source(name, nlen, &src);
    if (opened <= 0) { send_error(s, opened < 0 ? 2 : 1, opened < 0 ? "path refused" : "file not found"); pClose(s); return; }
    ++rrqCount;
    if (o->blkReq || o->tsizeReq || o->timeoutReq) {
        int n = build_oack(o, src.hi, src.lo);
        if (!oack_round(s, n)) { close_source(&src); pClose(s); return; }
    }
    for (;;) {
        int n = source_read(&src, rspbuf + 4, blk);
        if (n < 0) { send_error(s, 0, "read error"); break; }
        put16(rspbuf, 3); put16(rspbuf + 2, block);
        if (!data_round(s, rspbuf, n + 4, block)) break;
        sentBytes += (unsigned)n;
        if ((unsigned)n < blk) break;
        block = (unsigned short)(block + 1);
    }
    close_source(&src);
    pClose(s);
}

static int receive_blocks(SOCKET s, HANDLE f, unsigned blk) {
    unsigned short expect = 1;
    int retries = 0;
    for (;;) {
        int n = wait_packet(s, rxbuf, RX_CAP, PROC_TMO);
        if (n < 4) {
            if (++retries > MAX_RETRY) return 0;
            if (pSend(s, (const char *)rspbuf, (int)replyLen, 0) < 0) return 0;
            continue;
        }
        retries = 0;
        if (get16(rxbuf) == 5) return 0;
        if (get16(rxbuf) != 3) continue;
        {
            unsigned short b = (unsigned short)get16(rxbuf + 2);
            unsigned m;
            if (b == (unsigned short)(expect - 1)) { send_ack(s, b); continue; }
            if (b != expect) continue;
            m = (unsigned)n - 4;
            if (m > blk) m = blk;
            if (!write_all(f, rxbuf + 4, m)) return 0;
            SystemIdleTimerReset();
            send_ack(s, expect);
            recvBytes += m;
            if (m < blk) return 1;
            expect = (unsigned short)(expect + 1);
        }
    }
}

static void do_write(const char *name, int nlen, const SOCKADDR *peer, const OPTS *o) {
    SOCKET s;
    HANDLE f;
    int r;
    s = peer_socket(peer);
    if (s == INVALID_SOCKET) return;
    r = resolve(name, nlen);
    if (r <= 0) { send_error(s, 2, "path refused"); pClose(s); return; }
    f = CreateFileW(pathbuf, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE || !f) { send_error(s, 2, "cannot create"); pClose(s); return; }
    ++wrqCount;
    if (o->blkReq || o->tsizeReq || o->timeoutReq) replyLen = (unsigned)build_oack(o, 0, o->tsize);
    else { put16(rspbuf, 4); put16(rspbuf + 2, 0); replyLen = 4; }
    if (pSend(s, (const char *)rspbuf, (int)replyLen, 0) != (int)replyLen) {
        CloseHandle(f); DeleteFileW(pathbuf); pClose(s); return;
    }
    if (!receive_blocks(s, f, o->blksize)) {
        CloseHandle(f);
        DeleteFileW(pathbuf);
        pClose(s);
        return;
    }
    CloseHandle(f);
    pClose(s);
}

/* External linkage: the emulation harness calls this directly with its own
   request buffer, so the compiler must not specialise the pointer argument
   to the listener's own buffer. */
void __attribute__((noinline)) serve(unsigned char *req, int len, const SOCKADDR *peer) {
    unsigned opcode = get16(req);
    int i, nlen = 0, start;
    OPTS opts;
    if (opcode != 1 && opcode != 2) {
        SOCKET s = peer_socket(peer);
        if (s != INVALID_SOCKET) { send_error(s, 4, "illegal operation"); pClose(s); }
        return;
    }
    for (i = 2; i < len; ++i) {
        if (req[i] == 0) break;
        if (nlen < REQ_CAP - 1) namebuf[nlen++] = (char)req[i];
    }
    namebuf[nlen] = 0;
    if (i >= len) {
        SOCKET s = peer_socket(peer);
        if (s != INVALID_SOCKET) { send_error(s, 4, "malformed request"); pClose(s); }
        return;
    }
    start = i + 1;
    while (start < len && req[start]) ++start;
    if (start < len) ++start;
    parse_opts(req, len, start, &opts);
    if (opcode == 1) do_read(namebuf, nlen, peer, &opts);
    else do_write(namebuf, nlen, peer, &opts);
    if (window) InvalidateRect(window, NULL, 0);
}

/* ---- winsock ---- */
static int resolve_ws2(void) {
    HANDLE lib = LoadLibraryW(L"\\Windows\\ws2.dll");
    if (!lib) return 0;
    pStartup = (STARTUP_FN)GetProcAddressW(lib, L"WSAStartup");
    pWsError = (WSERR_FN)GetProcAddressW(lib, L"WSAGetLastError");
    pSocket = (SOCK_FN)GetProcAddressW(lib, L"socket");
    pBind = (BIND_FN)GetProcAddressW(lib, L"bind");
    pConnect = (CONN_FN)GetProcAddressW(lib, L"connect");
    pSend = (SEND_FN)GetProcAddressW(lib, L"send");
    pRecv = (RECV_FN)GetProcAddressW(lib, L"recv");
    pRecvFrom = (RECVF_FN)GetProcAddressW(lib, L"recvfrom");
    pSelect = (SELECT_FN)GetProcAddressW(lib, L"select");
    pClose = (CLOSE_FN)GetProcAddressW(lib, L"closesocket");
    pHtons = (SWAP_FN)GetProcAddressW(lib, L"htons");
    pNtohs = (SWAP_FN)GetProcAddressW(lib, L"ntohs");
    pSockName = (NAME_FN)GetProcAddressW(lib, L"getsockname");
    if (!pStartup || !pWsError || !pSocket || !pBind || !pConnect || !pSend || !pRecv || !pRecvFrom || !pSelect || !pClose || !pHtons || !pNtohs || !pSockName) return 0;
    return 1;
}

static int stopped(void) { return stopFlag || (stopEvent && WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0); }

static int win_ready(void) {
    int tries;
    for (tries = 0; tries < 20; ++tries) {
        if (stopped()) return 0;
        if (resolve_ws2() && pStartup(0x0202, wsaData) == 0) return 1;
        Sleep(1000);
    }
    return 0;
}

static SOCKET open_listen(void) {
    int tries;
    for (tries = 0; tries < 20; ++tries) {
        SOCKADDR a;
        SOCKET s;
        if (stopped()) return INVALID_SOCKET;
        s = pSocket(AF_INET, SOCK_DGRAM, 0);
        if (s == INVALID_SOCKET) { Sleep(1000); continue; }
        zero(&a, sizeof(a));
        a.family = AF_INET;
        a.port = pHtons(TFTP_PORT);
        if (pBind(s, &a, (int)sizeof(a)) == 0) return s;
        pClose(s);
        Sleep(1000);
    }
    return INVALID_SOCKET;
}

static void format_ip(const unsigned char *a) {
    int i, j = 0;
    for (i = 0; i < 4; ++i) {
        unsigned char t[3];
        unsigned x = a[i];
        int k = 0;
        if (x == 0) t[k++] = '0';
        while (x) { t[k++] = (unsigned char)('0' + x % 10); x /= 10; }
        while (k) ipText[j++] = (char)t[--k];
        if (i < 3) ipText[j++] = '.';
    }
    ipText[j] = 0;
}

/* UDP connect to a routable address decides the source interface, then
   getsockname reports that local address. No packet leaves the device. */
static void detect_ip(void) {
    SOCKET s;
    SOCKADDR to, me;
    int len = (int)sizeof(me);
    zero(ipText, sizeof(ipText));
    if (!pSocket) return;
    s = pSocket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return;
    zero(&to, sizeof(to)); to.family = AF_INET; to.port = pHtons(53); to.addr[0] = 8; to.addr[1] = 8; to.addr[2] = 8; to.addr[3] = 8;
    zero(&me, sizeof(me));
    if (pConnect(s, &to, (int)sizeof(to)) == 0 && pSockName(s, &me, &len) == 0) format_ip(me.addr);
    pClose(s);
}

static void serve_loop(SOCKET listen) {
    for (;;) {
        FDSET set;
        TIMEVAL tv;
        SOCKADDR from;
        int n, fromlen;
        if (stopped()) break;
        set.count = 1; set.item[0] = listen;
        tv.sec = 1; tv.usec = 0;
        n = pSelect(0, &set, NULL, NULL, &tv);
        if (n <= 0) continue;
        fromlen = (int)sizeof(from);
        n = pRecvFrom(listen, (char *)reqbuf, REQ_CAP, 0, &from, &fromlen);
        if (n < 4) continue;
        if (!ipText[0]) detect_ip();
        serve(reqbuf, n, &from);
    }
}

static DWORD worker_main(void *unused) {
    SOCKET s;
    (void)unused;
    if (!win_ready()) wcopy(stateText, L"winsock init failed", 48);
    else {
        s = open_listen();
        if (s == INVALID_SOCKET) wcopy(stateText, L"port 69 bind failed", 48);
        else {
            wcopy(stateText, L"listening on port 69", 48);
            detect_ip();
            serve_loop(s);
            pClose(s);
        }
    }
    finished = 1;
    if (window) PostMessageW(window, WM_APP + 1, 0, 0);
    return 0;
}

/* ---- hidden status window (shown only when launched again) ---- */
static void draw_line(HDC dc, int y, const WCHAR *s, int width, COLORREF color) {
    RECT r;
    r.left = 4; r.top = y; r.right = width - 4; r.bottom = y + 20;
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &r, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void paint(HWND hwnd) {
    PAINTSTRUCT ps;
    RECT r;
    HDC dc;
    HANDLE oldFont;
    int width;
    WCHAR line[160], num[12];
    dc = BeginPaint(hwnd, &ps);
    GetClientRect(hwnd, &r);
    width = r.right;
    FillRect(dc, &r, background);
    SetBkMode(dc, TRANSPARENT);
    oldFont = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    draw_line(dc, 2, L"Gigabeat TFTP server", width, RGB(220, 240, 255));
    draw_line(dc, 22, stateText, width, RGB(180, 220, 255));
    wcopy(line, L"IP: ", 160);
    wascii(num, ipText[0] ? ipText : "unknown", 12);
    wapp(line, num, 160);
    wapp(line, L"   port 69", 160);
    draw_line(dc, 44, line, width, RGB(255, 255, 255));
    draw_line(dc, 64, L"Exposing \\ (read + write, no auth)", width, RGB(255, 255, 255));
    wcopy(line, L"RRQ: ", 160);
    wnum(num, rrqCount); wapp(line, num, 160);
    wapp(line, L"   WRQ: ", 160);
    wnum(num, wrqCount); wapp(line, num, 160);
    wapp(line, L"   sent: ", 160);
    wnum(num, sentBytes); wapp(line, num, 160);
    wapp(line, L"   recv: ", 160);
    wnum(num, recvBytes); wapp(line, num, 160);
    draw_line(dc, 86, line, width, RGB(255, 255, 255));
    draw_line(dc, 106, L"Back: hide window  |  Play: stop and exit", width, RGB(255, 220, 120));
    if (oldFont) SelectObject(dc, oldFont);
    EndPaint(hwnd, &ps);
}

static void key(DWORD vk) {
    if (vk == VK_PLAY || vk == VK_MEDIA_PLAY_PAUSE || vk == 0x73) {
        if (stopEvent) EventModify(stopEvent, EVENT_SET);
        if (finished || !stopEvent) DestroyWindow(window);
        return;
    }
    if (vk == VK_BACK || vk == VK_ESCAPE || vk == 0x71) ShowWindow(window, 0);
}

static LRESULT procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: paint(hwnd); return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: key(wp); return 0;
    case WM_HOTKEY: key(((DWORD)lp >> 16) & 0xffff); return 0;
    case WM_ACTIVATE: if ((wp & 0xffff) != 0) SetFocus(hwnd); return 0;
    case WM_APP + 2: ShowWindow(hwnd, 5); SetForegroundWindow(hwnd); SetFocus(hwnd); InvalidateRect(hwnd, NULL, 0); return 0;
    case WM_APP + 1: DestroyWindow(hwnd); return 0;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void entry(void) {
    static const WCHAR cls[] = L"GigabeatTftpServer";
    WNDCLASSW wc;
    MSG msg;
    DWORD last;
    int result = 0;
    zero(&wc, sizeof(wc));
    aliveEvent = CreateEventW(NULL, 0, 0, L"Gigabeat/TftpServer/Alive");
    last = GetLastError();
    if (!aliveEvent) ExitThread(last);
    if (last == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(cls, NULL);
        if (existing) PostMessageW(existing, WM_APP + 2, 0, 0);
        CloseHandle(aliveEvent);
        ExitThread(0);
    }
    background = CreateSolidBrush(RGB(18, 24, 32));
    highlight = CreateSolidBrush(RGB(35, 85, 145));
    wc.lpfnWndProc = procedure;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = cls;
    if (!RegisterClassW(&wc)) ExitThread(GetLastError());
    wcopy(stateText, L"starting", 48);
    window = CreateWindowExW(0, cls, L"Gigabeat TFTP", 0x80000000UL | 0x10000000UL, 0, 0, GetSystemMetrics(0), GetSystemMetrics(1), NULL, NULL, wc.hInstance, NULL);
    if (!window) ExitThread(GetLastError());
    stopEvent = CreateEventW(NULL, 1, 0, NULL);
    if (!stopEvent) { DestroyWindow(window); ExitThread(GetLastError()); }
    /* The window is deliberately not shown here: the server runs hidden. */
    worker = CreateThread(NULL, 0x10000, worker_main, NULL, 0, NULL);
    if (!worker) { DestroyWindow(window); ExitThread(GetLastError()); }
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    stopFlag = 1;
    if (stopEvent) EventModify(stopEvent, EVENT_SET);
    if (worker) WaitForSingleObject(worker, 0xffffffffUL);
    if (worker) CloseHandle(worker);
    if (stopEvent) CloseHandle(stopEvent);
    CloseHandle(aliveEvent);
    if (background) DeleteObject(background);
    if (highlight) DeleteObject(highlight);
    ExitThread(result < 0 ? GetLastError() : 0);
}
