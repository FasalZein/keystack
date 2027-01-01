// Local calendar dates are kept as wall-clock seconds until each occurrence is
// resolved. Changing the process TZ would corrupt concurrent reads and the UI.
#pragma once

static pthread_once_t agenda_zone_once = PTHREAD_ONCE_INIT;
static struct {
    void *(*load)(const char *);
    int (*find)(void *, int, int64_t);
    int32_t (*offset)(void *, int);
    void (*release)(void *);
} zones;

static void agenda_load_zones(void) {
#ifdef __APPLE__ // Standalone fixture on the Mac.
    const char *lib = "libglib-2.0.0.dylib";
#else
    const char *lib = "libglib-2.0.so.0";
#endif
    void *glib = dlopen(lib, RTLD_LOCAL | RTLD_NOW);
    if (!glib) return;
    zones.find = dlsym(glib, "g_time_zone_find_interval");
    zones.offset = dlsym(glib, "g_time_zone_get_offset");
    zones.release = dlsym(glib, "g_time_zone_unref");
    if (zones.find && zones.offset && zones.release)
        zones.load = dlsym(glib, "g_time_zone_new_identifier");
}

typedef struct {
    time_t wall;
    void *zone;
    bool utc, date, set;
} AgendaDate;

static bool agenda_resolve(const AgendaDate *d, time_t wall, time_t *out) {
    if (d->utc) { *out = wall; return true; }
    if (d->zone) {
        // GLib's STANDARD and DAYLIGHT take local seconds. Use the first
        // occurrence in a fold; neither interval exists in a spring gap.
        int a = zones.find(d->zone, 0, wall), b = zones.find(d->zone, 1, wall);
        if (a < 0 || b < 0) return false;
        int32_t x = zones.offset(d->zone, a), y = zones.offset(d->zone, b);
        *out = wall - (x > y ? x : y);
        return true;
    }
    struct tm local;
    if (!gmtime_r(&wall, &local)) return false;
    local.tm_isdst = -1;
    *out = mktime(&local);
    return *out + local.tm_gmtoff == wall;
}

static bool agenda_date(Agenda *j, AgendaDate *d, char *params, const char *value) {
    if (d->set) return false;
    d->set = true;
    size_t n = strlen(value);
    d->date = n == 8;
    d->utc = n == 16 && value[15] == 'Z';
    if (!d->date && n != 15 && !d->utc) return false;
    for (size_t k = 0; k < n - d->utc; ++k) {
        if (k == 8 ? value[k] != 'T' : value[k] < '0' || value[k] > '9') return false;
    }
    char utc[17];
    snprintf(utc, sizeof utc, "%.8s%.7sZ", value, d->date ? "T000000" : value + 8);
    d->wall = agenda_time(utc);
    if (d->wall == -1) return false;
    char *param;
    while ((param = strsep(&params, ";"))) {
        if (strncasecmp(param, "TZID=", 5)) continue;
        char *name = param + 5;
        size_t len = strlen(name);
        if (len >= 2 && *name == '"' && name[len-1] == '"') { name[len-1] = 0; ++name; }
        if (d->date || d->utc || d->zone || !*name || *name == '/' || len > 128 ||
            name[strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/_+-")] ||
            ++j->zone_reads > 16384) return false;
        // GLib also accepts POSIX rules and numeric offsets. Only admit
        // identifiers backed by the system zone database, never arbitrary TZ.
        char path[160];
        snprintf(path, sizeof path, "/usr/share/zoneinfo/%s", name);
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode)) return false;
        pthread_once(&agenda_zone_once, agenda_load_zones);
        if (!zones.load || !(d->zone = zones.load(name))) return false;
    }
    return true;
}

// Parse unsigned decimal without wrapping, signs, whitespace or trailing junk.
static int agenda_number(const char **p) {
    const char *start = *p;
    int n = 0;
    while (**p >= '0' && **p <= '9') {
        if (n > 9999999) return -1;
        n = n * 10 + *(*p)++ - '0';
    }
    return start == *p ? -1 : n;
}

typedef struct {
    int64_t days, seconds;
    bool set;
} AgendaDuration;

static bool agenda_duration(AgendaDuration *span, const char *s) {
    if (span->set) return false;
    span->set = true;
    if (*s == '+') ++s;
    if (*s++ != 'P') return false;
    if (*s != 'T') {
        int n = agenda_number(&s);
        if (n < 0) return false;
        if (*s == 'W') { span->days = n * 7; return n && !s[1]; }
        if (*s++ != 'D') return false;
        span->days = n;
        if (!*s) return n > 0;
    }
    if (*s++ != 'T' || !*s) return false;
    int prev = 86400;
    while (*s) {
        int64_t n = agenda_number(&s);
        int scale = *s == 'H' ? 3600 : *s == 'M' ? 60 : *s == 'S' ? 1 : 0;
        if (n < 0 || !scale || scale >= prev) return false;
        span->seconds += n * scale;
        prev = scale;
        ++s;
    }
    return span->days || span->seconds;
}

