// A script stopped at its deadline takes its children with it (own process group), no window:
//   clang -fobjc-arc -std=gnu11 -Wall -Werror -Ilibs/switchblade_host/mac -Ilibs/ui/mac \
//     tests/script_group_mac_test.m -framework Foundation -framework AppKit -Wl,-undefined,dynamic_lookup \
//     -o .build/script_group_mac_test && .build/script_group_mac_test
#import "../libs/switchblade_host/mac/scripts_mac.m"
#include <assert.h>

int main(void) {
    @autoreleasepool {
        char dir[] = "/tmp/sb_script_group_XXXXXX";
        assert(mkdtemp(dir));
        NSString *pids = [NSString stringWithFormat:@"%s/pids", dir];
        // A hanging pipeline (`cmd | cat` in an inline script) and a child that ignores SIGTERM.
        NSString *body = [NSString stringWithFormat:@"sleep 37 | cat & echo $! > '%@'; sh -c 'trap \"\" TERM; sleep 38; :' & echo $! >> '%@'; wait", pids, pids];
        int code = 0;
        (void)gui2_subtask_run_blocking(@"/bin/sh", @[@"-c", body], nil, nil, @"/tmp", nil, 1.0, &code);
        assert(code == GUI2_SUBTASK_EXIT_TIMED_OUT);
        usleep(300000);
        NSString *text = [NSString stringWithContentsOfFile:pids encoding:NSUTF8StringEncoding error:nil];
        int alive = 0, seen = 0;
        for (NSString *line in [text componentsSeparatedByString:@"\n"]) {
            if (line.length == 0) continue;
            seen++;
            pid_t p = (pid_t)line.intValue;
            if (p > 1 && kill(p, 0) == 0) { alive++; kill(p, SIGKILL); }
        }
        system([[NSString stringWithFormat:@"rm -rf '%s'", dir] UTF8String]);
        if (seen != 2 || alive != 0) { printf("FAIL seen=%d alive=%d\n", seen, alive); return 1; }
        printf("script_group_mac_test: ok\n");
    }
    return 0;
}
