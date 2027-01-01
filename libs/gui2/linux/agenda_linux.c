// Read-only agenda and address book. File imports use no desktop service. The
// optional Evolution clients use D-Bus and are loaded only on a requested read.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gui2_linux.h"
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    uint64_t host, generation;
    bool contacts, overflow;
    time_t from, until;
    char path[PATH_MAX], out[524288];
    size_t used, count, bytes, skipped, repeating, files, steps, zone_reads;
} Agenda;

// Leave space for a complete diagnostic even if the last record won't fit.
#define AGENDA_LIMIT (sizeof(((Agenda *)0)->out) - 256)
static void agenda_put(Agenda *j, const char *format, ...) {
    if (j->overflow) return;
    va_list args;
    va_start(args, format);
    int n = vsnprintf(j->out + j->used, AGENDA_LIMIT - j->used, format, args);
    va_end(args);
    if (n < 0 || (size_t)n >= AGENDA_LIMIT - j->used) j->overflow = true;
    else j->used += (size_t)n;
}

static void agenda_clean(char *out, size_t cap, const char *s) {
    size_t i = 0;
    while (s && *s && i + 1 < cap) {
        unsigned char b = (unsigned char)*s++;
        if (b == '\\' && *s) { b = (unsigned char)*s++; if (b == 'n' || b == 'N') b = ' '; }
        out[i++] = b < ' ' ? ' ' : (char)b;
    }
    if (s && *s) while (i && ((unsigned char)*s & 0xc0) == 0x80) { --s; --i; }
    out[i] = 0;
}

typedef struct {
    char title[512], place[512], url[1024], notes[1024], mail[512], phone[128], org[256], uid[256];
    time_t start, end;
    bool all, canceled;
} AgendaRow;

static void agenda_emit(Agenda *j, AgendaRow *r, const char *source, const char *key) {
    if (j->contacts) {
        if (!r->title[0] && !r->mail[0] && !r->phone[0]) return;
        size_t begin = j->used;
        agenda_put(j, "C\t%s:%zu\t%s\t\t\t\t%s\t\t0\t0\t0\n", r->uid[0] ? r->uid : "local", j->count, r->title, r->org);
        if (r->mail[0]) agenda_put(j, "E\tEmail\t%s\n", r->mail);
        if (r->phone[0]) agenda_put(j, "P\tPhone\t%s\n", r->phone);
        if (j->overflow) j->used = begin;
        else ++j->count;
        j->out[j->used] = 0;
        return;
    }
    if (r->canceled || r->end <= j->from || r->start >= j->until) return;
    struct tm a, b;
    if (!localtime_r(&r->start, &a) || !localtime_r(&r->end, &b)) return;
    char cal[256], id[256];
    agenda_clean(cal, sizeof(cal), source);
    agenda_clean(id, sizeof(id), key);
    agenda_put(j, "EV\t%lld\t%lld\t%d\t96\t165\t250\t%s\t%s\t%s\t%s\t%s\t\t%ld\t%ld\t%s\n",
        (long long)r->start, (long long)r->end, r->all, cal, r->title[0] ? r->title : "(Untitled)",
        r->place, r->url, r->notes, (long)a.tm_gmtoff, (long)b.tm_gmtoff, id);
    if (!j->overflow) ++j->count;
    j->out[j->used] = 0;
}

static time_t agenda_time(const char *s) {
    size_t n = strlen(s);
    if (n != 8 && n != 15 && !(n == 16 && s[15] == 'Z')) return -1;
    struct tm tm = { .tm_isdst = -1 };
    char *end = strptime(s, n == 8 ? "%Y%m%d" : "%Y%m%dT%H%M%S", &tm);
    if (!end || (size_t)(end - s) != (n == 8 ? 8u : 15u)) return -1;
    struct tm want = tm;
    time_t t = n == 16 ? timegm(&tm) : mktime(&tm);
    if (want.tm_year != tm.tm_year || want.tm_mon != tm.tm_mon || want.tm_mday != tm.tm_mday ||
        want.tm_hour != tm.tm_hour || want.tm_min != tm.tm_min || want.tm_sec != tm.tm_sec) return -1;
    return t;
}

