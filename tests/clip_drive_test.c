#include <stdbool.h>
#include <assert.h>
#include <wchar.h>
#include "../libs/switchblade_host/win/clip_drive_path.h"
int main(void) {
    const wchar_t *bad[] = {L"C:\\x\\CON", L"C:\\nul.txt", L"D:\\pRn .md", L"D:\\Aux.foo.bar",
        L"C:\\COM1", L"D:\\lpt9.prn", L"D:\\COM\u00b9", L"D:\\nul\\abc", L"D:\\..\\x"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) assert(!clip_drive_path(bad[i], wcslen(bad[i])));
    const wchar_t *ok[] = {L"C:\\x\\console", L"D:\\com10.txt", L"C:\\auxiliary", L"C:\\demo.nul"};
    for (size_t i = 0; i < sizeof(ok) / sizeof(*ok); i++) assert(clip_drive_path(ok[i], wcslen(ok[i])));
}
