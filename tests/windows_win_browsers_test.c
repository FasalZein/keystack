// clang -std=c23 -Wall -Wextra -Werror tests/windows_win_browsers_test.c -o .build/windows_win_browsers_test
#include <stdio.h>
#include <stdlib.h>

#include "../libs/switchblade_host/win/windows_win_browsers.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

int main(void) {
    static WinBrowsers b;
    CHECK(!wb_known(&b));
    wb_add(&b, L"");
    CHECK(!wb_known(&b));
    wb_add(&b, L"\"C:\\Program Files\\Whale\\whale.exe\" --single");
    wb_add(&b, L"C:\\Program Files (x86)\\Ulaa\\Ulaa.EXE -- \"%1\"");
    wb_add(&b, L"\"C:\\Users\\ada\\Opera\\Launcher.exe\"");
    CHECK(wb_known(&b) && b.n == 3u);
    CHECK(wb_owns(&b, L"c:\\program files\\whale\\WHALE.exe"));
    CHECK(wb_owns(&b, L"D:\\portable\\ulaa.exe"));
    CHECK(wb_owns(&b, L"C:\\Users\\ada\\Opera\\120.0\\opera.exe"));
    CHECK(!wb_owns(&b, L"C:\\Program Files\\Editor\\editor.exe"));
    CHECK(!wb_owns(&b, L"C:\\Program Files\\Whale Watch\\watch.exe"));
    CHECK(!wb_owns(&b, L"editor.exe"));
    while (b.n < WB_MAX) wb_add(&b, L"x.exe");
    wb_add(&b, L"y.exe");
    CHECK(!wb_known(&b));
    printf("windows_win_browsers_test: ok\n");
    return 0;
}
