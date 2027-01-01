// NSURLSession's peer metrics arrive after the request has been sent. For a
// direct public request without redirects, use a fresh connection, preserve the
// URL's TLS identity, and check every socket address before connect instead.
#pragma once
#include <curl/curl.h>

static bool sb_direct_public(uint64_t flags) {
    const uint64_t direct = SWITCHBLADE_HTTP_NO_PROXY | SWITCHBLADE_HTTP_NO_REDIRECT | SWITCHBLADE_HTTP_PUBLIC_ONLY;
    return (flags & ~(uint64_t)SWITCHBLADE_HTTP_STREAM) == direct;
}

static curl_socket_t sb_direct_socket(void *ctx, curlsocktype purpose, struct curl_sockaddr *address) {
    (void)ctx;
    if (purpose != CURLSOCKTYPE_IPCXN || address->socktype != SOCK_STREAM) return CURL_SOCKET_BAD;
    if (address->family == AF_INET && address->addrlen == sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *v4 = (const void *)&address->addr;
        if (!sb_ipv4_is_public((const uint8_t *)&v4->sin_addr)) return CURL_SOCKET_BAD;
    } else if (address->family == AF_INET6 && address->addrlen == sizeof(struct sockaddr_in6)) {
        const struct sockaddr_in6 *v6 = (const void *)&address->addr;
        if (v6->sin6_scope_id || !sb_ipv6_is_public(v6->sin6_addr.s6_addr)) return CURL_SOCKET_BAD;
    } else return CURL_SOCKET_BAD;
    return socket(address->family, address->socktype, address->protocol);
}

static int sb_direct_cancel(void *ctx, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)a; (void)b; (void)c; (void)d;
    SbHttpReq *r = (__bridge SbHttpReq *)ctx;
    pthread_mutex_lock(&g_http_mu);
    bool stop = r->cancelled || r->done;
    pthread_mutex_unlock(&g_http_mu);
    return stop ? 1 : 0;
}

