#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>
int main() {
    std::vector<std::string> keys;
    keys.reserve(300000);
    for (int i = 0; i < 300000; i++) keys.push_back("key" + std::to_string(i));
    std::unordered_map<std::string, int> m;
    m.reserve(600000);
    for (int i = 0; i < 300000; i++) m.emplace(keys[i], i);
    long long s = 0;
    for (auto& k : keys) { auto it = m.find(k); s += (it == m.end() ? -1 : it->second); }
    printf("s=%lld\n", s);
    return 0;
}
