// Process fixture: do not drain even one byte. Bound failure on a broken host.
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
#include <stdio.h>
int main(int argc, char **argv) {
    char marker[4096];
    if (argc != 1 || snprintf(marker, sizeof marker, "%s.ready", argv[0]) >= (int)sizeof marker) return 2;
    FILE *file = fopen(marker, "w");
    if (!file) return 2;
    fclose(file);
#ifdef _WIN32
    Sleep(12000);
#else
    sleep(12);
#endif
    return 1;
}
