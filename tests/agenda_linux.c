// clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all tests/agenda_linux.c -o /tmp/test-agenda -lpthread
// Linux: also pass -ldl. Needs GLib >= 2.68 and system tzdata; on Homebrew run
// DYLD_FALLBACK_LIBRARY_PATH="$(brew --prefix)/lib" /tmp/test-agenda
// No EDS connection, GUI, network or personal data.
#define _GNU_SOURCE
#include <assert.h>
#include "../libs/gui2/linux/agenda_linux.c"

void gui2_linux_shell_post_menu(uint64_t host, int32_t a, int32_t b) { (void)host; (void)a; (void)b; }

static void fetch(const char *path, bool contacts) {
    Agenda *j = calloc(1, sizeof(*j));
    assert(j && realpath(path, j->path));
    j->contacts = contacts;
    j->from = 1;
    j->until = 2000000000;
    agenda_fetch(j);
}

// Exercise the published snapshot, not just the parser's return code.
static void mixed_folder(void) {
    char folder[] = "./mixed-XXXXXX", p[PATH_MAX], link[PATH_MAX];
    assert(mkdtemp(folder));
    snprintf(p, sizeof p, "%s/demo.ics", folder);
    FILE *f = fopen(p, "w");
    assert(f);
    fputs("BEGIN:VEVENT\nDTSTART:20260327T080000Z\nSUMMARY:First\nEND:VEVENT\n"
          "BEGIN:VEVENT\nDTSTART:20260327T080000Z\nRRULE:FREQ=HOURLY\nSUMMARY:Skip\nEND:VEVENT\n"
          "BEGIN:VEVENT\nDTSTART;TZID=../etc/passwd:20260327T080000\nEND:VEVENT\n"
          "BEGIN:VEVENT\nDTSTART:20260327T080000Z\nDURATION:PT99999999999999999999S\nEND:VEVENT\n"
          "BEGIN:VEVENT\nDTSTART:20260327T080000Z\nRRULE:FREQ=DAILY;COUNT=99999999999999999999\nEND:VEVENT\n"
          "BEGIN:VEVENT\nDTSTART:20260327T080000Z\nSUMMARY:Bad", f);
    fputc(0, f);
    fputs("record\nEND:VEVENT\nBEGIN:VEVENT\nDTSTART:20260327T080000Z\nSUMMARY:Last\nEND:VEVENT\n", f);
    assert(!fclose(f));
    fetch(p, false);
    const char *out = agenda_store[0].result;
    assert(strstr(out, "First") && strstr(out, "Last") && !strstr(out, "Skip"));
    assert(strstr(out, "NOTE\t") && strstr(out, "5 events not shown"));
    snprintf(link, sizeof link, "%s/link.ics", folder);
    assert(!symlink("demo.ics", link));
    char large[PATH_MAX];
    snprintf(large, sizeof large, "%s/large.ics", folder);
    f = fopen(large, "w");
    assert(f && !ftruncate(fileno(f), 4194305) && !fclose(f));
    fetch(folder, false);
    assert(strstr(out, "First") && !strstr(strstr(out, "First") + 1, "First") && strstr(out, "2 files skipped"));
    assert(!unlink(link) && !unlink(large));
    assert(!symlink(".", link));
    static Agenda nested;
    char root[PATH_MAX];
    assert(realpath(folder, root));
    assert(snprintf(nested.path, sizeof nested.path, "%s/link.ics/demo.ics", root) < (int)sizeof nested.path);
    assert(!agenda_local(&nested));
    assert(!unlink(link) && !unlink(p));

    snprintf(p, sizeof p, "%s/demo.vcf", folder);
    f = fopen(p, "w");
    assert(f);
    for (int i = 0; i < 7000; ++i)
        fprintf(f, "BEGIN:VCARD\nFN:Person %d\nEMAIL:p%d@example.invalid\nTEL:+1555%06d\nEND:VCARD\n", i, i, i);
    assert(!fclose(f));
    fetch(p, true);
    out = agenda_store[1].result;
    assert(strstr(out, "Person 0\t") && !strstr(out, "Person 6999\t"));
    size_t cards = 0, phones = 0;
    for (const char *s = out; s; s = strchr(s, '\n')) {
        if (*s == '\n') ++s;
        cards += !strncmp(s, "C\t", 2);
        phones += !strncmp(s, "P\t", 2);
    }
    char note[80];
    snprintf(note, sizeof note, "NOTE\tFirst %zu contacts only\n", cards);
    assert(cards == phones && strstr(out, note));
    fputs(note, stdout);
    assert(!unlink(p) && !rmdir(folder));
}

// A rule must give exactly the same rows as the explicit UTC occurrences.
static void equivalent(const char *rule, const char **utc, size_t n) {
    static Agenda expanded, listed;
    expanded = listed = (Agenda){ .from = 1767225600, .until = 1893456000 };
    char text[2048];
    snprintf(text, sizeof text, "BEGIN:VEVENT\n%s\nEND:VEVENT\n", rule);
    assert(agenda_parse(&expanded, text, "Demo"));
    for (size_t i = 0; i < n; ++i) {
        snprintf(text, sizeof text, "BEGIN:VEVENT\nDTSTART:%s\nEND:VEVENT\n", utc[i]);
        assert(agenda_parse(&listed, text, "Demo"));
    }
    assert(listed.count == n && !strcmp(expanded.out, listed.out));
}

