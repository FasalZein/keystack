// Included by host_sec_tests.m. No network access or actual connection.
static void test_http_direct_socket(void) {
    // Exercise the real extension transport before any HTTP bytes can be sent.
    SEC_CHECK(sb_direct_public(SWITCHBLADE_HTTP_NO_PROXY | SWITCHBLADE_HTTP_NO_REDIRECT | SWITCHBLADE_HTTP_PUBLIC_ONLY));
    SEC_CHECK(!sb_direct_public(SWITCHBLADE_HTTP_NO_PROXY | SWITCHBLADE_HTTP_NO_REDIRECT));
    union { struct curl_sockaddr addr; uint8_t storage[128]; } target = {0};
    target.addr.family = AF_INET6;
    target.addr.socktype = SOCK_STREAM;
    target.addr.addrlen = sizeof(struct sockaddr_in6);
    struct sockaddr_in6 *dst = (void *)&target.addr.addr;
    dst->sin6_family = AF_INET6;
    for (NSString *ip in @[@"::1", @"::ffff:127.0.0.1", @"64:ff9b::192.168.1.1", @"fd00::1", @"fe80::1", @"fec0::1"]) {
        SEC_CHECK(inet_pton(AF_INET6, ip.UTF8String, &dst->sin6_addr) == 1);
        SEC_CHECK(sb_direct_socket(NULL, CURLSOCKTYPE_IPCXN, &target.addr) == CURL_SOCKET_BAD);
    }
    // A public address gets an unconnected socket. Never connect in this test.
    SEC_CHECK(inet_pton(AF_INET6, "2606:4700:4700::1111", &dst->sin6_addr) == 1);
    int fd = sb_direct_socket(NULL, CURLSOCKTYPE_IPCXN, &target.addr);
    SEC_CHECK(fd != CURL_SOCKET_BAD);
    if (fd >= 0) close(fd);

    NSURLSessionTask *task = nil;
    SbHttpReq *r = register_mock_http_req(881u, NULL, 0, &task);
    NSURLRequest *request = [NSURLRequest requestWithURL:[NSURL URLWithString:@"http://127.0.0.1/"]];
    sb_direct_run(r, request);
    check_http_ssrf_blocked_frame();
}
