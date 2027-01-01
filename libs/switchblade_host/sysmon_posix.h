// A local address from the interface list, never a DNS query or remote probe.
#pragma once
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <string.h>
#include <unistd.h>

static void sysmon_local_ip(char ip[INET6_ADDRSTRLEN]) {
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) return;
    for (struct ifaddrs *p = list; p; p = p->ifa_next) {
        if (!p->ifa_addr || !(p->ifa_flags & IFF_UP) || (p->ifa_flags & IFF_LOOPBACK)) continue;
        if (p->ifa_addr->sa_family == AF_INET) {
            const struct sockaddr_in *a = (const struct sockaddr_in *)p->ifa_addr;
            if (!a->sin_addr.s_addr || (ntohl(a->sin_addr.s_addr) >> 24) == 127) continue;
            if (inet_ntop(AF_INET, &a->sin_addr, ip, INET6_ADDRSTRLEN)) break;
        } else if (!ip[0] && p->ifa_addr->sa_family == AF_INET6) {
            const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)p->ifa_addr;
            if (!IN6_IS_ADDR_UNSPECIFIED(&a->sin6_addr) && !IN6_IS_ADDR_LOOPBACK(&a->sin6_addr) &&
                !IN6_IS_ADDR_LINKLOCAL(&a->sin6_addr)) inet_ntop(AF_INET6, &a->sin6_addr, ip, INET6_ADDRSTRLEN);
        }
    }
    freeifaddrs(list);
}

static int sysmon_hostname(char *name, size_t cap) {
    if (gethostname(name, cap) != 0 || !memchr(name, 0, cap) || !name[0]) return 0;
    // A non-text kernel name must not corrupt UTF-8 decoding of the entire snapshot.
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        if (*p < ' ' || *p > '~') return 0;
    }
    return 1;
}
