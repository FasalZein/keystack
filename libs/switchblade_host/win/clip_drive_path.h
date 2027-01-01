// Win32 recognizes these base names even with an extension, trailing spaces
// or a superscript port number. Match ASCII case without locale dependence.
static bool clip_reserved_segment(const wchar_t *part, size_t len) {
    if (len == 2 && part[0] == '.' && part[1] == '.') return true;
    size_t n = 0;
    while (n < len && part[n] != '.') n++;
    while (n && part[n - 1] == ' ') n--;
    if (n < 3 || n > 7) return false;
    wchar_t name[8] = {0};
    for (size_t i = 0; i < n; i++) {
        wchar_t c = part[i];
        name[i] = c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
    }
    if (!wcscmp(name, L"CON") || !wcscmp(name, L"AUX") || !wcscmp(name, L"NUL") ||
        !wcscmp(name, L"PRN") || !wcscmp(name, L"CONIN$") || !wcscmp(name, L"CONOUT$")) return true;
    if (n != 4 || (wcsncmp(name, L"COM", 3) && wcsncmp(name, L"LPT", 3))) return false;
    wchar_t port = name[3];
    return (port >= '1' && port <= '9') || port == 0xb9 || port == 0xb2 || port == 0xb3;
}

// Never resolve or stat clipboard paths while capturing a selection. Reject UNC,
// devices and streams before any caller can hand them to the local OCR worker.
static bool clip_drive_path(const wchar_t *s, size_t n) {
    if (n < 3 || !((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z')) ||
        s[1] != ':' || s[2] != '\\') return false;
    size_t start = 3;
    for (size_t i = 3; i < n; i++) {
        if (s[i] < ' ' || s[i] == '/' || s[i] == ':') return false;
        if (s[i] == '\\') {
            if (clip_reserved_segment(s + start, i - start)) return false;
            start = i + 1;
        }
    }
    return !clip_reserved_segment(s + start, n - start);
}