static void series(void) {
    equivalent("EXDATE:20260328T090000\nDTSTART;TZID=Europe/Berlin:20260327T090000\nRRULE:FREQ=DAILY;COUNT=2",
        (const char *[]){"20260327T080000Z"}, 1);
    // Clocks move forward during the nominal day; hours are exact seconds.
    equivalent("DTSTART;TZID=Europe/Berlin:20260328T090000\nDURATION:P1DT2H30M",
        (const char *[]){"20260328T080000Z\nDTEND:20260329T093000Z"}, 1);
    equivalent("DTSTART;TZID=Europe/Berlin:20261025T023000\nDTEND;TZID=Europe/Berlin:20261025T033000",
        (const char *[]){"20261025T003000Z\nDTEND:20261025T023000Z"}, 1);
    equivalent("DTSTART;TZID=Europe/Berlin:20260327T090000\r\nDURATION:PT1M\r\nRRULE:FREQ=DAILY;COU\r\n NT=4\nEXDATE;TZID=Europe/Berlin:20260328T090000",
        (const char *[]){"20260327T080000Z", "20260329T070000Z", "20260330T070000Z"}, 3);
    equivalent("DTSTART:20251229T090000Z\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,FR;UNTIL=20260126T090000Z\nEXDATE:20260102T090000Z,20260116T090000Z",
        (const char *[]){"20260112T090000Z", "20260126T090000Z"}, 2);
    equivalent("DTSTART:20260130T090000Z\nRRULE:FREQ=MONTHLY;BYDAY=-1FR;COUNT=3",
        (const char *[]){"20260130T090000Z", "20260227T090000Z", "20260327T090000Z"}, 3);
    equivalent("DTSTART:20240229T090000Z\nRRULE:FREQ=YEARLY;COUNT=2",
        (const char *[]){"20280229T090000Z"}, 1);
}

static void range_and_budget(void) {
    static Agenda j = { .from = 3600, .until = 90000 };
    char ongoing[] = "BEGIN:VEVENT\nDTSTART:19000101T010000Z\nDURATION:PT25H\nRRULE:FREQ=DAILY\nEND:VEVENT\n";
    assert(agenda_parse(&j, ongoing, "Demo"));
    assert(j.count == 2 && strstr(j.out, "EV\t-82800\t7200\t") && strstr(j.out, "EV\t3600\t93600\t"));
    j.steps = AGENDA_TOTAL_DAYS - 1;
    char exhausted[] = "BEGIN:VEVENT\nDTSTART:19700101T010000Z\nRRULE:FREQ=DAILY\nSUMMARY:Partial\nEND:VEVENT\n"
                       "BEGIN:VEVENT\nDTSTART:19700101T020000Z\nSUMMARY:After\nEND:VEVENT\n";
    assert(agenda_parse(&j, exhausted, "Demo"));
    agenda_note(&j);
    assert(j.count == 3 && !strstr(j.out, "Partial") && strstr(j.out, "After") && strstr(j.out, "1 repeating event not shown"));
}

int main(void) {
    range_and_budget();
    mixed_folder();
    series();
    Agenda job = { .from = 1, .until = 2000000000 };
    char event[] = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nDTSTART:19700101T010000Z\r\nDTEND:19700101T020000Z\r\nSUMMARY:Join\r\n  us\r\nLOCATION:Room\t2\r\nURL:https://meet.google.com/abc\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
    assert(agenda_parse(&job, event, "Demo"));
    assert(strstr(job.out, "EV\t3600\t7200\t0\t96\t165\t250\tDemo\tJoin us\tRoom 2\thttps://meet.google.com/abc\t"));
    char invalid[] = "BEGIN:VEVENT\nDTSTART:20230230T010000Z\nEND:VEVENT\n";
    assert(agenda_parse(&job, invalid, "Demo") && job.skipped == 1 && job.count == 1);
    job.contacts = true;
    char card[] = "BEGIN:VCARD\nFN:Demo Name\nEMAIL;TYPE=WORK:demo@example.invalid\nTEL:12345\nEND:VCARD\n";
    assert(agenda_parse(&job, card, "Demo"));
    assert(strstr(job.out, "\tDemo Name\t") && strstr(job.out, "E\tEmail\tdemo@example.invalid\nP\tPhone\t12345\n"));
    char folder[] = "./mock-agenda-XXXXXX";
    assert(mkdtemp(folder));
    char path[PATH_MAX];
    assert(snprintf(path, sizeof(path), "%s/demo.vcf", folder) > 0);
    FILE *file = fopen(path, "w");
    assert(file && fputs("BEGIN:VCARD\nFN:Local card\nEMAIL:me@example.invalid\nEND:VCARD\n", file) >= 0);
    assert(!fclose(file));
    assert(realpath(folder, job.path));
    size_t first = job.used;
    assert(agenda_local(&job));
    assert(realpath(path, job.path));
    size_t second = job.used;
    job.count--;
    assert(agenda_local(&job));
    assert((second - first) == (job.used - second));
    assert(!memcmp(job.out + first, job.out + second, second - first));
    assert(!unlink(path));
    assert(!rmdir(folder));
    return 0;
}
