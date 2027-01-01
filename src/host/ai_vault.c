// Only the terminal setup action writes a key. No key in arguments or environment.
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#define KS_KEY_MAX 512
#define KS_AI_SERVICE "com.anomaly.keystack.chat-completions"

static void ks_wipe(void *p, size_t len) {
    volatile unsigned char *b = p;
    while (len--) *b++ = 0;
}
static int ks_valid_token(const char *p, size_t n) {
    if (!n || n > KS_KEY_MAX) return 0;
    for (size_t i=0; i<n; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (c < 33 || c > 126 || c == '"' || c == '\\') return 0;
    }
    return 1;
}

#ifdef _WIN32
#include <windows.h>
#include <wincred.h>
#include "key_console.h"
static size_t ks_exchange_key(const char *site, char *token, size_t write_len) {
    wchar_t target[512];
    if (swprintf(target, 512, L"Keystack:ChatCompletions:%hs", site) < 0) return 0;
    if (write_len) {
        CREDENTIALW c = {0};
        c.Type = CRED_TYPE_GENERIC;
        c.TargetName = target;
        c.CredentialBlobSize = (DWORD)write_len;
        c.CredentialBlob = (BYTE*)token;
        c.Persist = CRED_PERSIST_LOCAL_MACHINE;
        return CredWriteW(&c, 0) ? write_len : 0;
    }
    PCREDENTIALW c = NULL;
    if (!CredReadW(target, CRED_TYPE_GENERIC, 0, &c)) return 0;
    size_t n = c->CredentialBlobSize;
    if (n <= KS_KEY_MAX && n) memcpy(token, c->CredentialBlob, n);
    else n = 0;
    CredFree(c);
    return n;
}
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
static size_t ks_exchange_key(const char *site, char *token, size_t write_len) {
    CFStringRef account = CFStringCreateWithCString(NULL, site, kCFStringEncodingASCII);
    if (!account) return 0;
    const void *keys[] = { kSecClass, kSecAttrService, kSecAttrAccount };
    const void *vals[] = { kSecClassGenericPassword, CFSTR(KS_AI_SERVICE), account };
    CFDictionaryRef match = CFDictionaryCreate(NULL, keys, vals, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(account);
    if (!match) return 0;
    CFMutableDictionaryRef query = CFDictionaryCreateMutableCopy(NULL, 0, match);
    size_t n = 0;
    if (query && write_len) {
        CFDataRef data = CFDataCreate(NULL, (const UInt8*)token, (CFIndex)write_len);
        if (data) {
            CFDictionarySetValue(query, kSecValueData, data);
            OSStatus rc = SecItemAdd(query, NULL);
            if (rc == errSecDuplicateItem) {
                CFDictionaryRemoveAllValues(query);
                CFDictionarySetValue(query, kSecValueData, data);
                rc = SecItemUpdate(match, query);
            }
            if (rc == errSecSuccess) n = write_len;
            CFRelease(data);
        }
    } else if (query) {
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFTypeRef result = NULL;
        if (SecItemCopyMatching(query, &result) == errSecSuccess && result && CFGetTypeID(result) == CFDataGetTypeID()) {
            CFIndex size = CFDataGetLength((CFDataRef)result);
            if (size > 0 && size <= KS_KEY_MAX) {
                n = (size_t)size;
                memcpy(token, CFDataGetBytePtr((CFDataRef)result), n);
            }
        }
        if (result) CFRelease(result);
    }
    if (query) CFRelease(query);
    CFRelease(match);
    return n;
}
#else
#include <dlfcn.h>
// libsecret's varargs entry points avoid depending on the SecretSchema layout.
static size_t ks_exchange_key(const char *site, char *token, size_t write_len) {
    void *lib = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return 0;
    void *(*create)(const char *, int, ...) = dlsym(lib, "secret_schema_new");
    void (*unref)(void *) = dlsym(lib, "secret_schema_unref");
    int (*store)(void *, const char *, const char *, const char *, void *, void *, ...) = dlsym(lib, "secret_password_store_sync");
    char *(*lookup)(void *, void *, void *, ...) = dlsym(lib, "secret_password_lookup_sync");
    void (*release)(char *) = dlsym(lib, "secret_password_free");
    if (!create || !unref || !store || !lookup || !release) return 0;
    void *schema = create(KS_AI_SERVICE, 0, "origin", 0, NULL);
    if (!schema) return 0;
    size_t n = 0;
    if (write_len) {
        if (store(schema, NULL, "Keystack AI", token, NULL, NULL, "origin", site, NULL)) n = write_len;
    } else {
        char *value = lookup(schema, NULL, NULL, "origin", site, NULL);
        if (value) {
            n = strlen(value);
            if (n && n <= KS_KEY_MAX) memcpy(token, value, n); else n = 0;
            release(value);
        }
    }
    unref(schema);
    return n;
}
#endif

#ifndef _WIN32
#include <unistd.h>
#include <termios.h>
#include <pthread.h>
#endif

// A key is accepted only from an interactive terminal, with echo disabled.
uint64_t ks_ai_key_prompt(const uint8_t *authority, uint64_t size) {
    if (!size || size > 253) return 0;
    char site[254] = {0}; memcpy(site, authority, size);
    char token[KS_KEY_MAX + 3] = {0};
#ifdef _WIN32
    size_t n = ks_console_read(token, sizeof(token) - 1, site);
#else
    FILE *tty = fopen("/dev/tty", "r+");
    if (!tty) return 0;
    struct termios orig, config;
    if (tcgetattr(fileno(tty), &orig)) { fclose(tty); return 0; }
    config = orig; config.c_lflag &= ~(ECHO | ECHONL | ISIG);
    if (tcsetattr(fileno(tty), TCSAFLUSH, &config)) { fclose(tty); return 0; }
    fprintf(tty, "API key for %s (hidden): ", site); fflush(tty);
    size_t n = fgets(token, sizeof(token), tty) ? strlen(token) : 0;
    tcsetattr(fileno(tty), TCSAFLUSH, &orig);
    fclose(tty);
#endif
    fputc('\n', stderr);
    int complete = n && (token[n-1]=='\n' || token[n-1]=='\r');
    while (n && (token[n-1]=='\n' || token[n-1]=='\r')) token[--n] = 0;
    int saved = complete && ks_valid_token(token, n) && ks_exchange_key(site, token, n) == n;
    ks_wipe(token, sizeof(token));
    return saved ? 1 : 0;
}

// One off-main-thread lookup. A cancelled request cannot satisfy a later
// request, even for the same origin. The next poll wipes the mailbox.
#ifdef _WIN32
static SRWLOCK vault_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&vault_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&vault_lock)
#else
static pthread_mutex_t vault_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&vault_lock)
#define UNLOCK() pthread_mutex_unlock(&vault_lock)
#endif
static char vault_site[254], vault_value[KS_KEY_MAX + 1];
static uint64_t vault_id, vault_len;
static int vault_busy;
#ifdef _WIN32
static DWORD WINAPI lookup_key(LPVOID arg) {
#else
static void *lookup_key(void *arg) {
#endif
    (void)arg;
    char token[KS_KEY_MAX + 1] = {0};
    size_t n = ks_exchange_key(vault_site, token, 0);
    LOCK();
    if (vault_id && ks_valid_token(token,n)) {
        memcpy(vault_value, token, n);
        vault_len = n;
    }
    ks_wipe(token, sizeof(token));
    vault_busy = 0;
    UNLOCK();
    return 0;
}

// 0 unavailable, 1..512 bytes, 513 pending. Zero id cancels without blocking.
uint64_t ks_ai_key_poll(uint64_t id, const uint8_t *authority, uint64_t size, uint8_t *output, uint64_t cap) {
    LOCK();
    if (!id || vault_id != id) {
        ks_wipe(vault_value, sizeof(vault_value));
        vault_id = vault_len = 0;
    }
    if (!id || !size || size > 253 || cap < KS_KEY_MAX) { UNLOCK(); return 0; }
    if (vault_busy) { UNLOCK(); return KS_KEY_MAX + 1; }
    if (vault_id == id) {
        size_t n = strlen(vault_site) == size && !memcmp(vault_site, authority, size) ? vault_len : 0;
        if (n) memcpy(output, vault_value, n);
        ks_wipe(vault_value, sizeof(vault_value));
        vault_id = vault_len = 0;
        UNLOCK(); return n;
    }
    memcpy(vault_site, authority, size); vault_site[size] = 0;
    vault_id = id; vault_busy = 1;
#ifdef _WIN32
    HANDLE worker = CreateThread(NULL, 0, lookup_key, NULL, 0, NULL);
    if (worker) CloseHandle(worker); else vault_busy = 0;
#else
    pthread_t worker;
    if (!pthread_create(&worker, NULL, lookup_key, NULL)) pthread_detach(worker); else vault_busy = 0;
#endif
    uint64_t status = vault_busy ? KS_KEY_MAX + 1 : 0;
    UNLOCK(); return status;
}
