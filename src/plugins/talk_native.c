// The launcher's own line to a device or a service that is no website: ws, wss, tcp and tls. Blood decides who may be
// spoken to (plugin_talk.blood); this file opens, keeps and closes the line. Each line has one thread, so nothing here ever
// waits on the drawing thread. A line ends with the screen of its extension, on a cut, or a minute after it was last used.
// The steps, the wildcard of a heard line and the use of the system's libcurl for encryption follow Bloodcast 0.1.5,
// native/converse.h (MIT License, Copyright (c) 2026 chloevpin).
#ifdef _WIN32
#define _CRT_RAND_S
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#define SECURITY_WIN32
#include <security.h>
#include <schannel.h>
#include <wincrypt.h>
#else
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <stdlib.h>
#else
#include <sys/random.h>
#endif
#endif
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint64_t blood_ui_post_event(uint64_t host, uint64_t kind, uint64_t mods, int64_t a, int64_t b);

enum { TALK_MOST = 65536, TALK_ALL = 262144, TALK_LINES = 16, TALK_OWNER_LINES = 4, TALK_STEPS = 32 };
enum { TALK_OPEN_MS = 5000, TALK_WAIT_MS = 10000, TALK_REST_MS = 60000, TALK_SLICE_MS = 100 };
// With a password: how much around a piece is looked at, at least and at most, the pause after which nothing more is waited
// for, and how much may lie here undecided.
enum { TALK_LOOK = 8192, TALK_LOOK_MOST = 131072, TALK_QUIET_MS = 50, TALK_CLEAN_MS = 5000, TALK_UNDECIDED = 524288 };
// What may come while one thing is waited for, each frame counted with 64 bytes, and what a piece of a message costs besides its text.
enum { TALK_FLOOD = 1048576, TALK_FRAME = 64, TALK_PIECE = 16 };
// How a talk went, as the status of its answer.
enum { TALK_OK = 200, TALK_PART = 206, TALK_SILENT = 408, TALK_LONG = 413, TALK_CERT = 495, TALK_CUT = 502, TALK_NO_TLS = 501 };
// Not an answer: Blood is asked to take the passwords out (talk_native_clean).
enum { TALK_ASKS = 1 };

// --- The three systems

#ifdef _WIN32
typedef SOCKET sock_t;
typedef SRWLOCK lock_t;
typedef CONDITION_VARIABLE cond_t;
#define LOCK_NEW SRWLOCK_INIT
#define BAD_SOCK INVALID_SOCKET
static void lock(lock_t *m) { AcquireSRWLockExclusive(m); }
static void unlock(lock_t *m) { ReleaseSRWLockExclusive(m); }
static void cond_new(cond_t *c) { InitializeConditionVariable(c); }
static void cond_end(cond_t *c) { (void)c; }
static void cond_wake(cond_t *c) { WakeAllConditionVariable(c); }
static void cond_rest(cond_t *c, lock_t *m, int64_t ms) { SleepConditionVariableSRW(c, m, (DWORD)ms, 0); }
static int64_t now_ms(void) { return (int64_t)GetTickCount64(); }
static bool sock_later(void) { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEINTR; }
static void sock_close(sock_t s) { closesocket(s); }
static bool sock_ready(sock_t s) { u_long on = 1; return ioctlsocket(s, FIONBIO, &on) == 0; }
static int sock_poll(sock_t s, short what, int ms) { WSAPOLLFD p = {.fd = s, .events = what}; return WSAPoll(&p, 1, ms); }
static bool random_bytes(uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) { unsigned v; if (rand_s(&v)) return false; out[i] = (uint8_t)v; }
    return true;
}
#else
typedef int sock_t;
typedef pthread_mutex_t lock_t;
typedef pthread_cond_t cond_t;
#define LOCK_NEW PTHREAD_MUTEX_INITIALIZER
#define BAD_SOCK (-1)
static void lock(lock_t *m) { pthread_mutex_lock(m); }
static void unlock(lock_t *m) { pthread_mutex_unlock(m); }
static void cond_new(cond_t *c) { pthread_cond_init(c, NULL); }
static void cond_end(cond_t *c) { pthread_cond_destroy(c); }
static void cond_wake(cond_t *c) { pthread_cond_broadcast(c); }
static void cond_rest(cond_t *c, lock_t *m, int64_t ms) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += ms / 1000, t.tv_nsec += (ms % 1000) * 1000000;
    if (t.tv_nsec >= 1000000000) t.tv_sec++, t.tv_nsec -= 1000000000;
    pthread_cond_timedwait(c, m, &t);
}
static int64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static bool sock_later(void) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR; }
static void sock_close(sock_t s) { close(s); }
static bool sock_ready(sock_t s) {
#ifdef SO_NOSIGPIPE
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes);
#endif
    return fcntl(s, F_SETFD, FD_CLOEXEC) == 0 && fcntl(s, F_SETFL, O_NONBLOCK) == 0;
}
static int sock_poll(sock_t s, short what, int ms) {
    struct pollfd p = {.fd = s, .events = what};
    int n = poll(&p, 1, ms);
    return n < 0 && errno == EINTR ? 0 : n;
}
static bool random_bytes(uint8_t *out, size_t n) {
#ifdef __APPLE__
    arc4random_buf(out, n);
    return true;
#else
    return getentropy(out, n) == 0;
#endif
}
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

// --- What is kept

typedef struct { uint8_t *data; size_t len, room; } Bytes;

static bool add(Bytes *b, const void *data, size_t n) {
    if (b->len + n > b->room) {
        size_t room = (b->len + n) * 2 + 256;
        uint8_t *more = realloc(b->data, room);
        if (!more) return false;
        b->data = more, b->room = room;
    }
    if (n) memcpy(b->data + b->len, data, n);
    b->len += n;
    return true;
}

// A text that held a password is wiped before its memory goes back.
static void drop(Bytes *b) {
    if (b->data) for (volatile uint8_t *p = b->data, *end = p + b->len; p < end; p++) *p = 0;
    free(b->data);
    *b = (Bytes){0};
}

static void cut(Bytes *b, size_t n) { if (n) memmove(b->data, b->data + n, b->len - n), b->len -= n; }

typedef struct Line {
    struct Line *next;
    uint64_t host, owner, req;   // req is the talk that is under way, or 0
    char address[600], pin[65];
    Bytes steps;
    int64_t all_ms;
    cond_t wake;
    atomic_bool closing;
    // Below: only the line's own thread.
    bool open, over, ws;
    sock_t fd;
    void *curl, *multi;
    struct Tls *tls;             // Windows
    Bytes rest;                  // as it came
    Bytes part;                  // of a message whose end is not here yet
    size_t parts, flood;
    Bytes ready;                 // whole lines or messages nobody heard yet: four bytes of length, the text
    Bytes before;                // the end of what was heard, as it came: a password may begin there
    Bytes secrets;               // the passwords of this talk, as in `ready`
    size_t longest;              // more text than any spelling of them takes
    int64_t came, dry;           // when the last of the text came, and when nothing more lay there
    bool held;                   // this hear ended with pieces that nothing had decided
    int64_t until, end;
    int status;
    char note[100];
    // Under talk_mu: what came back from Blood.
    bool cleaned;
    Bytes clean;
} Line;

