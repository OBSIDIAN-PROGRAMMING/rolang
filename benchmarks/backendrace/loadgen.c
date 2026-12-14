/* loadgen.c -- neutral BackendRace load generator (same C client for every server).
 * Usage: ./loadgen <port> <workers> <total_requests>
 * Each worker thread holds one persistent keep-alive connection and cycles
 * the four routes, verifying status 200 and the exact body. Prints:
 *   elapsed=<seconds> requests=<n> errors=<n> rps=<n>
 */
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
#include <time.h>
#include <unistd.h>

static const char *REQS[4];
static size_t REQLEN[4];
static const char *EXPECT[4];
static size_t EXPLEN[4];

typedef struct { int fd; char buf[65536]; size_t pos, len; } Conn;

static int conn_fill(Conn *c) {
    if (c->pos) { memmove(c->buf, c->buf + c->pos, c->len - c->pos); c->len -= c->pos; c->pos = 0; }
    ssize_t n = recv(c->fd, c->buf + c->len, sizeof c->buf - c->len, 0);
    if (n <= 0) return -1;
    c->len += (size_t)n;
    return 0;
}

static int send_all(int fd, const char *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, data + off, len - off, MSG_NOSIGNAL);
        if (n <= 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

/* Read one response; verify status and body. 0 ok, -1 mismatch/error. */
static int do_request(Conn *c, int route) {
    if (send_all(c->fd, REQS[route], REQLEN[route]) < 0) return -1;
    /* headers */
    size_t hlen = 0;
    for (;;) {
        /* find \r\n\r\n in buffered data */
        if (c->len - c->pos >= 4) {
            int found = 0;
            for (size_t i = c->pos; i + 3 < c->len; i++) {
                if (c->buf[i] == '\r' && c->buf[i+1] == '\n' && c->buf[i+2] == '\r' && c->buf[i+3] == '\n') {
                    hlen = (i + 4) - c->pos;
                    found = 1;
                    break;
                }
            }
            if (found) break;
        }
        if (conn_fill(c) < 0) return -1;
    }
    /* status: header block starts "HTTP/1.1 200" */
    if (!(c->len - c->pos >= 12 && !memcmp(c->buf + c->pos, "HTTP/1.1 200", 12))) return -1;
    long clen = -1;
    {
        char head[8192];
        size_t take = hlen < sizeof head - 1 ? hlen : sizeof head - 1;
        memcpy(head, c->buf + c->pos, take);
        head[take] = 0;
        char *p = strcasestr(head, "Content-Length:");
        if (p) clen = strtol(p + 15, NULL, 10);
    }
    if (clen < 0) return -1;
    c->pos += hlen;
    if ((size_t)clen != EXPLEN[route]) {
        /* drain body to stay in sync not possible; fail the race */
        return -1;
    }
    size_t got = 0;
    while (got < (size_t)clen) {
        if (c->pos >= c->len && conn_fill(c) < 0) return -1;
        size_t avail = c->len - c->pos, want = (size_t)clen - got;
        size_t take = avail < want ? avail : want;
        if (memcmp(c->buf + c->pos, EXPECT[route] + got, take) != 0) return -1;
        c->pos += take;
        got += take;
    }
    return 0;
}

typedef struct { int port; int count; int wid; int errors; } WorkerArg;

static void *worker(void *argp) {
    WorkerArg *a = (WorkerArg *)argp;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)a->port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) { a->errors = a->count; close(fd); return NULL; }
    Conn c = {0};
    c.fd = fd;
    for (int i = 0; i < a->count; i++) {
        if (do_request(&c, (a->wid + i) % 4) < 0) { a->errors++; break; }
    }
    close(fd);
    return NULL;
}

static void set_route(int idx, const char *req, const char *expect) {
    REQS[idx] = req;
    REQLEN[idx] = strlen(req);
    EXPECT[idx] = expect;
    EXPLEN[idx] = strlen(expect);
}

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: loadgen <port> <workers> <total>\n"); return 2; }
    int port = atoi(argv[1]);
    int workers = atoi(argv[2]);
    int total = atoi(argv[3]);
    signal(SIGPIPE, SIG_IGN);
    set_route(0, "GET /fast HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", "ok");
    set_route(1, "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", "{\"status\":\"ok\"}");
    set_route(2, "GET /users/42 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", "{\"id\":\"42\",\"name\":\"user-42\"}");
    set_route(3, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\nContent-Length: 17\r\n\r\n{\"hello\":\"world\"}", "{\"hello\":\"world\"}");
    pthread_t *ths = calloc((size_t)workers, sizeof(pthread_t));
    WorkerArg *args = calloc((size_t)workers, sizeof(WorkerArg));
    int base = total / workers, rem = total % workers;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < workers; i++) {
        args[i].port = port;
        args[i].wid = i;
        args[i].count = base + (i < rem ? 1 : 0);
        args[i].errors = 0;
        pthread_create(&ths[i], NULL, worker, &args[i]);
    }
    int errors = 0;
    for (int i = 0; i < workers; i++) {
        pthread_join(ths[i], NULL);
        errors += args[i].errors;
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double elapsed = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("elapsed=%.6f requests=%d errors=%d rps=%.0f\n", elapsed, total, errors,
           elapsed > 0 ? total / elapsed : 0);
    return errors ? 1 : 0;
}
