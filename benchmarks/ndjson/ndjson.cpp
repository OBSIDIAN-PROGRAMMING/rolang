// ndjson.cpp -- NDJSON action aggregation in C++.
// getline + find/substr extraction + grid aggregation
// + own SHA-256. Same output as the other versions.
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

namespace {

std::string sha256_hex(const std::string& input) {
    static const uint32_t K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    std::string data = input;
    uint64_t bitlen = (uint64_t)input.size() * 8;
    data.push_back(char(0x80));
    while (data.size() % 64 != 56) data.push_back(char(0));
    for (int i = 7; i >= 0; i--) data.push_back(char((bitlen >> (i * 8)) & 0xff));
    for (size_t off = 0; off < data.size(); off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; i++)
            w[i] = (uint32_t)(unsigned char)data[off + i*4] << 24 | (uint32_t)(unsigned char)data[off + i*4 + 1] << 16 |
                   (uint32_t)(unsigned char)data[off + i*4 + 2] << 8 | (uint32_t)(unsigned char)data[off + i*4 + 3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = rotr(w[i-15],7) ^ rotr(w[i-15],18) ^ (w[i-15] >> 3);
            uint32_t s1 = rotr(w[i-2],17) ^ rotr(w[i-2],19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = rotr(e,6) ^ rotr(e,11) ^ rotr(e,25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = rotr(a,2) ^ rotr(a,13) ^ rotr(a,22);
            uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + mj;
            hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    const char* hexd = "0123456789abcdef";
    std::string out;
    for (uint32_t v : h) for (int i = 28; i >= 0; i -= 4) out.push_back(hexd[(v >> i) & 0xf]);
    return out;
}

static bool digits_ok(const std::string& s, size_t a, size_t b) {
    if (a >= b) return false;
    for (size_t k = a; k < b; k++) {
        int d = (unsigned char)s[k] - 48;
        if (d < 0 || d > 9) return false;
    }
    return true;
}

static long long parse_span(const std::string& s, size_t a, size_t b) {
    long long v = 0;
    for (size_t k = a; k < b; k++) v = v * 10 + (s[k] - 48);
    return v;
}

} // namespace

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "/tmp/opencode/events.jsonl";
    std::ifstream in(path);
    if (!in) { std::cerr << "cannot open " << path << "\n"; return 1; }
    const char* names[8] = {"login", "logout", "click", "view", "buy", "refund", "ship", "support"};
    const int order[8] = {4, 2, 0, 1, 5, 6, 7, 3};
    long long agg[8][2] = {{0}};
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 31 || line.front() != '{' || line.back() != '}') continue;
        size_t a1 = line.find("\"action\":\"");
        if (a1 == std::string::npos) continue;
        size_t aend = line.find('"', a1 + 10);
        if (aend == std::string::npos || aend <= a1 + 10) continue;
        size_t v1 = line.find("\"value\":", aend);
        if (v1 == std::string::npos) continue;
        size_t vs = v1 + 8;
        size_t ve = line.size() - 1;
        if (vs >= ve || !digits_ok(line, vs, ve)) continue;
        std::string action = line.substr(a1 + 10, aend - a1 - 10);
        int aid = -1;
        for (int i = 0; i < 8; i++) {
            if (action == names[i]) { aid = i; break; }
        }
        if (aid < 0) continue;
        agg[aid][0]++;
        agg[aid][1] += parse_span(line, vs, ve);
    }
    std::string out;
    char buf[256];
    for (int oi = 0; oi < 8; oi++) {
        int aid = order[oi];
        snprintf(buf, sizeof buf, "action=%s count=%lld sum=%lld\n", names[aid], agg[aid][0], agg[aid][1]);
        out += buf;
    }
    std::cout << out << "sha256=" << sha256_hex(out) << "\n";
    return 0;
}
