static size_t ks_console_read(char *token, DWORD capacity, const char *site) {
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0, count = 0;
    if (!GetConsoleMode(h, &mode) || !SetConsoleMode(h, (mode | ENABLE_LINE_INPUT) & ~ENABLE_ECHO_INPUT)) return 0;
    fprintf(stderr, "API key for %s (hidden): ", site); fflush(stderr);
    BOOL ok = ReadConsoleA(h, token, capacity, &count, NULL);
    // A truncated line leaves its tail queued for the shell. Never accept
    // a prefix, or restore echo with unconsumed console input.
    if (!ok || !count || token[count - 1] != '\n') {
        FlushConsoleInputBuffer(h);
        count = 0;
    }
    return SetConsoleMode(h, mode) ? count : 0;
}
