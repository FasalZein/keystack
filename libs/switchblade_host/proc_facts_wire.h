// Shared text form of process facts, read by src/system/proc_wire.blood. Header-only, libc only.
// First line: "facts\t<self_pid>\t<self_uid>". Then one line per process, 13 tab-separated fields:
//   pid ppid uid owner start_us cpu_x10 rss_bytes connections system exe cwd name listeners
// "?" means unknown (never 0). listeners: "?" unknown, "" none, else comma-separated
// "<kind>|<addr>|<port>" with kind 4 (TCP IPv4), 6 (TCP IPv6), u (UDP IPv4), v (UDP IPv6),
// t (TCP, family not reported). Text fields have tabs, newlines and commas/pipes replaced.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { PF_STOP_SENT = 1, PF_STOP_GONE = 2, PF_STOP_REUSED = 3, PF_STOP_NOT_OWNER = 4,
       PF_STOP_NO_GRACEFUL = 5, PF_STOP_DENIED = 6, PF_STOP_REFUSED = 7,
       PF_STOP_EXE = 8, PF_STOP_LISTENERS = 9, PF_STOP_CONNECTIONS = 10, PF_STOP_NETWORK_UNKNOWN = 11 };

#define PF_MAX_LISTENERS 64

typedef struct { char kind; char addr[48]; unsigned port; } PfListener;

typedef struct {
    long long pid, ppid, uid;            // -1 unknown (pid always known)
    const char *owner, *exe, *cwd, *name; // NULL unknown
    long long start_us, cpu_x10, rss, conns; // -1 unknown
    int system;                          // -1 unknown, 0 no, 1 yes
    bool listeners_known;
    int nlisteners;
    PfListener listeners[PF_MAX_LISTENERS];
} PfFacts;

typedef struct { uint8_t *buf; uint64_t cap, len; bool ok; } PfWire;

static inline void pf_facts_init(PfFacts *f) {
    memset(f, 0, sizeof *f);
    f->ppid = f->uid = f->start_us = f->cpu_x10 = f->rss = f->conns = -1;
    f->system = -1;
}

static inline void pf_facts_listener(PfFacts *f, char kind, const char *addr, unsigned port) {
    for (int i = 0; i < f->nlisteners; i++)
        if (f->listeners[i].kind == kind && f->listeners[i].port == port && strcmp(f->listeners[i].addr, addr) == 0) return;
    if (f->nlisteners >= PF_MAX_LISTENERS) { f->listeners_known = false; return; }  // too many: not complete
    PfListener *l = &f->listeners[f->nlisteners++];
    l->kind = kind; l->port = port;
    snprintf(l->addr, sizeof l->addr, "%s", addr);
}

// Additional entry point for reviewed, graceful stops only. Compare the actual path,
// not the wire's lossy display text; ambiguous paths must fail closed.
typedef struct {
    uint64_t uid, conns;
    const uint8_t *exe, *listeners;
    uint64_t exe_len, listeners_len;
} PfReview;

// Each observed listener must match exactly once, independent of descriptor order.
static inline uint64_t pf_check_review(const PfReview *r, const PfFacts *f) {
    if (f->uid < 0 || (uint64_t)f->uid != r->uid) return PF_STOP_NOT_OWNER;
    if (!f->exe || !r->exe || !r->exe_len || strlen(f->exe) != r->exe_len ||
        memcmp(f->exe, r->exe, r->exe_len)) return PF_STOP_EXE;
    if (!f->listeners_known || f->conns < 0) return PF_STOP_NETWORK_UNKNOWN;
    if (r->listeners_len > PF_MAX_LISTENERS * 96 || (!r->listeners && r->listeners_len)) return PF_STOP_LISTENERS;
    bool seen[PF_MAX_LISTENERS] = {false};
    int count = 0;
    for (size_t start = 0; start < r->listeners_len;) {
        size_t end = start;
        while (end < r->listeners_len && r->listeners[end] != ',') end++;
        if (end == start || end + 1 == r->listeners_len) return PF_STOP_LISTENERS;
        int i = 0;
        for (; i < f->nlisteners; i++) {
            if (seen[i]) continue;
            const PfListener *l = &f->listeners[i];
            char item[96];
            int n = snprintf(item, sizeof item, "%c|%s|%u", l->kind, l->addr, l->port);
            if (n > 0 && (size_t)n == end - start && !memcmp(item, r->listeners + start, end - start)) break;
        }
        if (i == f->nlisteners) return PF_STOP_LISTENERS;
        seen[i] = true;
        count++;
        start = end + 1;
    }
    if (count != f->nlisteners) return PF_STOP_LISTENERS;
    if ((uint64_t)f->conns != r->conns) return PF_STOP_CONNECTIONS;
    return 0;
}

static inline void pf_put(PfWire *w, const char *s, size_t n) {
    if (!w->ok || w->len + n > w->cap) { w->ok = false; return; }
    memcpy(w->buf + w->len, s, n); w->len += n;
}

static inline void pf_put_text(PfWire *w, const char *s) {
    if (!s) { pf_put(w, "?", 1); return; }
    if (!*s || (s[0] == '?' && !s[1])) { pf_put(w, "_", 1); return; }  // keep "?" for unknown
    for (; *s; s++) { char c = (*s == '\t' || *s == '\n' || *s == '\r' || *s == ',' || *s == '|') ? ' ' : *s; pf_put(w, &c, 1); }
}

static inline void pf_put_num(PfWire *w, long long v) {
    char t[32]; int n = v < 0 ? snprintf(t, sizeof t, "?") : snprintf(t, sizeof t, "%lld", v);
    pf_put(w, t, (size_t)n);
}

static inline void pf_wire_header(PfWire *w, int self_pid, unsigned self_uid) {
    char t[64]; int n = snprintf(t, sizeof t, "facts\t%d\t%u\n", self_pid, self_uid);
    pf_put(w, t, (size_t)n);
}

static inline void pf_wire_row(PfWire *w, const PfFacts *f) {
    pf_put_num(w, f->pid); pf_put(w, "\t", 1);
    pf_put_num(w, f->ppid); pf_put(w, "\t", 1);
    pf_put_num(w, f->uid); pf_put(w, "\t", 1);
    pf_put_text(w, f->owner); pf_put(w, "\t", 1);
    pf_put_num(w, f->start_us); pf_put(w, "\t", 1);
    pf_put_num(w, f->cpu_x10); pf_put(w, "\t", 1);
    pf_put_num(w, f->rss); pf_put(w, "\t", 1);
    pf_put_num(w, f->listeners_known ? f->conns : -1); pf_put(w, "\t", 1);
    pf_put_num(w, f->system); pf_put(w, "\t", 1);
    pf_put_text(w, f->exe); pf_put(w, "\t", 1);
    pf_put_text(w, f->cwd); pf_put(w, "\t", 1);
    pf_put_text(w, f->name ? f->name : "_"); pf_put(w, "\t", 1);
    if (!f->listeners_known) pf_put(w, "?", 1);
    else for (int i = 0; i < f->nlisteners; i++) {
        char t[96];
        int n = snprintf(t, sizeof t, "%s%c|%s|%u", i ? "," : "", f->listeners[i].kind, f->listeners[i].addr, f->listeners[i].port);
        pf_put(w, t, (size_t)n);
    }
    pf_put(w, "\n", 1);
}
