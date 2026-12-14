#include <cstdio>
#include <cstring>
#include <string>
#include <arpa/inet.h>

static long parse_ipv4(const std::string &s) {
    in_addr a;
    inet_pton(AF_INET, s.c_str(), &a);
    return ntohl(a.s_addr);
}
static int cidr_prefix(const std::string &s) {
    auto slash = s.find('/');
    if (slash == std::string::npos) return 32;
    in_addr a;
    inet_pton(AF_INET, s.substr(0, slash).c_str(), &a);
    return std::stoi(s.substr(slash + 1));
}
static bool in_subnet(const std::string &ip, const std::string &cidr) {
    auto slash = cidr.find('/');
    std::string base = slash == std::string::npos ? cidr : cidr.substr(0, slash);
    int pref = slash == std::string::npos ? 32 : std::stoi(cidr.substr(slash + 1));
    in_addr ia, ca;
    inet_pton(AF_INET, ip.c_str(), &ia);
    inet_pton(AF_INET, base.c_str(), &ca);
    unsigned long mask = pref == 0 ? 0 : 0xFFFFFFFFul << (32 - pref);
    return (ntohl(ia.s_addr) & mask) == (ntohl(ca.s_addr) & mask);
}
static bool is_private(const std::string &s) {
    in_addr a;
    inet_pton(AF_INET, s.c_str(), &a);
    unsigned long v = ntohl(a.s_addr);
    return ((v >> 24) == 10) || ((v >> 20) == 0xAC1) || ((v >> 16) == 0xC0A8) ||
           ((v >> 24) == 127) || ((v >> 16) == 0xA9FE) || ((v >> 22) == 0x64);
}
int main() {
    long long t = 0;
    for (int i = 0; i < 20000; i++) {
        t += parse_ipv4("10.20.30.40");
        t += cidr_prefix("192.168.1.0/24");
        if (in_subnet("10.9.8.7", "10.0.0.0/8")) t += 1;
        if (is_private("172.16.5.4")) t += 2;
    }
    std::printf("t=%lld\n", t);
    return 0;
}