#include "agenda_event.h"

static void agenda_finish(Agenda *j, AgendaEvent *e, AgendaRow *row, const char *source, bool complete) {
    if (j->contacts) {
        if (complete && !e->invalid) agenda_emit(j, row, source, source);
        else ++j->skipped;
        return;
    }
    size_t mark = j->used, count = j->count;
    if (!complete || !agenda_expand(j, row, e, source)) {
        j->used = mark;
        j->count = count;
        j->out[mark] = 0;
        ++j->skipped;
        if (e->repeating) ++j->repeating;
    }
    if (e->start.zone) zones.release(e->start.zone);
    if (e->end.zone) zones.release(e->end.zone);
}

static bool agenda_parse(Agenda *j, char *text, const char *source) {
    char *dst = text;
    for (char *src = text; *src; ++src) {
        if (*src == '\r') continue;
        if (*src == '\n' && (src[1] == ' ' || src[1] == '\t')) { ++src; continue; }
        *dst++ = *src;
    }
    *dst = 0;
    bool active = false, alarm = false, found = false;
    AgendaRow r = {0};
    AgendaEvent e = {0};
    char *save = NULL;
    for (char *p = strtok_r(text, "\n", &save); p && !j->overflow; p = strtok_r(NULL, "\n", &save)) {
        if (!strcasecmp(p, j->contacts ? "BEGIN:VCARD" : "BEGIN:VEVENT")) {
            if (active) agenda_finish(j, &e, &r, source, false);
            active = found = true;
            alarm = false;
            r = (AgendaRow){0};
            e = (AgendaEvent){0};
            continue;
        }
        if (!active) continue;
        if (!strcasecmp(p, j->contacts ? "END:VCARD" : "END:VEVENT")) {
            agenda_finish(j, &e, &r, source, !alarm);
            active = false;
            continue;
        }
        if (!strcasecmp(p, "BEGIN:VALARM")) { alarm = true; continue; }
        if (!strcasecmp(p, "END:VALARM")) { alarm = false; continue; }
        if (alarm) continue;
        if (strchr(p, '\x1a')) { e.invalid = true; continue; }
        char *value = strchr(p, ':');
        if (!value) { e.invalid = true; continue; }
        *value++ = 0;
        char *params = strchr(p, ';');
        if (params) *params++ = 0;
        char *group = strrchr(p, '.');
        if (group) p = group + 1;
        if (!strcasecmp(p, "FN") || !strcasecmp(p, "SUMMARY")) agenda_clean(r.title, sizeof(r.title), value);
        else if (!strcasecmp(p, "UID")) agenda_clean(r.uid, sizeof(r.uid), value);
        else if (!strcasecmp(p, "EMAIL") && !r.mail[0]) agenda_clean(r.mail, sizeof(r.mail), value);
        else if (!strcasecmp(p, "TEL") && !r.phone[0]) agenda_clean(r.phone, sizeof(r.phone), value);
        else if (!strcasecmp(p, "ORG")) agenda_clean(r.org, sizeof(r.org), value);
        else if (!strcasecmp(p, "LOCATION")) agenda_clean(r.place, sizeof(r.place), value);
        else if (!strcasecmp(p, "URL")) agenda_clean(r.url, sizeof(r.url), value);
        else if (!strcasecmp(p, "DESCRIPTION")) agenda_clean(r.notes, sizeof(r.notes), value);
        else if (!strcasecmp(p, "STATUS")) r.canceled = !strcasecmp(value, "CANCELLED");
        else if (!j->contacts) agenda_event_field(j, &e, p, params, value);
    }
    if (active) agenda_finish(j, &e, &r, source, false);
    return found;
}

