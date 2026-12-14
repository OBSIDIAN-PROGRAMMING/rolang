/* backend.c -- the BackendRace service in C (raw sockets, pthread per conn).
 * Routes: GET /health -> {"status":"ok"} ; GET /users/:id -> {"id":"<id>","name":"user-<id>"}
 *         POST /echo -> body verbatim ; GET /fast -> ok
 * Usage: ./backend_c <port> */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int send_all(int fd, const char *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, data + off, len - off, MSG_NOSIGNAL);
        if (n <= 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

static int send_reply(int fd, const char *ct, const char *body, size_t blen, int keep) {
    char head[512];
    int hn = snprintf(head, sizeof head,
        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: %s\r\n\r\n",
        ct, blen, keep ? "keep-alive" : "close");
    if (send_all(fd, head, (size_t)hn) < 0) return -1;
    if (blen && send_all(fd, body, blen) < 0) return -1;
    return 0;
}

typedef struct { int fd; char buf[16384]; size_t pos, len; } Conn;

static int conn_fill(Conn *c) {
    if (c->pos) { memmove(c->buf, c->buf + c->pos, c->len - c->pos); c->len -= c->pos; c->pos = 0; }
    if (c->len >= sizeof c->buf) return -1;
    ssize_t n = recv(c->fd, c->buf + c->len, sizeof c->buf - c->len, 0);
    if (n <= 0) return (int)n;
    c->len += (size_t)n;
    return 1;
}

/* Read one line without trailing CRLF. Returns length or -1. */
static int conn_line(Conn *c, char *out, size_t cap) {
    size_t n = 0;
    for (;;) {
        while (c->pos < c->len) {
            char ch = c->buf[c->pos++];
            if (ch == '\n') { out[n] = 0; if (n && out[n-1] == '\r') out[--n] = 0; return (int)n; }
            if (n + 1 >= cap) return -1;
            out[n++] = ch;
        }
        if (conn_fill(c) <= 0) return -1;
    }
}

static void *worker(void *arg) {
    Conn c = {0};
    c.fd = (int)(long)arg;
    int one = 1;
    setsockopt(c.fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    char line[8192], hline[8192];
    for (;;) {
        if (conn_line(&c, line, sizeof line) < 0) break;
        long clen = 0;
        int keep = 1;
        for (;;) {
            int hl = conn_line(&c, hline, sizeof hline);
            if (hl < 0) { close(c.fd); return NULL; }
            if (hl == 0) break;
            if (!strncasecmp(hline, "Content-Length:", 15)) clen = strtol(hline + 15, NULL, 10);
            if (!strncasecmp(hline, "Connection:", 11) && strcasestr(hline, "close")) keep = 0;
        }
        char *body = NULL;
        if (clen > 0) {
            body = malloc((size_t)clen);
            size_t got = 0;
            int ok = 1;
            while (got < (size_t)clen) {
                if (c.pos >= c.len && conn_fill(&c) <= 0) { ok = 0; break; }
                size_t avail = c.len - c.pos, want = (size_t)clen - got;
                size_t take = avail < want ? avail : want;
                memcpy(body + got, c.buf + c.pos, take);
                c.pos += take; got += take;
            }
            if (!ok) { free(body); break; }
        }
        /* Route: method SP target SP version */
        char method[16] = {0}, target[4096] = {0};
        sscanf(line, "%15s %4095s", method, target);
        char *q = strchr(target, '?');
        if (q) *q = 0;
        int is_post = strcmp(method, "POST") == 0;
        int rc = -1;
        if (!is_post && strcmp(target, "/health") == 0) {
            const char *b = "{\"status\":\"ok\"}";
            rc = send_reply(c.fd, "application/json", b, strlen(b), keep);
        } else if (!is_post && strcmp(target, "/fast") == 0) {
            rc = send_reply(c.fd, "text/plain", "ok", 2, keep);
        } else if (!is_post && !strncmp(target, "/users/", 7) && target[7] && !strchr(target + 7, '/')) {
            char b[1024];
            int bn = snprintf(b, sizeof b, "{\"id\":\"%s\",\"name\":\"user-%s\"}", target + 7, target + 7);
            rc = send_reply(c.fd, "application/json", b, (size_t)bn, keep);
        } else if (is_post && strcmp(target, "/echo") == 0) {
            rc = send_reply(c.fd, "application/json", body ? body : "", body ? (size_t)clen : 0, keep);
        } else {
            const char *b = "{\"error\":\"not found\"}";
            rc = send_reply(c.fd, "application/json", b, strlen(b), keep);
        }
        free(body);
        if (rc < 0 || !keep) break;
    }
    close(c.fd);
    return NULL;
}

int main(int argc, char **argv) {
    int port = argc > 1 ? atoi(argv[1]) : 18081;
    signal(SIGPIPE, SIG_IGN);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((unsigned short)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) { perror("bind"); return 1; }
    if (listen(fd, 256) < 0) { perror("listen"); return 1; }
    for (;;) {
        int cfd = accept(fd, NULL, NULL);
        if (cfd < 0) continue;
        pthread_t th;
        if (pthread_create(&th, NULL, worker, (void *)(long)cfd) == 0) pthread_detach(th);
        else worker((void *)(long)cfd);
    }
}