typedef struct Answer { struct Answer *next; uint64_t host, req, owner; int status; char note[100]; Bytes heard; } Answer;

static lock_t talk_mu = LOCK_NEW;
static Line *talk_lines;
static Answer *talk_answers;

static void answer_push(Answer *a) {
    Answer **last = &talk_answers;
    while (*last) last = &(*last)->next;
    *last = a;
}

// --- SHA-256 of a certificate, for its fingerprint

static uint32_t ror(uint32_t v, int n) { return v >> n | v << (32 - n); }

static void sha256_hex(const uint8_t *in, size_t len, char out[65]) {
    static const uint32_t k[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    size_t all = (len + 9 + 63) / 64 * 64;
    for (size_t at = 0; at < all; at += 64) {
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; i++) {
            w[i] = 0;
            for (int j = 0; j < 4; j++) {
                size_t p = at + (size_t)(i * 4 + j);
                uint8_t b = p < len ? in[p] : p == len ? 0x80 : p >= all - 8 ? (uint8_t)((uint64_t)len * 8 >> (8 * (all - 1 - p))) : 0;
                w[i] = w[i] << 8 | b;
            }
        }
        for (int i = 16; i < 64; i++)
            w[i] = w[i-16] + w[i-7] + (ror(w[i-15], 7) ^ ror(w[i-15], 18) ^ w[i-15] >> 3) + (ror(w[i-2], 17) ^ ror(w[i-2], 19) ^ w[i-2] >> 10);
        memcpy(v, h, sizeof v);
        for (int i = 0; i < 64; i++) {
            uint32_t a = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            uint32_t b = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 7 * sizeof *v);
            v[4] += a, v[0] = a + b;
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
    for (int i = 0; i < 8; i++) snprintf(out + i * 8, 9, "%08x", h[i]);
}

// --- Waiting

static bool waits(Line *l, short what) {
    while (!l->closing) {
        int64_t left = l->until - now_ms();
        if (left <= 0) return false;
        int n = sock_poll(l->fd, what, left < TALK_SLICE_MS ? (int)left : TALK_SLICE_MS);
        if (n) return n > 0;
    }
    return false;
}

static void gives(Line *l, int64_t ms) { l->until = now_ms() + ms; if (l->end < l->until) l->until = l->end; }

static void fails(Line *l, int status, const char *note) {
    l->status = status, l->over = true;
    snprintf(l->note, sizeof l->note, "%s", note);
}

// Only this computer and the local network, judged on the number that is dialled.
static bool is_near(const struct sockaddr *a) {
    if (a->sa_family == AF_INET) {
        uint32_t n = ntohl(((const struct sockaddr_in *)(const void *)a)->sin_addr.s_addr);
        return n >> 24 == 127 || n >> 24 == 10 || n >> 20 == 0xAC1 || n >> 16 == 0xC0A8 || n >> 16 == 0xA9FE;
    }
    if (a->sa_family != AF_INET6) return false;
    const uint8_t *b = ((const struct sockaddr_in6 *)(const void *)a)->sin6_addr.s6_addr;
    static const uint8_t own[16] = {[15] = 1}, four[12] = {[10] = 0xFF, [11] = 0xFF};
    if (!memcmp(b, four, 12)) return b[12] == 127 || b[12] == 10 || (b[12] == 172 && (b[13] & 0xF0) == 16) || (b[12] == 192 && b[13] == 168) || (b[12] == 169 && b[13] == 254);
    return !memcmp(b, own, 16) || (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) || (b[0] & 0xFE) == 0xFC;
}

static bool reach(Line *l, const struct addrinfo *a) {
    bool ok = false;
    l->fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (l->fd != BAD_SOCK && sock_ready(l->fd)) {
        int bad = 0;
        socklen_t size = sizeof bad;
        lock(&talk_mu);
        bool go = !l->closing, there = go && !connect(l->fd, a->ai_addr, (socklen_t)a->ai_addrlen), later = go && !there && sock_later();
        unlock(&talk_mu);
        ok = there || (later && waits(l, POLLOUT) && !getsockopt(l->fd, SOL_SOCKET, SO_ERROR, (void *)&bad, &size) && !bad);
    }
    if (!ok && l->fd != BAD_SOCK) sock_close(l->fd), l->fd = BAD_SOCK;
    return ok;
}

static bool dial(Line *l, const char *number, const char *port) {
    struct addrinfo want = {.ai_socktype = SOCK_STREAM, .ai_flags = AI_NUMERICHOST | AI_NUMERICSERV}, *a = NULL;
    if (getaddrinfo(number, port, &want, &a) || !a) return false;
    bool ok = is_near(a->ai_addr) && reach(l, a);
    freeaddrinfo(a);
    return ok;
}

// "host:port", where host is "localhost", a number or a number in brackets. No name is ever looked up here.
static bool open_plain(Line *l, char *place) {
    char *port = strrchr(place, ':');
    if (!port) return false;
    *port++ = 0;
    gives(l, TALK_OPEN_MS);
    if (!strcmp(place, "localhost")) return dial(l, "127.0.0.1", port) || dial(l, "::1", port);
    size_t n = strlen(place);
    if (n > 2 && place[0] == '[' && place[n - 1] == ']') place[n - 1] = 0, place++;
    return dial(l, place, port);
}

// --- Encryption: the system's libcurl (macOS and Linux)

#ifndef _WIN32
static struct {
    int (*all)(long);
    void *(*begin)(void);
    int (*set)(void *, int, ...), (*tell)(void *, int, ...);
    int (*send)(void *, const void *, size_t, size_t *), (*recv)(void *, void *, size_t, size_t *);
    void (*end)(void *);
    void *(*many)(void);
    int (*join)(void *, void *), (*leave)(void *, void *), (*step)(void *, int *), (*rest)(void *, void *, unsigned, int, int *), (*close)(void *);
    void *(*news)(void *, int *);
    bool has;
} curl;
static pthread_once_t curl_once = PTHREAD_ONCE_INIT;

static void curl_find(void) {
#ifdef __APPLE__
    void *lib = dlopen("/usr/lib/libcurl.4.dylib", RTLD_NOW | RTLD_LOCAL);
#else
    void *lib = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libcurl-gnutls.so.4", RTLD_NOW | RTLD_LOCAL);
#endif
    if (!lib) return;
    *(void **)&curl.all = dlsym(lib, "curl_global_init"), *(void **)&curl.begin = dlsym(lib, "curl_easy_init");
    *(void **)&curl.set = dlsym(lib, "curl_easy_setopt");
    *(void **)&curl.tell = dlsym(lib, "curl_easy_getinfo"), *(void **)&curl.send = dlsym(lib, "curl_easy_send");
    *(void **)&curl.recv = dlsym(lib, "curl_easy_recv"), *(void **)&curl.end = dlsym(lib, "curl_easy_cleanup");
    *(void **)&curl.many = dlsym(lib, "curl_multi_init"), *(void **)&curl.join = dlsym(lib, "curl_multi_add_handle");
    *(void **)&curl.leave = dlsym(lib, "curl_multi_remove_handle"), *(void **)&curl.step = dlsym(lib, "curl_multi_perform");
    *(void **)&curl.rest = dlsym(lib, "curl_multi_poll"), *(void **)&curl.news = dlsym(lib, "curl_multi_info_read");
    *(void **)&curl.close = dlsym(lib, "curl_multi_cleanup");
    curl.has = curl.many && curl.join && curl.leave && curl.step && curl.rest && curl.news && curl.close && curl.all && curl.begin && curl.set && curl.tell && curl.send && curl.recv && curl.end && !curl.all(3L);
}

struct slist { char *data; struct slist *next; };
struct certs { int n; struct slist **list; };

// The fingerprint of the certificate that the other side showed on this very connection.
static bool hidden_cert(Line *l, char out[65]) {
    struct certs *all = NULL;
    if (curl.tell(l->curl, 0x400000 + 34, &all) || !all || all->n < 1) return false;
    for (struct slist *s = all->list[0]; s; s = s->next) {
        static const char head[] = "Cert:-----BEGIN CERTIFICATE-----";
        if (strncmp(s->data, head, sizeof head - 1)) continue;
        uint8_t *der = malloc(strlen(s->data));
        if (!der) return false;
        size_t n = 0;
        uint32_t bits = 0;
        int have = 0;
        for (const char *p = s->data + sizeof head - 1; *p && *p != '-' && *p != '='; p++) {
            int v = *p >= 'A' && *p <= 'Z' ? *p - 'A' : *p >= 'a' && *p <= 'z' ? *p - 'a' + 26 : *p >= '0' && *p <= '9' ? *p - '0' + 52 : *p == '+' ? 62 : *p == '/' ? 63 : -1;
            if (v < 0) continue;
            bits = bits << 6 | (uint32_t)v, have += 6;
            if (have >= 8) have -= 8, der[n++] = (uint8_t)(bits >> have);
        }
        sha256_hex(der, n, out);
        free(der);
        return n > 0;
    }
    return false;
}

static void curl_leave(Line *l) {
    if (l->curl && l->multi) curl.leave(l->multi, l->curl);
    if (l->curl) curl.end(l->curl);
    if (l->multi) curl.close(l->multi);
    l->curl = l->multi = NULL;
}

// Connects step by step, so a line that is closed meanwhile takes no further step.
static int curl_run(Line *l) {
    if (curl.join(l->multi, l->curl)) return -1;
    for (;;) {
        int busy = 0;
        if (l->closing || curl.step(l->multi, &busy)) return -1;
        if (!busy) {
            int left = 0;
            struct { int kind; void *of; union { void *any; int code; } is; } *news = curl.news(l->multi, &left);
            return news && news->kind == 1 ? news->is.code : -1;
        }
        if (curl.rest(l->multi, NULL, 0, TALK_SLICE_MS / 2, NULL)) return -1;
    }
}

// 0: connected. 60 or 51: nobody vouches for the certificate. `vouched` false: nobody is asked to.
static int hidden_dial(Line *l, const char *place, bool vouched) {
    char url[700];
    snprintf(url, sizeof url, "https://%s", place);
    curl_leave(l);
    if (!(l->multi = curl.many()) || !(l->curl = curl.begin())) return -1;
    void *c = l->curl;
    int64_t left = l->end - now_ms();
    if (left < 1) return -1;
    // The address, only connect, no signals, the time, no protocol but the one spoken, no proxy, TLS 1.2 or newer.
    curl.set(c, 10002, url), curl.set(c, 141, 1L), curl.set(c, 99, 1L), curl.set(c, 156, (long)(left < TALK_OPEN_MS ? left : TALK_OPEN_MS));
    curl.set(c, 226, 0L), curl.set(c, 10004, ""), curl.set(c, 32, 6L);
    // Without these two the other side would be believed unasked: a refusal to set them ends the try.
    if (curl.set(c, 64, vouched ? 1L : 0L) || curl.set(c, 81, vouched ? 2L : 0L) || (!vouched && curl.set(c, 172, 1L))) return -1;
    return curl_run(l);
}

static bool hidden_near(Line *l) {
    char *ip = NULL;
    struct addrinfo want = {.ai_flags = AI_NUMERICHOST}, *a = NULL;
    if (curl.tell(l->curl, 0x100000 + 32, &ip) || !ip || getaddrinfo(ip, NULL, &want, &a) || !a) return false;
    bool near = is_near(a->ai_addr);
    freeaddrinfo(a);
    return near;
}

static bool hidden_can(void) { pthread_once(&curl_once, curl_find); return curl.has; }

static bool hidden_sock(Line *l) {
    int fd = -1;
    if (curl.tell(l->curl, 0x50002C, &fd) || fd < 0) return false;
    l->fd = fd;
    return true;
}
#else
// --- Encryption: Windows' own Schannel. TLS 1.2. It is told not to judge the certificate, that is done below.

struct Tls {
    CredHandle cred;
    CtxtHandle ctx;
    bool has_cred, has_ctx, home;
    SecPkgContext_StreamSizes sizes;
    Bytes in;   // still encrypted
};

static bool hidden_can(void) { return true; }
static bool hidden_sock(Line *l) { return l->fd != BAD_SOCK; }
static bool hidden_near(Line *l) { return l->tls->home; }

static void tls_leave(Line *l) {
    if (l->tls) {
        if (l->tls->has_ctx) DeleteSecurityContext(&l->tls->ctx);
        if (l->tls->has_cred) FreeCredentialsHandle(&l->tls->cred);
        drop(&l->tls->in), free(l->tls);
    }
    if (l->fd != BAD_SOCK) sock_close(l->fd);
    l->tls = NULL, l->fd = BAD_SOCK;
}

static bool hidden_cert(Line *l, char out[65]) {
    PCCERT_CONTEXT cert = NULL;
    if (QueryContextAttributesA(&l->tls->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert) != SEC_E_OK || !cert) return false;
    sha256_hex(cert->pbCertEncoded, cert->cbCertEncoded, out);
    CertFreeCertificateContext(cert);
    return true;
}

// Whether Windows vouches for the certificate and it names this very host.
static bool tls_vouched(Line *l, const char *host) {
    wchar_t name[600];
    PCCERT_CONTEXT cert = NULL;
    PCCERT_CHAIN_CONTEXT chain = NULL;
    if (!MultiByteToWideChar(CP_UTF8, 0, host, -1, name, 600)) return false;
    if (QueryContextAttributesA(&l->tls->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert) != SEC_E_OK || !cert) return false;
    char *use = (char *)szOID_PKIX_KP_SERVER_AUTH;
    CERT_CHAIN_PARA para = {.cbSize = sizeof para, .RequestedUsage = {.dwType = USAGE_MATCH_TYPE_AND, .Usage = {.cUsageIdentifier = 1, .rgpszUsageIdentifier = &use}}};
    bool ok = CertGetCertificateChain(NULL, cert, NULL, cert->hCertStore, &para, 0, NULL, &chain) && chain;
    if (ok) {
        SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl = {.cbSize = sizeof ssl, .dwAuthType = AUTHTYPE_SERVER, .pwszServerName = name};
        CERT_CHAIN_POLICY_PARA policy = {.cbSize = sizeof policy, .pvExtraPolicyPara = &ssl};
        CERT_CHAIN_POLICY_STATUS status = {.cbSize = sizeof status};
        ok = CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &policy, &status) && !status.dwError;
        CertFreeCertificateChain(chain);
    }
    CertFreeCertificateContext(cert);
    return ok;
}

