#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <sys/file.h>

#define MAX_CLIENTS 128
#define BUF 4096
#define NAME_LEN 32
#define HIST_FILE "history.log"
#define MAX_OUT (8u * 1024 * 1024) 
#define USERS_FILE "users.txt"
#define MAX_USERS 1024

typedef struct {
    int fd;
    char name[NAME_LEN + 1];
    char in[BUF];
    size_t len;
    char *out;
    size_t out_cap, out_len, out_off;
    int closing; 
    int dead;    
} client_t;

static client_t clients[MAX_CLIENTS];

static int set_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0) return -1;
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static size_t pending(const client_t *c) { return c->out_len - c->out_off; }

static void flush_client(client_t *c) {
    while (c->out_off < c->out_len) {
        ssize_t w = send(c->fd, c->out + c->out_off, c->out_len - c->out_off, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            c->dead = 1;
            return;
        }
        c->out_off += (size_t)w;
    }
    if (c->out_off == c->out_len) c->out_off = c->out_len = 0;
}

static void enqueue(client_t *c, const char *d, size_t n) {
    if (c->dead) return;
    size_t pend = pending(c);
    if (pend + n > MAX_OUT) { c->dead = 1; return; } 
    if (c->out_off > 0 && c->out_len + n > c->out_cap) {
        memmove(c->out, c->out + c->out_off, pend);
        c->out_off = 0;
        c->out_len = pend;
    }
    if (c->out_len + n > c->out_cap) {
        size_t nc = c->out_cap ? c->out_cap : 1024;
        while (nc < c->out_len + n) nc *= 2;