enum AgendaFrequency { ONCE, DAILY, WEEKLY, MONTHLY, YEARLY };
typedef struct {
    enum AgendaFrequency frequency;
    int interval, count, week_start;
    struct { int day, ordinal; } by[64];
    size_t by_count;
    AgendaDate until;
} AgendaRule;

typedef struct {
    AgendaDate start, end;
    AgendaDuration span;
    AgendaRule rule;
    struct { time_t stamp; bool floating; } exceptions[256];
    size_t excluded;
    bool invalid, repeating;
} AgendaEvent;

static int agenda_weekday(const char *s) {
    const char *days[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
    for (int i = 0; i < 7; ++i) if (!strcasecmp(s, days[i])) return i;
    return -1;
}

static bool agenda_rule(Agenda *j, AgendaRule *r, char *s) {
    if (r->frequency) return false;
    r->interval = r->week_start = 1;
    char *part;
    bool interval = false, week = false, ordinal = false;
    while ((part = strsep(&s, ";"))) {
        char *key = strsep(&part, "=");
        if (!part || !*part) return false;
        if (!strcasecmp(key, "FREQ") && !r->frequency) {
            if (!strcasecmp(part, "DAILY")) r->frequency = DAILY;
            else if (!strcasecmp(part, "WEEKLY")) r->frequency = WEEKLY;
            else if (!strcasecmp(part, "MONTHLY")) r->frequency = MONTHLY;
            else if (!strcasecmp(part, "YEARLY")) r->frequency = YEARLY;
            else return false;
        } else if (!strcasecmp(key, "INTERVAL") && !interval) {
            const char *p = part;
            interval = true;
            if ((r->interval = agenda_number(&p)) <= 0 || *p) return false;
        } else if (!strcasecmp(key, "COUNT") && !r->count) {
            const char *p = part;
            if ((r->count = agenda_number(&p)) <= 0 || *p) return false;
        } else if (!strcasecmp(key, "UNTIL")) {
            if (!agenda_date(j, &r->until, NULL, part)) return false;
        } else if (!strcasecmp(key, "WKST") && !week) {
            week = true;
            if ((r->week_start = agenda_weekday(part)) < 0) return false;
        } else if (!strcasecmp(key, "BYDAY") && !r->by_count) {
            const char *p;
            while ((p = strsep(&part, ","))) {
                if (r->by_count == 64) return false;
                int n = 0;
                if (*p == '+' || *p == '-' || (*p >= '0' && *p <= '9')) {
                    bool neg = *p == '-';
                    if (neg || *p == '+') ++p;
                    n = agenda_number(&p);
                    if (n < 1 || n > 53) return false;
                    if (neg) n = -n;
                    ordinal = true;
                }
                int day = agenda_weekday(p);
                if (day < 0) return false;
                r->by[r->by_count].day = day;
                r->by[r->by_count++].ordinal = n;
            }
        } else return false;
    }
    return r->frequency && !(r->count && r->until.set) && (!ordinal || r->frequency >= MONTHLY);
}

static void agenda_event_field(Agenda *j, AgendaEvent *e, char *key, char *params, char *s) {
    if (!strcasecmp(key, "RRULE") || !strcasecmp(key, "EXRULE") || !strcasecmp(key, "RDATE")) {
        e->repeating = true;
        if (strcasecmp(key, "RRULE") || !agenda_rule(j, &e->rule, s)) e->invalid = true;
    } else if (!strcasecmp(key, "DTSTART")) e->invalid |= !agenda_date(j, &e->start, params, s);
    else if (!strcasecmp(key, "DTEND")) e->invalid |= !agenda_date(j, &e->end, params, s);
    else if (!strcasecmp(key, "DURATION")) e->invalid |= !agenda_duration(&e->span, s);
    else if (!strcasecmp(key, "EXDATE")) {
        char *value;
        while ((value = strsep(&s, ","))) {
            AgendaDate d = {0};
            char copy[256];
            if (params && strlen(params) >= sizeof copy) { e->invalid = true; return; }
            if (params) strcpy(copy, params);
            if (e->excluded >= 256 || !agenda_date(j, &d, params ? copy : NULL, value)) {
                e->invalid = true;
            } else {
                // An unqualified exception follows DTSTART's wall clock even
                // when it precedes DTSTART in the file or the system zone differs.
                size_t i = e->excluded++;
                e->exceptions[i].floating = !d.utc && !d.zone;
                e->exceptions[i].stamp = d.wall;
                if (d.zone && !agenda_resolve(&d, d.wall, &e->exceptions[i].stamp)) e->invalid = true;
            }
            if (d.zone) zones.release(d.zone);
            if (e->invalid) return;
        }
    }
}

static bool agenda_matches(const AgendaRule *r, struct tm start, struct tm t, int days) {
    int years = t.tm_year - start.tm_year;
    int months = years * 12 + t.tm_mon - start.tm_mon;
    int weeks = (days + (start.tm_wday + 7 - r->week_start) % 7) / 7;
    int period = r->frequency == WEEKLY ? weeks : r->frequency == MONTHLY ? months : r->frequency == YEARLY ? years : days;
    if (period % r->interval) return false;
    if (!r->by_count) {
        if (r->frequency == WEEKLY) return start.tm_wday == t.tm_wday;
        if (r->frequency == YEARLY && start.tm_mon != t.tm_mon) return false;
        return r->frequency < MONTHLY || start.tm_mday == t.tm_mday;
    }
    for (size_t i = 0; i < r->by_count; ++i) {
        if (r->by[i].day != t.tm_wday) continue;
        int n = r->by[i].ordinal;
        if (!n) return true;
        int index = r->frequency == YEARLY ? t.tm_yday : t.tm_mday - 1;
        if (n > 0 && index / 7 + 1 == n) return true;
        if (n < 0) {
            struct tm last = t;
            last.tm_mon = r->frequency == YEARLY ? 12 : t.tm_mon + 1;
            last.tm_mday = 0;
            timegm(&last);
            if ((last.tm_yday - t.tm_yday) / 7 + 1 == -n) return true;
        }
    }
    return false;
}

// Bound both an individual series and total work across an entire folder.
// The caller rolls back the series on exhaustion, not earlier complete rows.
enum { AGENDA_SERIES_DAYS = 150000, AGENDA_TOTAL_DAYS = 2000000 };

static bool agenda_expand(Agenda *j, AgendaRow *row, AgendaEvent *e, const char *source) {
    if (row->canceled) return true;
    if (e->invalid || !e->start.set || (e->end.set && e->span.set)) return false;
    AgendaDate *d = &e->start;
    AgendaRule *rule = &e->rule;
    struct tm first;
    if (!gmtime_r(&d->wall, &first) || !agenda_resolve(d, d->wall, &row->start)) return false;
    row->all = d->date;
    AgendaDuration span = e->span;
    if (e->end.set) {
        if (e->end.date != d->date || !agenda_resolve(&e->end, e->end.wall, &row->end) || row->end < row->start) return false;
        if (d->date) span.days = (e->end.wall - d->wall) / 86400;
        else span.seconds = row->end - row->start;
    } else if (!span.set) {
        if (d->date) span.days = 1;
        else span.seconds = 60;
    }
    if ((d->date && span.seconds) || span.days > 366000 || span.seconds > 366000LL * 86400) return false;
    // Skip history when COUNT does not require counting earlier occurrences.
    // Include ongoing events, and two extra days for zone offsets and DST.
    time_t skip = (j->from - span.seconds - d->wall) / 86400 - span.days - 2;
    int days = rule->frequency && !rule->count && skip > 0 ? (int)skip : 0;
    int seen = 0;
    for (int steps = 0; ; ++steps, ++days) {
        time_t wall = d->wall + (int64_t)days * 86400;
        if (wall > j->until + 172800 || (rule->until.set && wall > rule->until.wall + 172800)) break;
        if (rule->frequency && (steps >= AGENDA_SERIES_DAYS || ++j->steps > AGENDA_TOTAL_DAYS)) return false;
        struct tm t;
        if (!gmtime_r(&wall, &t)) return false;
        if (days && !agenda_matches(rule, first, t, days)) continue;
        if (!agenda_resolve(d, wall, &row->start)) continue;
        if (row->start >= j->until) break;
        if (rule->until.set && (rule->until.utc ? row->start : wall) > rule->until.wall) break;
        bool omit = false;
        for (size_t i = 0; i < e->excluded; ++i) {
            time_t compare = e->exceptions[i].floating ? wall : row->start;
            if (compare == e->exceptions[i].stamp) { omit = true; break; }
        }
        if (!omit) {
            row->end = row->start;
            if (span.days && !agenda_resolve(d, wall + span.days * 86400, &row->end)) return false;
            row->end += span.seconds;
            agenda_emit(j, row, source, source);
        }
        if (j->overflow || !rule->frequency || ++seen == rule->count) break;
    }
    return true;
}