static bool raw_writes(Line *l, const uint8_t *data, size_t len);
static bool raw_more(Line *l, Bytes *into);

static bool tls_shake(Line *l, char *host) {
    struct Tls *t = l->tls;
    const DWORD want = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | ISC_REQ_MANUAL_CRED_VALIDATION;
    for (;;) {
        SecBuffer in[2] = {{(unsigned long)t->in.len, SECBUFFER_TOKEN, t->in.data}, {0, SECBUFFER_EMPTY, NULL}}, out = {0, SECBUFFER_TOKEN, NULL};
        SecBufferDesc ins = {SECBUFFER_VERSION, 2, in}, outs = {SECBUFFER_VERSION, 1, &out};
        DWORD got = 0;
        SECURITY_STATUS s = InitializeSecurityContextA(&t->cred, t->has_ctx ? &t->ctx : NULL, host, want, 0, 0, t->has_ctx ? &ins : NULL, 0, t->has_ctx ? NULL : &t->ctx, &outs, &got, NULL);
        if (s == SEC_E_OK || s == SEC_I_CONTINUE_NEEDED) t->has_ctx = true;
        bool sent = !out.cbBuffer || ((s == SEC_E_OK || s == SEC_I_CONTINUE_NEEDED) && raw_writes(l, out.pvBuffer, out.cbBuffer));
        if (out.pvBuffer) FreeContextBuffer(out.pvBuffer);
        if (!sent || (s != SEC_E_OK && s != SEC_I_CONTINUE_NEEDED && s != SEC_E_INCOMPLETE_MESSAGE)) return false;
        if (s != SEC_E_INCOMPLETE_MESSAGE) cut(&t->in, t->in.len - (in[1].BufferType == SECBUFFER_EXTRA ? in[1].cbBuffer : 0));
        if (s == SEC_E_OK) return (got & ISC_RET_CONFIDENTIALITY) && QueryContextAttributesA(&t->ctx, SECPKG_ATTR_STREAM_SIZES, &t->sizes) == SEC_E_OK;
        // A service may say more in one go than it was asked: what is there already is read first.
        if ((s == SEC_E_INCOMPLETE_MESSAGE || !t->in.len) && (t->in.len > TALK_ALL || !raw_more(l, &t->in))) return false;
    }
}