static bool agenda_file(Agenda *j, int dir, const char *path, const char *name) {
    int fd = openat(dir, path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
    bool prefix = ok && st.st_size > 4194304;
    size_t n = prefix ? 4194304 : ok ? (size_t)st.st_size : 0;
    if ((prefix && !j->contacts) || n > 16777216 - j->bytes) ok = false;
    char *s = ok ? malloc(n + 1) : NULL;
    if (s) {
        j->bytes += n;
        ok = read(fd, s, n) == (ssize_t)n;
        if (ok) {
            // Quarantine embedded NULs in their record, not the whole export.
            for (size_t i = 0; i < n; ++i) if (!s[i]) s[i] = '\x1a';
            s[n] = 0;
            ok = agenda_parse(j, s, name);
            if (ok && prefix) j->overflow = true;
        }
        free(s);
    } else ok = false;
    close(fd);
    return ok;
}

static bool agenda_local(Agenda *j) {
    const char *suffix = j->contacts ? ".vcf" : ".ics";
    // O_NOFOLLOW protects only the final component of each open.
    if (j->path[0] != '/') return false;
    char path[PATH_MAX];
    strcpy(path, j->path);
    char *rest = path, *part;
    int flags = O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_RDONLY;
    int fd = open("/", flags);
    if (fd < 0) return false;
    while ((part = strsep(&rest, "/"))) {
        if (!*part) continue;
        int child = openat(fd, part, flags);
        if (child < 0) {
            const char *ext = strrchr(part, '.');
            bool ok = !rest && ext && !strcasecmp(ext, suffix) && agenda_file(j, fd, part, part);
            close(fd);
            return ok;
        }
        close(fd);
        fd = child;
    }
    DIR *dir = fdopendir(fd);
    if (!dir) { close(fd); return false; }
    struct dirent *entry;
    size_t entries = 0;
    while (!j->overflow && (entry = readdir(dir))) {
        if (++entries > 16384) { j->overflow = true; break; }
        const char *s = entry->d_name, *ext = strrchr(s, '.');
        if (*s == '.' || !ext || strcasecmp(ext, suffix)) continue;
        if (!agenda_file(j, fd, s, s)) ++j->files;
    }
    closedir(dir);
    return true;
}

// ABI-stable EDS and GLib entry points. Keep the libraries mapped for GType's
// lifetime, and do not link the launcher against optional desktop packages.
typedef struct AgendaNode { void *data; struct AgendaNode *next; } AgendaNode;
typedef int (*AgendaVisit)(void *, void *, void *, void *, void *, void **);
typedef struct {
    Agenda *job;
    const char *name, *id;
    const char *(*summary)(void *), *(*place)(void *), *(*description)(void *);
    void *(*zone)(void *);
    int (*is_date)(void *);
    char *(*ical)(void *);
    time_t (*timestamp)(void *, void *);
    void (*release)(void *);
} AgendaVisitCtx;

static time_t agenda_occurrence(AgendaVisitCtx *ctx, void *t) {
    void *zone = ctx->zone(t);
    if (zone && !ctx->is_date(t)) return ctx->timestamp(t, zone);
    char *s = ctx->ical(t);
    time_t result = s ? agenda_time(s) : -1;
    ctx->release(s);
    return result;
}

static int agenda_visit(void *item, void *start, void *end, void *data, void *cancel, void **error) {
    (void)cancel; (void)error;
    AgendaVisitCtx *ctx = data;
    AgendaRow r = { .start = agenda_occurrence(ctx, start), .end = agenda_occurrence(ctx, end), .all = ctx->is_date(start) };
    if (r.start == -1 || r.end == -1) { ++ctx->job->skipped; return 1; }
    agenda_clean(r.title, sizeof(r.title), ctx->summary(item));
    agenda_clean(r.place, sizeof(r.place), ctx->place(item));
    agenda_clean(r.notes, sizeof(r.notes), ctx->description(item));
    agenda_emit(ctx->job, &r, ctx->name, ctx->id);
    return !ctx->job->overflow;
}

static pthread_once_t agenda_once = PTHREAD_ONCE_INIT;
static void *agenda_book, *agenda_cal;
static void agenda_load(void) {
    agenda_book = dlopen("libebook-1.2.so.21", RTLD_LOCAL | RTLD_NOW);
    agenda_cal = dlopen("libecal-2.0.so.3", RTLD_LOCAL | RTLD_NOW);
    if (!agenda_cal) agenda_cal = dlopen("libecal-2.0.so.2", RTLD_LOCAL | RTLD_NOW);
}

static bool agenda_evolution(Agenda *j) {
    pthread_once(&agenda_once, agenda_load);
    void *lib = j->contacts ? agenda_book : agenda_cal;
    if (!lib) return false;
    void *(*registry)(void *, void **) = dlsym(lib, "e_source_registry_new_sync");
    AgendaNode *(*sources)(void *, const char *) = dlsym(lib, "e_source_registry_list_enabled");
    void (*unref)(void *) = dlsym(lib, "g_object_unref");
    void (*list_free)(void *, void (*)(void *)) = dlsym(lib, "g_list_free_full");
    void (*slist_free)(void *, void (*)(void *)) = dlsym(lib, "g_slist_free_full");
    void (*release)(void *) = dlsym(lib, "g_free");
    const char *(*name)(void *) = dlsym(lib, "e_source_get_display_name");
    const char *(*uid)(void *) = dlsym(lib, "e_source_get_uid");
    if (!registry || !sources || !unref || !list_free || !slist_free || !release || !name || !uid) return false;
    void *(*book)(void *, unsigned, void *, void **) = dlsym(lib, "e_book_client_connect_sync");
    int (*query)(void *, const char *, AgendaNode **, void *, void **) = dlsym(lib, "e_book_client_get_contacts_sync");
    char *(*vcard)(void *, int) = dlsym(lib, "e_vcard_to_string");
    void *(*cal)(void *, int, unsigned, void *, void **) = dlsym(lib, "e_cal_client_connect_sync");
    void (*expand)(void *, time_t, time_t, void *, AgendaVisit, void *) = dlsym(lib, "e_cal_client_generate_instances_sync");
    AgendaVisitCtx ctx = { .job = j, .release = release,
        .summary = dlsym(lib, "i_cal_component_get_summary"), .place = dlsym(lib, "i_cal_component_get_location"),
        .description = dlsym(lib, "i_cal_component_get_description"), .is_date = dlsym(lib, "i_cal_time_is_date"),
        .zone = dlsym(lib, "i_cal_time_get_timezone"), .timestamp = dlsym(lib, "i_cal_time_as_timet_with_zone"),
        .ical = dlsym(lib, "i_cal_time_as_ical_string") };
    if (j->contacts ? (!book || !query || !vcard) : (!cal || !expand || !ctx.summary || !ctx.place ||
        !ctx.description || !ctx.is_date || !ctx.zone || !ctx.timestamp || !ctx.ical)) return false;
    void *reg = registry(NULL, NULL);
    if (!reg) return false;
    AgendaNode *all = sources(reg, j->contacts ? "Address Book" : "Calendar");
    bool ok = all != NULL;
    for (AgendaNode *s = all; s && !j->overflow; s = s->next) {
        void *client = j->contacts ? book(s->data, 5, NULL, NULL) : cal(s->data, 0, 5, NULL, NULL);
        if (!client) { ok = false; continue; }
        if (j->contacts) {
            AgendaNode *items = NULL;
            if (!query(client, "#t", &items, NULL, NULL)) ok = false;
            for (AgendaNode *p = items; p && !j->overflow; p = p->next) {
                char *card = vcard(p->data, 1);
                if (card) { agenda_parse(j, card, ""); release(card); }
            }
            slist_free(items, unref);
        } else {
            ctx.name = name(s->data); ctx.id = uid(s->data);
            expand(client, j->from, j->until, NULL, agenda_visit, &ctx);
        }
        unref(client);
    }
    list_free(all, unref);
    unref(reg);
    return ok;
}

typedef struct { char path[PATH_MAX], result[524288]; uint64_t seq; } AgendaStore;
static AgendaStore agenda_store[2];
static pthread_mutex_t agenda_lock = PTHREAD_MUTEX_INITIALIZER;

static void agenda_note(Agenda *j) {
    if (!j->overflow && !j->skipped && !j->files) return;
    char note[256] = "NOTE\t";
    if (j->overflow) snprintf(note + 5, sizeof note - 5, "First %zu %s only", j->count, j->contacts ? "contacts" : "events");
    if (j->skipped) {
        const char *kind = j->contacts ? "contact" : j->repeating == j->skipped ? "repeating event" : "event";
        snprintf(note + strlen(note), sizeof note - strlen(note), "%s%zu %s%s not shown",
            j->overflow ? "; " : "", j->skipped, kind, j->skipped == 1 ? "" : "s");
    }
    if (j->files) snprintf(note + strlen(note), sizeof note - strlen(note), "%s%zu file%s skipped",
        j->overflow || j->skipped ? "; " : "", j->files, j->files == 1 ? "" : "s");
    snprintf(j->out + j->used, sizeof j->out - j->used, "%s\n", note);
}

static void *agenda_fetch(void *data) {
    Agenda *j = data;
    agenda_put(j, "STATUS\tok\n");
    bool ok = j->path[0] ? agenda_local(j) : agenda_evolution(j);
    agenda_note(j);
    AgendaStore *store = &agenda_store[j->contacts];
    pthread_mutex_lock(&agenda_lock);
    bool current = store->seq == j->generation;
    if (current) {
        const char *error = j->contacts ? "STATUS\terror\n" : "STATUS\tunavailable\n";
        strcpy(store->result, ok ? j->out : error);
    }
    pthread_mutex_unlock(&agenda_lock);
    if (current) gui2_linux_shell_post_menu(j->host, j->contacts ? SWITCHBLADE_MENU_CONTACTS_READY : SWITCHBLADE_MENU_SCHEDULE_READY, 0);
    free(j);
    return NULL;
}

static uint64_t agenda_start(uint64_t h, bool contacts, uint64_t days) {
    Agenda *j = calloc(1, sizeof(*j));
    if (!j) return 0;
    j->host = h; j->contacts = contacts;
    j->from = time(NULL) - 86400;
    j->until = j->from + (time_t)((days && days <= 1460 ? days : 90) + 1) * 86400;
    pthread_mutex_lock(&agenda_lock);
    AgendaStore *store = &agenda_store[contacts];
    j->generation = ++store->seq;
    strcpy(j->path, store->path);
    pthread_mutex_unlock(&agenda_lock);
    pthread_t thread;
    if (pthread_create(&thread, NULL, agenda_fetch, j)) { free(j); return 0; }
    pthread_detach(thread);
    return 1;
}

static uint64_t agenda_read(bool contacts, uint8_t *buf, uint64_t cap) {
    pthread_mutex_lock(&agenda_lock);
    AgendaStore *store = &agenda_store[contacts];
    size_t n = strlen(store->result);
    if (!buf || n > cap) n = 0;
    if (n) memcpy(buf, store->result, n);
    pthread_mutex_unlock(&agenda_lock);
    return n;
}

uint64_t switchblade_mac_agenda_source(uint64_t contacts, const uint8_t *path, uint64_t len) {
    if (len >= PATH_MAX || (len && (!path || path[0] != '/' || memchr(path, 0, len)))) return 0;
    pthread_mutex_lock(&agenda_lock);
    AgendaStore *store = &agenda_store[contacts != 0];
    if (len) memcpy(store->path, path, len);
    store->path[len] = 0;
    store->result[0] = 0;
    ++store->seq;
    pthread_mutex_unlock(&agenda_lock);
    return 1;
}
uint64_t switchblade_mac_schedule_request(uint64_t h, uint64_t d, uint64_t a) { (void)a; return agenda_start(h, false, d); }
uint64_t switchblade_mac_schedule_read(uint64_t h, uint8_t *b, uint64_t c) { (void)h; return agenda_read(false, b, c); }
uint64_t switchblade_mac_contacts_request(uint64_t h, uint64_t a) { (void)a; return agenda_start(h, true, 0); }
uint64_t switchblade_mac_contacts_read(uint64_t h, uint8_t *b, uint64_t c) { (void)h; return agenda_read(true, b, c); }

// Linux has no reminders list.
uint64_t switchblade_mac_reminders_request(uint64_t h, const uint8_t *wire, uint64_t len) { (void)h; (void)wire; (void)len; return 0; }
uint64_t switchblade_mac_reminders_read(uint64_t h, uint8_t *buf, uint64_t cap) { (void)h; (void)buf; (void)cap; return 0; }