static size_t sb_direct_header(char *data, size_t size, size_t count, void *ctx) {
    SbHttpReq *r = (__bridge SbHttpReq *)ctx;
    size_t len = size * count;
    @autoreleasepool {
        NSString *line = [[NSString alloc] initWithBytes:data length:len encoding:NSISOLatin1StringEncoding];
        if ([line hasPrefix:@"HTTP/"]) {
            NSRange space = [line rangeOfString:@" "];
            if (space.location == NSNotFound) return 0;
            r->statusCode = (uint16_t)[[line substringFromIndex:NSMaxRange(space)] integerValue];
            r->location = nil; r->contentType = nil; r->etag = nil;
        } else if (len == 2 && data[0] == '\r' && r->isStream && r->statusCode >= 200 && !r->sentHeaders) {
            uint64_t wake = 0;
            NSData *meta = sb_http_meta(r, YES, NO);
            pthread_mutex_lock(&g_http_mu);
            r->sentHeaders = !r->done && !r->cancelled && sb_http_push_locked(r->host, 'H', 0, r->statusCode, r->reqId,
                meta.bytes, meta.length, NULL, 0, false, &wake);
            pthread_mutex_unlock(&g_http_mu);
            sb_http_wake(wake);
            if (!r->sentHeaders) return 0;
        } else {
            NSRange colon = [line rangeOfString:@":"];
            if (colon.location != NSNotFound) {
                NSString *key = [line substringToIndex:colon.location].lowercaseString;
                NSString *val = [[line substringFromIndex:NSMaxRange(colon)] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
                if ([key isEqualToString:@"location"]) r->location = sb_clean_location(val);
                if ([key isEqualToString:@"content-type"]) r->contentType = sb_clean_hdr(val, 256);
                if ([key isEqualToString:@"etag"]) r->etag = sb_clean_hdr(val, 256);
            }
        }
        return len;
    }
}

static size_t sb_direct_write(char *data, size_t size, size_t count, void *ctx) {
    SbHttpReq *r = (__bridge SbHttpReq *)ctx;
    size_t len = size * count;
    uint64_t wake = 0;
    pthread_mutex_lock(&g_http_mu);
    if (r->done || r->cancelled) len = 0;
    else if (r->isStream) {
        if (!r->sentHeaders || !sb_http_push_locked(r->host, 'C', 0, r->statusCode, r->reqId, NULL, 0,
                (const uint8_t *)data, len, false, &wake)) len = 0;
    } else if (len > r->maxBytes - r->buf.length) {
        r->truncated = YES; len = 0;
    } else {
        if (!r->buf) r->buf = [NSMutableData data];
        [r->buf appendBytes:data length:len];
    }
    pthread_mutex_unlock(&g_http_mu);
    sb_http_wake(wake);
    return len;
}

static void sb_direct_run(SbHttpReq *r, NSURLRequest *req) {
    static dispatch_once_t once;
    static CURLcode init;
    dispatch_once(&once, ^{ init = curl_global_init(CURL_GLOBAL_DEFAULT); });
    CURL *curl = init == CURLE_OK ? curl_easy_init() : NULL;
    struct curl_slist *headers = NULL, *target = NULL;
    CURLcode result = CURLE_FAILED_INIT;
    uint64_t wake = 0;
    // Fail mixed public/private DNS answers too. Pass only the checked numeric
    // destination to curl. The empty fields preserve the URL's port and TLS name.
    char ip[INET6_ADDRSTRLEN] = {0}, mapping[INET6_ADDRSTRLEN + 8];
    if (!curl) goto done;
    if (!sb_host_all_ips_public(req.URL.host.UTF8String, ip, sizeof(ip))) {
        r->ssrfBlocked = YES; goto done;
    }
    snprintf(mapping, sizeof(mapping), strchr(ip, ':') ? "::[%s]:" : "::%s:", ip);
    target = curl_slist_append(NULL, mapping);
    if (!target || sb_direct_cancel((__bridge void *)r, 0, 0, 0, 0)) goto done;
    for (NSString *key in req.allHTTPHeaderFields) {
        NSString *line = [NSString stringWithFormat:@"%@: %@", key, req.allHTTPHeaderFields[key]];
        struct curl_slist *next = curl_slist_append(headers, line.UTF8String);
        if (!next) goto done;
        headers = next;
    }
#define SB_SET(option, value) do { if (curl_easy_setopt(curl, option, value) != CURLE_OK) goto done; } while (0)
    SB_SET(CURLOPT_URL, req.URL.absoluteString.UTF8String);
    SB_SET(CURLOPT_PROXY, "");
    SB_SET(CURLOPT_NOSIGNAL, 1L);
    SB_SET(CURLOPT_CONNECT_TO, target);
    SB_SET(CURLOPT_OPENSOCKETFUNCTION, sb_direct_socket);
    SB_SET(CURLOPT_CUSTOMREQUEST, req.HTTPMethod.UTF8String);
    SB_SET(CURLOPT_HTTPHEADER, headers);
    SB_SET(CURLOPT_TIMEOUT_MS, (long)(req.timeoutInterval * 1000));
    SB_SET(CURLOPT_HEADERFUNCTION, sb_direct_header);
    SB_SET(CURLOPT_HEADERDATA, (__bridge void *)r);
    SB_SET(CURLOPT_WRITEFUNCTION, sb_direct_write);
    SB_SET(CURLOPT_WRITEDATA, (__bridge void *)r);
    SB_SET(CURLOPT_NOPROGRESS, 0L);
    SB_SET(CURLOPT_XFERINFOFUNCTION, sb_direct_cancel);
    SB_SET(CURLOPT_XFERINFODATA, (__bridge void *)r);
    if ([req.HTTPMethod isEqualToString:@"HEAD"]) SB_SET(CURLOPT_NOBODY, 1L);
    if (req.HTTPBody.length) {
        SB_SET(CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)req.HTTPBody.length);
        SB_SET(CURLOPT_POSTFIELDS, req.HTTPBody.bytes);
    }
#undef SB_SET
    result = curl_easy_perform(curl);
done:
    if (curl) curl_easy_cleanup(curl);
    curl_slist_free_all(target);
    curl_slist_free_all(headers);
    pthread_mutex_lock(&g_http_mu);
    if (!r->done && !r->cancelled) {
        NSData *body = r->buf;
        NSData *meta = sb_http_meta(r, !r->isStream, NO);
        sb_http_finish_locked(r);
        if (r->ssrfBlocked) sb_http_err_locked(r, "ssrf_blocked", false, &wake);
        else if (result != CURLE_OK && !r->truncated) sb_http_err_locked(r, "network_error", false, &wake);
        else if (!sb_http_push_locked(r->host, r->isStream ? 'D' : 'R', r->truncated ? 1u : 0u, r->statusCode,
                r->reqId, meta.bytes, meta.length, body.bytes, body.length, false, &wake)) {
            sb_http_err_locked(r, "queue_overflow", true, &wake);
        }
    }
    pthread_mutex_unlock(&g_http_mu);
    sb_http_wake(wake);
}
