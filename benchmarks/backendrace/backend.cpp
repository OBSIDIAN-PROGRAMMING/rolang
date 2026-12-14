// backend.cpp -- the BackendRace service in C++ (raw sockets, thread per conn).
// Same routes as backend.c. Usage: ./backend_cpp <port>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

static bool send_all(int fd, const char *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, data + off, len - off, MSG_NOSIGNAL);
        if (n <= 0) return false;
        off += (size_t)n;
    }
    return true;
}

static bool send_reply(int fd, const char *ct, const char *body, size_t blen, bool keep) {
    char head[512];
    int hn = std::snprintf(head, sizeof head,
        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: %s\r\n\r\n",
        ct, blen, keep ? "keep-alive" : "close");
    return send_all(fd, head, (size_t)hn) && (blen == 0 || send_all(fd, body, blen));
}

struct Conn {
    int fd;
    char buf[16384];
    size_t pos = 0, len = 0;
    int fill() {
        if (pos) { memmove(buf, buf + pos, len - pos); len -= pos; pos = 0; }
        if (len >= sizeof buf) return -1;
        ssize_t n = recv(fd, buf + len, sizeof buf - len, 0);
        if (n <= 0) return (int)n;
        len += (size_t)n;
        return 1;
    }
    int line(char *out, size_t cap) {
        size_t n = 0;
        for (;;) {
            while (pos < len) {
                char ch = buf[pos++];
                if (ch == '\n') { out[n] = 0; if (n && out[n-1] == '\r') out[--n] = 0; return (int)n; }
                if (n + 1 >= cap) return -1;
                out[n++] = ch;
            }
            if (fill() <= 0) return -1;
        }
    }
};

static void worker(int fd) {
    Conn c{fd};
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    char line[8192], hline[8192];
    for (;;) {
        if (c.line(line, sizeof line) < 0) break;
        long clen = 0;
        bool keep = true;
        for (;;) {
            int hl = c.line(hline, sizeof hline);
            if (hl < 0) { close(fd); return; }
            if (hl == 0) break;
            if (!strncasecmp(hline, "Content-Length:", 15)) clen = std::strtol(hline + 15, nullptr, 10);
            if (!strncasecmp(hline, "Connection:", 11) && strcasestr(hline, "close")) keep = false;
        }
        std::string body;
        if (clen > 0) {
            body.resize((size_t)clen);
            size_t got = 0;
            bool ok = true;
            while (got < (size_t)clen) {
                if (c.pos >= c.len && c.fill() <= 0) { ok = false; break; }
                size_t avail = c.len - c.pos, want = (size_t)clen - got;
                size_t take = avail < want ? avail : want;
                memcpy(&body[got], c.buf + c.pos, take);
                c.pos += take; got += take;
            }
            if (!ok) break;
        }
        char method[16] = {0}, target[4096] = {0};
        std::sscanf(line, "%15s %4095s", method, target);
        if (char *q = strchr(target, '?')) *q = 0;
        bool is_post = std::strcmp(method, "POST") == 0;
        bool rc = false;
        if (!is_post && std::strcmp(target, "/health") == 0) {
            const char *b = "{\"status\":\"ok\"}";
            rc = send_reply(fd, "application/json", b, std::strlen(b), keep);
        } else if (!is_post && std::strcmp(target, "/fast") == 0) {
            rc = send_reply(fd, "text/plain", "ok", 2, keep);
        } else if (!is_post && !std::strncmp(target, "/users/", 7) && target[7] && !strchr(target + 7, '/')) {
            char b[1024];
            int bn = std::snprintf(b, sizeof b, "{\"id\":\"%s\",\"name\":\"user-%s\"}", target + 7, target + 7);
            rc = send_reply(fd, "application/json", b, (size_t)bn, keep);
        } else if (is_post && std::strcmp(target, "/echo") == 0) {
            rc = send_reply(fd, "application/json", body.data(), body.size(), keep);
        } else {
            const char *b = "{\"error\":\"not found\"}";
            rc = send_reply(fd, "application/json", b, std::strlen(b), keep);
        }
        if (!rc || !keep) break;
    }
    close(fd);
}

int main(int argc, char **argv) {
    int port = argc > 1 ? std::atoi(argv[1]) : 18081;
    std::signal(SIGPIPE, SIG_IGN);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((unsigned short)port);
    if (bind(fd, (sockaddr *)&addr, sizeof addr) < 0) { std::perror("bind"); return 1; }
    if (listen(fd, 256) < 0) { std::perror("listen"); return 1; }
    for (;;) {
        int cfd = accept(fd, nullptr, nullptr);
        if (cfd < 0) continue;
        std::thread(worker, cfd).detach();
    }
}
