#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define BUF 4096

static void write_all(int fd, const char *b, size_t n) {
    while (n > 0) {
        ssize_t w = write(fd, b, n);
        if (w < 0) { if (errno == EINTR) continue; return; }
        b += w; n -= (size_t)w;
    }
}

int main(int argc, char **argv) {
    if (argc < 4) {
        const char u[] = "usage: client <ip> <port> <login>\n";
        write_all(2, u, sizeof u - 1);
        return 1;
    }
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(argv[2])) };
    if (inet_pton(AF_INET, argv[1], &a.sin_addr) != 1) { fprintf(stderr, "bad ip\n"); return 1; }
    if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) { perror("connect"); return 1; }

    char hello[128];
    int hn = snprintf(hello, sizeof hello, "LOGIN %s\n", argv[3]);
    write_all(s, hello, (size_t)hn);

    const char help[] =
        "commands: /msg <user> <text> | /history <user> [N] | /search <text> | /who | /quit\n";
    write_all(1, help, sizeof help - 1);

    char in[BUF]; size_t inlen = 0;
    for (;;) {
        struct pollfd pf[2] = { { 0, POLLIN, 0 }, { s, POLLIN, 0 } };
        if (poll(pf, 2, -1) < 0) { if (errno == EINTR) continue; break; }

        if (pf[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            char b[BUF];
            ssize_t r = read(s, b, sizeof b);
            if (r <= 0) { const char m[] = "disconnected\n"; write_all(1, m, sizeof m - 1); break; }
            write_all(1, b, (size_t)r);
        }
        if (pf[0].revents & (POLLIN | POLLHUP)) {
            ssize_t r = read(0, in + inlen, sizeof in - inlen);
            if (r <= 0) break;
            inlen += (size_t)r;
            char *nl;
            while ((nl = memchr(in, '\n', inlen))) {
                size_t ll = (size_t)(nl - in);
                if (ll > 1 && in[0] == '/') write_all(s, in + 1, ll - 1);
                else if (ll > 0) { const char m[] = "use a /command\n"; write_all(1, m, sizeof m - 1); }
                if (ll > 1 && in[0] == '/') write_all(s, "\n", 1);
                size_t used = ll + 1;
                memmove(in, in + used, inlen - used);
                inlen -= used;
            }
            if (inlen == sizeof in) inlen = 0;
        }
    }
    close(s);
    return 0;
}