static int hidden_dial(Line *l, const char *place, bool vouched) {
    char host[600];
    snprintf(host, sizeof host, "%s", place);
    char *port = strrchr(host, ':'), *name = host;
    if (!port || l->closing) return -1;
    *port++ = 0;
    size_t n = strlen(host);
    if (n > 2 && host[0] == '[' && host[n - 1] == ']') host[n - 1] = 0, name++;
    tls_leave(l);
    if (!(l->tls = calloc(1, sizeof *l->tls))) return -1;
    SCHANNEL_CRED how = {.dwVersion = SCHANNEL_CRED_VERSION, .grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT,
        .dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO};
    if (AcquireCredentialsHandleA(NULL, (char *)UNISP_NAME_A, SECPKG_CRED_OUTBOUND, NULL, &how, NULL, NULL, &l->tls->cred, NULL) != SEC_E_OK) return -1;
    l->tls->has_cred = true;
    struct addrinfo want = {.ai_socktype = SOCK_STREAM, .ai_flags = AI_NUMERICSERV}, *all = NULL;
    if (getaddrinfo(name, port, &want, &all)) return -1;
    gives(l, TALK_OPEN_MS);
    for (struct addrinfo *a = all; a && l->fd == BAD_SOCK && !l->closing; a = a->ai_next)
        if (reach(l, a)) l->tls->home = is_near(a->ai_addr);
    freeaddrinfo(all);
    if (l->fd == BAD_SOCK || !tls_shake(l, name)) return -1;
    return !vouched || tls_vouched(l, name) ? 0 : 60;
}
#endif

static bool open_hidden(Line *l, const char *place) {
    if (!hidden_can()) return fails(l, TALK_NO_TLS, "no-tls"), false;
    char shown[65] = "";
    if (*l->pin) {
        // The person vouched for one certificate: that one, and no other, whoever else vouches for it.
        if (hidden_dial(l, place, false)) return fails(l, TALK_CUT, "unreachable"), false;
        if (!hidden_cert(l, shown) || strcmp(shown, l->pin)) return fails(l, TALK_CERT, "changed"), false;
    } else {
        int code = hidden_dial(l, place, true);
        if (code == 60 || code == 51) {
            char note[100] = "untrusted";
            // Asked about only in the local network. Nothing was sent, and this connection is dropped.
            if (!hidden_dial(l, place, false) && hidden_near(l) && hidden_cert(l, shown)) snprintf(note, sizeof note, "unknown %s", shown);
            return fails(l, TALK_CERT, note), false;
        }
        if (code) return fails(l, TALK_CUT, "unreachable"), false;
    }
    return hidden_sock(l) || (fails(l, TALK_CUT, "unreachable"), false);
}
// --- Bytes

// One send that does not wait. Closing takes the same lock, so after it not one more byte goes out.
static bool sends(Line *l, const uint8_t *data, size_t len, size_t *n) {
    bool ok = false;
    *n = 0;
    lock(&talk_mu);
    if (!l->closing) {
#ifndef _WIN32
        if (l->curl) {
            int code = curl.send(l->curl, data, len, n);
            ok = !code || code == 81;
        } else
#endif
        {
            long long sent = send(l->fd, (const char *)data, len, MSG_NOSIGNAL);
            ok = sent >= 0 || sock_later();
            *n = sent > 0 ? (size_t)sent : 0;
        }
    }
    unlock(&talk_mu);
    return ok;
}

static bool raw_writes(Line *l, const uint8_t *data, size_t len) {
    for (size_t at = 0, n; at < len; at += n) {
        if (!sends(l, data + at, len - at, &n)) return false;
        if (!n && !waits(l, POLLOUT)) return false;
    }
    return true;
}

// More of what comes. False when the time is over or the line was cut: then "over" is set.
static bool raw_more(Line *l, Bytes *into) {
    uint8_t some[8192];
    for (int64_t now; !l->closing && (now = now_ms()) < l->until;) {
        size_t n = 0;
        bool later;
#ifndef _WIN32
        if (l->curl) {
            int code = curl.recv(l->curl, some, sizeof some, &n);
            later = code == 81;
            if (code && !later) n = 0;
        } else
#endif
        {
            long long got = recv(l->fd, (char *)some, sizeof some, 0);
            later = got < 0 && sock_later();
            n = got > 0 ? (size_t)got : 0;
        }
        if (n) return l->came = now_ms(), add(into, some, n) || (l->over = true, false);
        if (!later) return l->over = true, false;
        l->dry = now;
        if (!waits(l, POLLIN)) return false;
    }
    return false;
}


