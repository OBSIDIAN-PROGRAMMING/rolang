#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>

static long parse_ipv4(const char *s) {
    struct in_addr a;
    inet_pton(AF_INET, s, &a);
    return (long)ntohl(a.s_addr);
}
static int cidr_prefix(const char *s) {
    char buf[64];
    snprintf(buf, sizeof buf, "%s", s);
    char *slash = strchr(buf, '/');
    if (!slash) return 32;
    *slash = 0;
    struct in_addr a;
    inet_pton(AF_INET, buf, &a);
    return atoi(slash + 1);
}
static int in_subnet(const char *ip, const char *cidr) {
    char buf[64];
    snprintf(buf, sizeof buf, "%s", cidr);
    char *slash = strchr(buf, '/');
    int pref = 32;
    if (slash) { *slash = 0; pref = atoi(slash + 1); }
    struct in_addr ia, ca;
    inet_pton(AF_INET, ip, &ia);
    inet_pton(AF_INET, buf, &ca);
    unsigned long mask = pref == 0 ? 0 : 0xFFFFFFFFul << (32 - pref);
    return (ntohl(ia.s_addr) & mask) == (ntohl(ca.s_addr) & mask);
}
static int is_private(const char *s) {
    struct in_addr a;
    inet_pton(AF_INET, s, &a);
    unsigned long v = ntohl(a.s_addr);
    return ((v >> 24) == 10) || ((v >> 20) == 0xAC1) || ((v >> 16) == 0xC0A8) ||
           ((v >> 24) == 127) || ((v >> 16) == 0xA9FE) || ((v >> 22) == 0x64);
}
int main(void) {
    long long t = 0;
    for (int i = 0; i < 20000; i++) {
        t += parse_ipv4("10.20.30.40");
        t += cidr_prefix("192.168.1.0/24");
        if (in_subnet("10.9.8.7", "10.0.0.0/8")) t += 1;
        if (is_private("172.16.5.4")) t += 2;
    }
    printf("t=%lld\n", t);
    return 0;
}