#ifdef _WIN32
static bool writes(Line *l, const uint8_t *data, size_t len) {
    if (!l->tls) return raw_writes(l, data, len);
    const SecPkgContext_StreamSizes *z = &l->tls->sizes;
    bool ok = true;
    for (size_t at = 0; ok && at < len;) {
        size_t n = len - at < z->cbMaximumMessage ? len - at : z->cbMaximumMessage;
        Bytes all = {0};
        if (!(all.data = calloc(1, z->cbHeader + n + z->cbTrailer))) return false;
        all.len = all.room = z->cbHeader + n + z->cbTrailer;
        memcpy(all.data + z->cbHeader, data + at, n);
        SecBuffer b[4] = {{z->cbHeader, SECBUFFER_STREAM_HEADER, all.data}, {(unsigned long)n, SECBUFFER_DATA, all.data + z->cbHeader},
            {z->cbTrailer, SECBUFFER_STREAM_TRAILER, all.data + z->cbHeader + n}, {0, SECBUFFER_EMPTY, NULL}};
        SecBufferDesc d = {SECBUFFER_VERSION, 4, b};
        ok = EncryptMessage(&l->tls->ctx, 0, &d, 0) == SEC_E_OK && raw_writes(l, all.data, b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer);
        drop(&all);
        at += n;
    }
    return ok;
}

static bool more(Line *l) {
    if (!l->tls) return raw_more(l, &l->rest);
    Bytes *in = &l->tls->in;
    for (;;) {
        SECURITY_STATUS s = SEC_E_INCOMPLETE_MESSAGE;
        SecBuffer b[4] = {{(unsigned long)in->len, SECBUFFER_DATA, in->data}, {0, SECBUFFER_EMPTY, NULL}, {0, SECBUFFER_EMPTY, NULL}, {0, SECBUFFER_EMPTY, NULL}};
        SecBufferDesc d = {SECBUFFER_VERSION, 4, b};
        if (in->len) s = DecryptMessage(&l->tls->ctx, &d, 0, NULL);
        if (s == SEC_E_INCOMPLETE_MESSAGE) { if (!raw_more(l, in)) return false; continue; }
        // The end, or a new handshake in the middle: this line does not go on.
        if (s != SEC_E_OK) return l->over = true, false;
        size_t left = 0;
        bool got = false, ok = true;
        for (int i = 0; i < 4; i++) {
            if (b[i].BufferType == SECBUFFER_DATA && b[i].cbBuffer) got = true, ok = add(&l->rest, b[i].pvBuffer, b[i].cbBuffer);
            if (b[i].BufferType == SECBUFFER_EXTRA) left = b[i].cbBuffer;
        }
        cut(in, in->len - left);
        if (!ok) return l->over = true, false;
        if (got) return true;
        if (l->closing || now_ms() >= l->until) return false;
    }
}
#else
static bool writes(Line *l, const uint8_t *data, size_t len) { return raw_writes(l, data, len); }
static bool more(Line *l) { return raw_more(l, &l->rest); }
#endif

// --- WebSocket

static bool frame(Line *l, int kind, const uint8_t *data, size_t len) {
    uint8_t head[8] = {(uint8_t)(0x80 | kind)}, *key;
    size_t n = 2;
    if (len < 126) head[1] = (uint8_t)(0x80 | len);
    else if (len <= 65535) head[1] = 0x80 | 126, head[2] = (uint8_t)(len >> 8), head[3] = (uint8_t)len, n = 4;
    else return false;
    key = head + n;
    if (!random_bytes(key, 4)) return false;
    Bytes all = {0};
    bool ok = add(&all, head, n + 4) && add(&all, data, len);
    if (ok) for (size_t i = 0; i < len; i++) all.data[n + 4 + i] ^= key[i & 3];
    ok = ok && writes(l, all.data, all.len);
    drop(&all);
    return ok;
}

// The next whole message, in `part`. False: silent, or "over" when the line cannot go on.
static bool message(Line *l) {
    int64_t came = l->came;
    for (;;) {
        size_t n = 2, len, wide;
        while (l->rest.len < 2) if (!more(l)) return false;
        const uint8_t *b = l->rest.data;
        wide = (b[1] & 127) == 126 ? 2 : (b[1] & 127) == 127 ? 8 : 0;
        int kind = b[0] & 15;
        bool last = b[0] & 0x80;
        // What comes from there is never masked, and nothing was agreed on for the three spare bits.
        if (b[1] & 128 || b[0] & 0x70 || (kind > 2 && kind < 8) || kind > 10 || (kind > 7 && (wide || !last))) return l->over = true, false;
        while (l->rest.len < n + wide) if (!more(l)) return false;
        len = l->rest.data[1] & 127;
        if (wide) for (len = 0; n < 2 + wide; n++) {
            if (len > TALK_MOST) break;
            len = len << 8 | l->rest.data[n];
        }
        // An empty piece is not free: else a flood of them keeps this thread busy for the whole wait.
        l->flood += len + TALK_FRAME;
        if (len > TALK_MOST || l->flood > TALK_FLOOD || (kind < 3 && l->part.len + len + l->parts * TALK_PIECE > TALK_MOST)) return fails(l, TALK_LONG, "too-long"), false;
        while (l->rest.len < n + len) if (!more(l)) return false;
        // Nothing is said after a goodbye.
        if (kind == 8) return drop(&l->rest), l->over = true, false;
        if (kind == 9 && !frame(l, 10, l->rest.data + n, len)) return l->over = true, false;
        if (kind < 3 && !add(&l->part, l->rest.data + n, len)) return l->over = true, false;
        cut(&l->rest, n + len);
        // A sign of life is no text: it does not end a pause. What came behind it in the same read does.
        if (kind > 8 && !l->rest.len) l->came = came;
        if (kind < 3) l->parts++, came = l->came;
        if (kind < 3 && last) return l->parts = 0, true;
    }
}

static bool upgrade(Line *l, const char *place, const char *way) {
    static const char signs[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t raw[21];
    char key[25], ask[1500];
    if (!random_bytes(raw, sizeof raw)) return false;
    for (int i = 0; i < 21; i++) key[i] = signs[raw[i] & 63];
    memcpy(key + 21, "A==", 4);
    int n = snprintf(ask, sizeof ask, "GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: %s\r\n\r\n", *way ? way : "/", place, key);
    if (n < 0 || (size_t)n >= sizeof ask || !writes(l, (const uint8_t *)ask, (size_t)n)) return false;
    for (size_t at = 0;;) {
        for (; at + 4 <= l->rest.len; at++) if (!memcmp(l->rest.data + at, "\r\n\r\n", 4)) {
            if (l->rest.len < 12 || memcmp(l->rest.data, "HTTP/1.1 101", 12)) return false;
            cut(&l->rest, at + 4);
            return true;
        }
        if (l->rest.len > 16384 || !more(l)) return false;
    }
}

static bool opens(Line *l) {
    char place[600];
    const char *from = strstr(l->address, "://");
    if (!from) return fails(l, TALK_CUT, "unreachable"), false;
    snprintf(place, sizeof place, "%s", from + 3);
    char way[600] = "", *slash = strchr(place, '/');
    if (slash) snprintf(way, sizeof way, "%s", slash), *slash = 0;
    char dialled[600];
    memcpy(dialled, place, sizeof dialled);
    l->ws = !strncmp(l->address, "ws", 2);
    bool hidden = !strncmp(l->address, "wss:", 4) || !strncmp(l->address, "tls:", 4);
    if (hidden ? !open_hidden(l, place) : !open_plain(l, dialled)) {
        if (!l->over) fails(l, TALK_CUT, "unreachable");
        return false;
    }
    gives(l, TALK_WAIT_MS);
    if (l->ws && !upgrade(l, place, way)) return fails(l, TALK_CUT, "no-websocket"), false;
    return l->open = true;
}

// --- Telling and hearing

static bool begins(const uint8_t *at, size_t len, const uint8_t *start, size_t n) {
    if (len < n) return false;
    for (size_t i = 0; i < n; i++) if (start[i] != '?' && start[i] != at[i]) return false;
    return true;
}

static uint32_t u32_at(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static bool holds(const uint8_t *in, size_t len, const uint8_t *what, size_t n) {
    if (!n) return true;
    for (size_t i = 0; i + n <= len; i++) if (!memcmp(in + i, what, n)) return true;
    return false;
}

static bool put(Bytes *b, const void *data, size_t n) {
    uint8_t size[4] = {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    return add(b, size, 4) && add(b, data, n);
}

// Where the piece behind the one at `at` begins.
static size_t next(const Bytes *b, size_t at) { return at + 4 + u32_at(b->data + at); }

// How many CR `rest` begins with. They end the line before, of a device that says LF CR: the next line begins behind them.
static size_t ended(const Line *l) {
    size_t n = 0;
    while (n < l->rest.len && l->rest.data[n] == '\r') n++;
    return n;
}

// Whether text lies behind the whole lines or messages that were taken: one that began and has no end yet.
static bool halfway(const Line *l) { return l->ws ? l->parts || l->rest.len : l->rest.len > ended(l); }

// One more whole line or message, into `ready`. False: silent, or "over".
static bool pulls(Line *l) {
    if (l->ws) {
        if (!message(l)) return false;
        bool ok = put(&l->ready, l->part.data, l->part.len);
        drop(&l->part);
        return ok || (l->over = true, false);
    }
    for (size_t at = 0;;) {
        for (; at < l->rest.len; at++) {
            if (l->rest.data[at] != '\n') continue;
            if (at + 1 > TALK_MOST) return fails(l, TALK_LONG, "too-long"), false;
            // Every CR before the LF belongs to the end: some devices say CR CR LF.
            size_t from = ended(l), to = at;
            while (to > from && l->rest.data[to - 1] == '\r') to--;
            bool ok = put(&l->ready, l->rest.data + from, to - from);
            cut(&l->rest, at + 1);
            return ok || (l->over = true, false);
        }
        if (l->rest.len > TALK_MOST) return fails(l, TALK_LONG, "too-long"), false;
        if (!more(l)) return false;
    }
}

// How much is looked at before and behind the pieces.
static size_t around(const Line *l) { return l->longest > TALK_LOOK ? l->longest : TALK_LOOK; }

// Heard or dropped: only its end is kept, for the next look at the passwords.
static void leaves(Line *l, size_t n) {
    for (size_t at = 0; at < n && l->secrets.len; at = next(&l->ready, at)) {
        if (!add(&l->before, l->ready.data + at + 4, u32_at(l->ready.data + at))) l->over = true;
        if (l->before.len > around(l)) cut(&l->before, l->before.len - around(l));
    }
    cut(&l->ready, n);
}

// A password may be cut over two pieces, so none is looked at before what stands behind it decided: a pause after it, or more
// text than a password takes. A pause inside the next line is none: the line before is held until that one ends. Which text it
// is makes no difference, else the wait would answer guesses.
// Returns the end of the pieces that are decided: `from` when the wait ended before any was.
static size_t settles(Line *l, size_t from) {
    int64_t until = l->until, began = now_ms();
    int status = l->status;
    char note[sizeof l->note];
    memcpy(note, l->note, sizeof note);
    // The text behind the first piece: whole pieces, and the beginning of the next one.
    size_t text = 0, tail = 0;
    for (size_t at = next(&l->ready, from); at < l->ready.len; at = next(&l->ready, at)) text += u32_at(l->ready.data + at);
    bool quiet = false;
    // A flood goes on to twice the look, so it is cleaned in large steps and not one by one.
    while (!quiet && !l->closing && text + tail < 2 * around(l)) {
        int64_t now = now_ms(), calm = l->came + TALK_QUIET_MS, stop = began + TALK_QUIET_MS;
        bool enough = text + tail >= l->longest;
        if (now >= until || (enough && now >= stop)) break;
        // Once the pause is long enough the line is asked a last time: this thread may have slept through what came.
        l->until = calm <= now ? now + 2 : enough && stop < calm ? stop : calm;
        // Half a line or message: only its end, enough text or the end of the talk changes anything.
        if (calm <= now && halfway(l)) l->until = now + TALK_QUIET_MS;
        if (l->until > until) l->until = until;
        size_t at = l->ready.len;
        if (pulls(l)) {
            text += u32_at(l->ready.data + at), tail = 0;
            if (l->ready.len > TALK_UNDECIDED) { fails(l, TALK_LONG, "too-long"); break; }
            continue;
        }
        tail = l->part.len + (l->ws ? 0 : l->rest.len - ended(l));
        if (!l->over) { quiet = l->dry >= l->came + TALK_QUIET_MS && !halfway(l); continue; }
        // Cut. Nothing comes any more, but another line may be opened at once: the pause is the same.
        if (halfway(l) || l->came + TALK_QUIET_MS > until) break;
        lock(&talk_mu);
        for (int64_t left; !l->closing && (left = l->came + TALK_QUIET_MS - now_ms()) > 0;) cond_rest(&l->wake, &talk_mu, left);
        unlock(&talk_mu);
        quiet = true;
    }
    l->until = until;
    size_t end = from, left = text + tail;
    if (quiet) end = l->ready.len;
    // `left` is the text behind the piece at `end`.
    else while (end < l->ready.len && left >= l->longest) {
        end = next(&l->ready, end);
        if (end < l->ready.len) left -= u32_at(l->ready.data + end);
    }
    if (end > from) l->status = status, memcpy(l->note, note, sizeof note);
    return end;
}

// Blood takes the passwords out of ready[0..end]. It is the only one who knows their spellings, and the text goes no other way.
static bool cleans(Line *l, size_t end, Bytes *clean) {
    Answer *a = calloc(1, sizeof *a);
    if (!a) return false;
    Bytes *b = &a->heard, after = {0};
    uint8_t size[4] = {(uint8_t)l->secrets.len, (uint8_t)(l->secrets.len >> 8), (uint8_t)(l->secrets.len >> 16), (uint8_t)(l->secrets.len >> 24)};
    bool ok = true;
    for (size_t at = end; at < l->ready.len && after.len < around(l); at = next(&l->ready, at)) ok = ok && add(&after, l->ready.data + at + 4, u32_at(l->ready.data + at));
    if (after.len < around(l)) ok = ok && add(&after, l->part.data, l->part.len) && (l->ws || add(&after, l->rest.data + ended(l), l->rest.len - ended(l)));
    if (after.len > around(l)) after.len = around(l);
    ok = ok && add(b, size, 4) && add(b, l->secrets.data, l->secrets.len) && put(b, l->before.data, l->before.len) && put(b, after.data, after.len) && add(b, l->ready.data, end);
    drop(&after);
    if (!ok) return drop(b), free(a), false;
    int64_t stop = now_ms() + TALK_CLEAN_MS;
    lock(&talk_mu);
    if (l->closing) return unlock(&talk_mu), drop(b), free(a), false;
    a->host = l->host, a->req = l->req, a->owner = l->owner, a->status = TALK_ASKS;
    l->cleaned = false;
    answer_push(a);
    uint64_t host = l->host;
    unlock(&talk_mu);
    blood_ui_post_event(host, 9, 0, 414, 0); // SWITCHBLADE_EV_MENU, SWITCHBLADE_MENU_HTTP_READY
    lock(&talk_mu);
    for (int64_t left; !l->closing && !l->cleaned && (left = stop - now_ms()) > 0;) cond_rest(&l->wake, &talk_mu, left);
    ok = l->cleaned && !l->closing;
    drop(clean);
    if (ok) *clean = l->clean, l->clean = (Bytes){0};
    unlock(&talk_mu);
    // As many pieces as were asked about, or nothing of it is believed.
    size_t asked = 0, got = 0, at = 0;
    for (size_t p = 0; p < end; p = next(&l->ready, p)) asked++;
    while (ok && at < clean->len) ok = clean->len - at >= 4 && u32_at(clean->data + at) <= clean->len - at - 4 && (at = next(clean, at), got++, true);
    return ok && asked == got;
}

// What was waited for, or false. `other`: whole lines or a message came, but not the one: `out` holds it.
static bool hears(Line *l, const uint8_t *what, size_t n, Bytes *out, bool *other) {
    gives(l, TALK_WAIT_MS);
    l->flood = 0, l->held = *other = false;
    Bytes clean = {0};
    size_t seen = 0, size = 0;    // the pieces of `ready` before `seen` were looked at; `size` is their text
    size_t from = 0, to = 0;      // in the text that is given: what is handed on
    bool found = false, broken = false;
    while (!found && !broken) {
        if (seen == l->ready.len) { if (pulls(l)) continue; break; }
        size_t end = l->ready.len;
        if (l->secrets.len) {
            end = settles(l, seen);
            if (end == seen) { l->held = true; break; }
            if (!cleans(l, end, &clean)) { l->over = true; drop(&clean); return false; }
        }
        // With a password only the cleaned text is looked at from here on: the raw one tells nothing.
        const Bytes *text = l->secrets.len ? &clean : &l->ready;
        size_t raw = l->secrets.len ? 0 : seen, at = raw, last = 0;
        while (raw < end && !found) {
            size_t len = u32_at(text->data + at);
            const uint8_t *piece = text->data + at + 4;
            if (raw >= seen) {
                found = l->ws ? holds(piece, len, what, n) : begins(piece, len, what, n);
                size += u32_at(l->ready.data + raw) + 2;
            }
            last = raw, from = at, raw = next(&l->ready, raw), at = next(text, at);
        }
        seen = raw, to = at;
        if (!l->ws) from = 0;
        // A message that was not waited for makes room for the next one; the last one stays to be given back.
        else if (!found && last) {
            leaves(l, last), seen -= last;
            if (l->secrets.len) cut(&clean, from);
            to -= from, from = 0;
        }
        if (!l->ws && size > TALK_MOST + 2) fails(l, TALK_LONG, "too-long"), broken = true;
    }
    // Half a line or message came: nobody can go on from there.
    if (!found && halfway(l)) l->over = true;
    *other = !found && seen && l->status == TALK_OK && !l->closing;
    if (found || *other) {
        const Bytes *text = l->secrets.len ? &clean : &l->ready;
        // A message is heard alone, a line with those before it.
        for (size_t p = from; p < to; p = next(text, p))
            if ((p > from && !add(out, "\r\n", 2)) || !add(out, text->data + p + 4, u32_at(text->data + p))) { l->over = true, found = *other = false; break; }
        leaves(l, seen);
    }
    if (l->held) leaves(l, l->ready.len);
    drop(&clean);
    return found;
}

static bool tells(Line *l, const uint8_t *text, size_t n) {
    gives(l, TALK_WAIT_MS);
    if (l->ws) return frame(l, 1, text, n);
    Bytes all = {0};
    bool ok = add(&all, text, n) && add(&all, "\r\n", 2) && writes(l, all.data, all.len);
    drop(&all);
    return ok;
}

// Steps: 's' (a password to look for), 't' or 'h', four bytes of length, the text. Heard: four bytes of length, the text.
static void talks(Line *l, const Bytes *steps, Bytes *heard) {
    l->status = TALK_OK, l->note[0] = 0;
    l->end = now_ms() + l->all_ms;
    drop(&l->secrets);
    l->longest = 256;
    for (size_t at = 0; at + 5 <= steps->len; at += 5 + u32_at(steps->data + at + 1)) {
        if (steps->data[at] != 's') continue;
        size_t n = u32_at(steps->data + at + 1);
        if (!put(&l->secrets, steps->data + at + 5, n)) return fails(l, TALK_CUT, "cut");
        // Base64 with each letter as \u0041, in lines. In coarse steps, so that the wait does not tell how long a password is.
        while (l->longest < 10 * n + 64 && l->longest < TALK_LOOK_MOST) l->longest *= 2;
    }
    if (!l->open && !opens(l)) return;
    size_t count = 0;
    for (size_t at = 0; at + 5 <= steps->len;) {
        uint8_t kind = steps->data[at];
        size_t n = u32_at(steps->data + at + 1);
        const uint8_t *text = steps->data + at + 5;
        at += 5 + n;
        if (kind == 's') continue;
        Bytes one = {0};
        bool other = false, ok = kind == 't' ? tells(l, text, n) : hears(l, text, n, &one, &other);
        if ((ok && kind == 'h') || other) {
            if (heard->len + one.len > TALK_ALL) fails(l, TALK_LONG, "too-long"), ok = other = false;
            else if (!put(heard, one.data, one.len)) l->over = true, ok = other = false;
            else count++;
        }
        drop(&one);
        if (ok) continue;
        // A message that was told in part leaves the other side in the middle of it.
        if (kind == 't') l->over = true;
        if (l->status == TALK_OK) {
            l->status = count ? TALK_PART : l->over ? TALK_CUT : TALK_SILENT;
            snprintf(l->note, sizeof l->note, "%s", other ? l->held ? "other-line, held" : "other-line" : l->held ? "held" : l->over ? "cut" : "silent");
        }
        return;
    }
}

// --- The thread of a line

static void line_free(Line *l) {
#ifndef _WIN32
    // The person closed it: not even a goodbye goes out.
    if (l->closing && l->fd != BAD_SOCK) shutdown(l->fd, SHUT_RDWR);
    if (l->curl || l->multi) curl_leave(l), l->fd = BAD_SOCK;
#else
    if (l->tls) tls_leave(l);
#endif
    if (l->fd != BAD_SOCK) sock_close(l->fd);
    drop(&l->rest), drop(&l->steps), drop(&l->part), drop(&l->ready), drop(&l->before), drop(&l->secrets), drop(&l->clean);
    cond_end(&l->wake);
    free(l);
}

static void line_run(Line *l) {
    int64_t used = now_ms();
    lock(&talk_mu);
    while (!l->closing) {
        if (!l->req) {
            int64_t left = used + TALK_REST_MS - now_ms();
            if (left <= 0) break;
            cond_rest(&l->wake, &talk_mu, left);
            continue;
        }
        Bytes steps = l->steps, heard = {0};
        l->steps = (Bytes){0};
        unlock(&talk_mu);
        talks(l, &steps, &heard);
        drop(&steps), drop(&l->secrets);
        Answer *a = calloc(1, sizeof *a);
        lock(&talk_mu);
        uint64_t host = 0;
        if (a && !l->closing) {
            *a = (Answer){.host = l->host, .req = l->req, .owner = l->owner, .status = l->status, .heard = heard};
            memcpy(a->note, l->note, sizeof a->note);
            answer_push(a), host = l->host;
        } else { drop(&heard); free(a); }
        l->req = 0, used = now_ms();
        if (l->over) l->closing = true;
        if (host) {
            unlock(&talk_mu);
            blood_ui_post_event(host, 9, 0, 414, 0); // SWITCHBLADE_EV_MENU, SWITCHBLADE_MENU_HTTP_READY
            lock(&talk_mu);
        }
    }
    for (Line **p = &talk_lines; *p; p = &(*p)->next) if (*p == l) { *p = l->next; break; }
    unlock(&talk_mu);
    line_free(l);
}

#ifdef _WIN32
static unsigned __stdcall line_main(void *l) { line_run(l); return 0; }
static bool line_start(Line *l) {
    uintptr_t t = _beginthreadex(NULL, 0, line_main, l, 0, NULL);
    if (t) CloseHandle((HANDLE)t);
    return t != 0;
}
#else
static void *line_main(void *l) { line_run(l); return NULL; }
static bool line_start(Line *l) {
    pthread_t t;
    if (pthread_create(&t, NULL, line_main, l)) return false;
    pthread_detach(t);
    return true;
}
#endif

// --- For Blood. Every call returns at once.

// 1: under way. 0: refused. 2: this line is busy, or the extension has as many as it may.
uint64_t talk_native_send(uint64_t host, uint64_t req, uint64_t owner, uint64_t all_ms, const uint8_t *address, uint64_t address_len,
    const uint8_t *pin, uint64_t pin_len, const uint8_t *steps, uint64_t steps_len) {
    if (!req || !owner || !address_len || address_len >= sizeof((Line *)0)->address || (pin_len && pin_len != 64) || !steps_len) return 0;
    size_t count = 0;
    for (uint64_t at = 0; at < steps_len;) {
        if (steps_len - at < 5 || (steps[at] != 't' && steps[at] != 'h' && steps[at] != 's')) return 0;
        count += steps[at] != 's';
        uint32_t n = u32_at(steps + at + 1);
        if (n >= TALK_MOST || n > steps_len - at - 5) return 0;
        at += 5 + (uint64_t)n;
    }
    if (!count || count > TALK_STEPS || memchr(address, 0, address_len)) return 0;
#ifdef _WIN32
    static atomic_int began;
    WSADATA data;
    if (!began && !WSAStartup(MAKEWORD(2, 2), &data)) began = 1;
#endif
    char to[600];
    memcpy(to, address, address_len), to[address_len] = 0;
    uint64_t result = 2;
    lock(&talk_mu);
    Line *l = NULL;
    int all = 0, own = 0;
    for (Line *x = talk_lines; x; x = x->next) {
        all++;
        if (x->owner != owner || x->closing) continue;
        own++;
        if (!strcmp(x->address, to)) l = x;
    }
    bool fresh = !l;
    if (fresh && all < TALK_LINES && own < TALK_OWNER_LINES && (l = calloc(1, sizeof *l))) {
        l->host = host, l->owner = owner, l->fd = BAD_SOCK;
        memcpy(l->address, to, address_len + 1);
        memcpy(l->pin, pin, pin_len);
        cond_new(&l->wake);
    }
    if (l && !l->req) {
        result = 1;
        l->all_ms = (int64_t)all_ms;
        if (!add(&l->steps, steps, steps_len)) result = 0;
        if (result && fresh) {
            l->req = req, l->next = talk_lines, talk_lines = l;
            if (!line_start(l)) talk_lines = l->next, result = 0;
        } else if (result) l->req = req, cond_wake(&l->wake);
        if (!result && fresh) line_free(l);
        else if (!result) drop(&l->steps);
    }
    unlock(&talk_mu);
    return result;
}

// Closes the line of one talk (req), every line of an extension's screen (owner), or all lines (owner TALK_EVERY, for Quit).
// Afterwards not one more byte goes out and no answer comes, also not one that waited here.
#define TALK_EVERY 0x7fffffffffffffffULL
uint64_t talk_native_close(uint64_t req, uint64_t owner) {
    uint64_t n = 0;
    lock(&talk_mu);
    for (Line *l = talk_lines; l; l = l->next)
        if ((req && l->req == req) || (owner && (l->owner == owner || owner == TALK_EVERY))) l->closing = true, cond_wake(&l->wake), n++;
    for (Answer **p = &talk_answers; *p;) {
        Answer *a = *p;
        if (!((req && a->req == req) || (owner && (a->owner == owner || owner == TALK_EVERY)))) { p = &a->next; continue; }
        *p = a->next;
        drop(&a->heard), free(a);
    }
    unlock(&talk_mu);
    return n;
}

// The cleaned pieces of the line that asked with status TALK_ASKS: four bytes of length, the text.
uint64_t talk_native_clean(uint64_t req, const uint8_t *text, uint64_t len) {
    uint64_t ok = 0;
    lock(&talk_mu);
    for (Line *l = talk_lines; l; l = l->next) if (req && l->req == req && !l->closing && !l->cleaned) {
        drop(&l->clean);
        l->cleaned = add(&l->clean, text, len), ok = l->cleaned;
        cond_wake(&l->wake);
    }
    unlock(&talk_mu);
    return ok;
}

// The next answer for this window: 8 bytes request, 4 status, 4 length of the note, the note, then what was heard. Returns the
// size; when it is larger than the room, nothing is taken. 0: nothing there.
uint64_t talk_native_drain(uint64_t host, uint8_t *out, uint64_t room) {
    uint64_t size = 0;
    lock(&talk_mu);
    for (Answer **p = &talk_answers; *p; p = &(*p)->next) {
        Answer *a = *p;
        if (a->host != host) continue;
        uint32_t note = (uint32_t)strlen(a->note), status = (uint32_t)a->status;
        size = 16 + note + a->heard.len;
        if (size > room) break;
        for (int i = 0; i < 8; i++) out[i] = (uint8_t)(a->req >> (8 * i));
        for (int i = 0; i < 4; i++) out[8 + i] = (uint8_t)(status >> (8 * i)), out[12 + i] = (uint8_t)(note >> (8 * i));
        memcpy(out + 16, a->note, note);
        if (a->heard.len) memcpy(out + 16 + note, a->heard.data, a->heard.len);
        *p = a->next;
        drop(&a->heard), free(a);
        break;
    }
    unlock(&talk_mu);
    return size;
}
