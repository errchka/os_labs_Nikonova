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
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_CLIENTS 128
#define BUF 4096
#define NAME_LEN 32
#define HIST_FILE "history.log"
#define USERS_FILE "users.txt"
#define MAX_USERS 1024
#define MAX_OUT (8u * 1024 * 1024) 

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
    if (pend + n > MAX_OUT) { c->dead = 1; return; } /* клиент не успевает читать */
    if (c->out_off > 0 && c->out_len + n > c->out_cap) {
        memmove(c->out, c->out + c->out_off, pend);
        c->out_off = 0;
        c->out_len = pend;
    }
    if (c->out_len + n > c->out_cap) {
        size_t nc = c->out_cap ? c->out_cap : 1024;
        while (nc < c->out_len + n) nc *= 2;
        char *p = realloc(c->out, nc);
        if (!p) { c->dead = 1; return; }
        c->out = p;
        c->out_cap = nc;
    }
    memcpy(c->out + c->out_len, d, n);
    c->out_len += n;
    flush_client(c);
}

static void reply(client_t *c, const char *fmt, ...) {
    char out[BUF + 256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out, sizeof out - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n > sizeof out - 2) n = sizeof out - 2;
    out[n++] = '\n';
    enqueue(c, out, (size_t)n);
}

static client_t *find_user(const char *name) {
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd >= 0 && !clients[i].dead && clients[i].name[0] && !strcmp(clients[i].name, name))
            return &clients[i];
    return NULL;
}

static int file_mutex = -1;
static void mutex_lock(void)   { while (flock(file_mutex, LOCK_EX) < 0 && errno == EINTR); }
static void mutex_unlock(void) { flock(file_mutex, LOCK_UN); }

static void history_append(const char *from, const char *to, const char *text) {
    char line[BUF + 128];
    int n = snprintf(line, sizeof line, "%ld\t%s\t%s\t%s\n", (long)time(NULL), from, to, text);
    if (n < 0) return;
    if ((size_t)n >= sizeof line) { n = sizeof line - 1; line[n - 1] = '\n'; }
    int fd = open(HIST_FILE, O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd < 0) return;
    mutex_lock();
    ssize_t w = write(fd, line, (size_t)n);
    (void)w;
    mutex_unlock();
    close(fd);
}

typedef struct { long ts; char *from, *to, *text; } entry_t;

static char *read_file(const char *path, size_t *out_len) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) < 0) { close(fd); return NULL; }
    char *b = malloc((size_t)st.st_size + 1);
    if (!b) { close(fd); return NULL; }
    size_t got = 0;
    while (got < (size_t)st.st_size) {
        ssize_t r = read(fd, b + got, (size_t)st.st_size - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    b[got] = 0;
    close(fd);
    *out_len = got;
    return b;
}

static void print_entry(client_t *c, const entry_t *e) {
    char tb[32];
    time_t t = (time_t)e->ts;
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(tb, sizeof tb, "%Y-%m-%d %H:%M:%S", &tm);
    reply(c, "[%s] %s -> %s: %s", tb, e->from, e->to, e->text);
}

static void history_query(client_t *c, const char *peer, const char *needle, int limit) {
    size_t len;
    mutex_lock();
    char *buf = read_file(HIST_FILE, &len);
    mutex_unlock();
    if (!buf) { reply(c, "HISTORY empty"); reply(c, "END"); return; }

    size_t cap = 256, cnt = 0;
    entry_t *all = malloc(cap * sizeof *all);
    if (!all) { free(buf); reply(c, "ERR out of memory"); return; }
    char *p = buf;
    while (p < buf + len) {
        char *nl = memchr(p, '\n', (size_t)(buf + len - p));
        if (!nl) break;
        *nl = 0;
        char *t1 = strchr(p, '\t');
        char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        char *t3 = t2 ? strchr(t2 + 1, '\t') : NULL;
        if (t3) {
            *t1 = *t2 = *t3 = 0;
            entry_t e = { atol(p), t1 + 1, t2 + 1, t3 + 1 };
            int mine = !strcmp(e.from, c->name) || !strcmp(e.to, c->name);
            int ok = mine;
            if (ok && peer)
                ok = (!strcmp(e.from, c->name) && !strcmp(e.to, peer)) ||
                     (!strcmp(e.from, peer) && !strcmp(e.to, c->name));
            if (ok && needle) ok = strcasestr(e.text, needle) != NULL;
            if (ok) {
                if (cnt == cap) {
                    entry_t *tmp = realloc(all, cap * 2 * sizeof *all);
                    if (!tmp) { free(all); free(buf); reply(c, "ERR out of memory"); return; }
                    all = tmp;
                    cap *= 2;
                }
                all[cnt++] = e;
            }
        }
        p = nl + 1;
    }
    size_t start = (limit > 0 && cnt > (size_t)limit) ? cnt - (size_t)limit : 0;
    for (size_t i = start; i < cnt; i++) print_entry(c, &all[i]);
    reply(c, "END (%zu)", cnt - start);
    free(all);
    free(buf);
}

static int valid_name(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || n > NAME_LEN) return 0;
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && *s != '_') return 0;
    return 1;
}

static char registered[MAX_USERS][NAME_LEN + 1];
static size_t nregistered;

static int is_registered(const char *name) {
    for (size_t i = 0; i < nregistered; i++)
        if (!strcmp(registered[i], name)) return 1;
    return 0;
}

static void users_parse(char *buf, size_t len) {
    char *p = buf;
    while (p < buf + len) {
        char *nl = (char *)memchr(p, '\n', (size_t)(buf + len - p));
        if (nl) *nl = 0; else nl = buf + len; 
        size_t ll = strlen(p);
        if (ll && p[ll - 1] == '\r') p[ll - 1] = 0;
        if (valid_name(p) && !is_registered(p) && nregistered < MAX_USERS)
            strcpy(registered[nregistered++], p);
        p = nl + 1;
    }
}

static void users_load(void) {
    size_t len;
    char *buf = read_file(USERS_FILE, &len);
    if (!buf) return;
    users_parse(buf, len);
    free(buf);
}

static int register_user(const char *name) {
    int rc = -1;
    mutex_lock();
    users_load();                      
    if (is_registered(name)) rc = 1;
    else if (nregistered < MAX_USERS) {
        int fd = open(USERS_FILE, O_WRONLY | O_APPEND | O_CREAT, 0644);
        if (fd >= 0) {
            char line[NAME_LEN + 2];
            int n = snprintf(line, sizeof line, "%s\n", name);
            if (write(fd, line, (size_t)n) == n) { strcpy(registered[nregistered++], name); rc = 0; }
            close(fd);
        }
    }
    mutex_unlock();
    return rc;
}

static int user_exists(const char *name) {
    if (is_registered(name)) return 1;
    mutex_lock();
    users_load();
    mutex_unlock();
    return is_registered(name);
}

static int handle_line(client_t *c, char *line) {
    char *cmd = line, *arg = strchr(line, ' ');
    if (arg) { *arg++ = 0; while (*arg == ' ') arg++; }
    else arg = line + strlen(line);

    if (!strcasecmp(cmd, "LOGIN")) {
        if (c->name[0]) { reply(c, "ERR already logged in"); return 0; }
        if (!valid_name(arg)) { reply(c, "ERR bad login (a-z, 0-9, _, up to %d)", NAME_LEN); return 0; }
        if (find_user(arg)) { reply(c, "ERR login taken"); return 0; }
        int fresh = !user_exists(arg);
        if (fresh && register_user(arg) < 0) { reply(c, "ERR cannot register user"); return 0; }
        strcpy(c->name, arg);
        reply(c, fresh ? "OK registered and logged in as %s" : "OK welcome back, %s", c->name);
        return 0;
    }
    if (!c->name[0]) { reply(c, "ERR login first"); return 0; }

    if (!strcasecmp(cmd, "MSG")) {
        char *text = strchr(arg, ' ');
        if (!arg[0] || !text) { reply(c, "ERR usage: /msg <user> <text>"); return 0; }
        *text++ = 0;
        while (*text == ' ') text++;
        if (!*text) { reply(c, "ERR empty message"); return 0; }
        if (!valid_name(arg)) { reply(c, "ERR bad recipient"); return 0; }
        if (!user_exists(arg)) { reply(c, "ERR no such user '%s' (see /users)", arg); return 0; }
        history_append(c->name, arg, text);
        client_t *to = find_user(arg);
        if (to) {
            reply(to, "<%s> %s", c->name, text);
            reply(c, "OK delivered");
        } else {
            reply(c, "OK recipient offline, saved to history");
        }
    } else if (!strcasecmp(cmd, "HISTORY")) {
        char *n = strchr(arg, ' ');
        int limit = 20;
        if (n) { *n++ = 0; limit = atoi(n); }
        if (!arg[0]) { reply(c, "ERR usage: /history <user> [N]"); return 0; }
        history_query(c, arg, NULL, limit);
    } else if (!strcasecmp(cmd, "SEARCH")) {
        if (!arg[0]) { reply(c, "ERR usage: /search <text>"); return 0; }
        history_query(c, NULL, arg, 0);
    } else if (!strcasecmp(cmd, "WHO")) {
        char list[BUF] = "ONLINE:";
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (clients[i].fd >= 0 && clients[i].name[0] &&
                strlen(list) + strlen(clients[i].name) + 2 < sizeof list) {
                strcat(list, " ");
                strcat(list, clients[i].name);
            }
        reply(c, "%s", list);
    } else if (!strcasecmp(cmd, "USERS")) {
        mutex_lock(); users_load(); mutex_unlock();
        for (size_t i = 0; i < nregistered; i++)
            reply(c, "%s [%s]", registered[i], find_user(registered[i]) ? "online" : "offline");
        reply(c, "END (%zu)", nregistered);
    } else if (!strcasecmp(cmd, "QUIT")) {
        reply(c, "BYE");
        return -1;
    } else {
        reply(c, "ERR unknown command (msg, history, search, users, who, quit)");
    }
    return 0;
}

static void drop(client_t *c) {
    close(c->fd);
    free(c->out);
    c->out = NULL;
    c->out_cap = c->out_len = c->out_off = 0;
    c->fd = -1;
    c->name[0] = 0;
    c->len = 0;
    c->closing = c->dead = 0;
}

int main(int argc, char **argv) {
    int port = argc > 1 ? atoi(argv[1]) : 5555;
    signal(SIGPIPE, SIG_IGN);
    char lockpath[64];
    snprintf(lockpath, sizeof lockpath, "/tmp/messenger_%d.lock", port);
    int lockfd = open(lockpath, O_RDWR | O_CREAT, 0644);
    if (lockfd < 0) { perror("open lock file"); return 1; }
    if (flock(lockfd, LOCK_EX | LOCK_NB) < 0) {
        if (errno == EWOULDBLOCK) fprintf(stderr, "server on port %d is already running\n", port);
        else perror("flock");
        return 1;
    }

    file_mutex = open("/tmp/messenger_files.lock", O_RDWR | O_CREAT, 0644);
    if (file_mutex < 0) { perror("open mutex file"); return 1; }
    mutex_lock(); users_load(); mutex_unlock();

    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) { perror("socket"); return 1; }
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                             .sin_addr.s_addr = htonl(INADDR_ANY) };
    if (bind(ls, (struct sockaddr *)&a, sizeof a) < 0) {
        if (errno == EADDRINUSE) fprintf(stderr, "port %d already in use\n", port);
        else perror("bind");
        return 1;
    }
    if (listen(ls, 16) < 0) { perror("listen"); return 1; }
    if (set_nonblock(ls) < 0) { perror("fcntl"); return 1; }
    for (int i = 0; i < MAX_CLIENTS; i++) clients[i].fd = -1;
    fprintf(stderr, "server listening on port %d, %zu registered users\n", port, nregistered);

    for (;;) {
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (clients[i].fd >= 0 && (clients[i].dead || (clients[i].closing && !pending(&clients[i]))))
                drop(&clients[i]);

        struct pollfd pf[MAX_CLIENTS + 1];
        int idx[MAX_CLIENTS + 1], n = 0;
        pf[n] = (struct pollfd){ ls, POLLIN, 0 }; idx[n++] = -1;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd < 0) continue;
            short ev = 0;
            if (!clients[i].closing) ev |= POLLIN;
            if (pending(&clients[i])) ev |= POLLOUT;
            pf[n] = (struct pollfd){ clients[i].fd, ev, 0 };
            idx[n++] = i;
        }

        if (poll(pf, (nfds_t)n, -1) < 0) { if (errno == EINTR) continue; perror("poll"); break; }

        if (pf[0].revents & POLLIN) {
            for (;;) { 
                int fd = accept(ls, NULL, NULL);
                if (fd < 0) break; 
                if (set_nonblock(fd) < 0) { close(fd); continue; }
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd < 0) { slot = i; break; }
                if (slot < 0) {
                    const char m[] = "ERR server full\n";
                    ssize_t w = send(fd, m, sizeof m - 1, MSG_NOSIGNAL);
                    (void)w;
                    close(fd);
                } else {
                    clients[slot].fd = fd;
                    clients[slot].name[0] = 0;
                    clients[slot].len = 0;
                }
            }
        }
        for (int k = 1; k < n; k++) {
            client_t *c = &clients[idx[k]];
            if (c->fd < 0 || c->dead) continue;

            if (pf[k].revents & (POLLOUT | POLLERR | POLLHUP) && pending(c))
                flush_client(c);
            if (c->dead) continue;

            if (!c->closing && (pf[k].revents & (POLLIN | POLLHUP | POLLERR))) {
                ssize_t r = read(c->fd, c->in + c->len, BUF - c->len);
                if (r == 0) { drop(c); continue; }
                if (r < 0) {
                    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                    drop(c);
                    continue;
                }
                c->len += (size_t)r;
                for (;;) {
                    char *nl = memchr(c->in, '\n', c->len);
                    if (!nl) break;
                    *nl = 0;
                    size_t ll = strlen(c->in);
                    if (ll && c->in[ll - 1] == '\r') c->in[ll - 1] = 0;
                    int rc = c->in[0] ? handle_line(c, c->in) : 0;
                    size_t used = (size_t)(nl - c->in) + 1;
                    memmove(c->in, c->in + used, c->len - used);
                    c->len -= used;
                    if (rc < 0) { c->closing = 1; c->len = 0; break; }
                    if (c->dead) break;
                }
                if (!c->closing && c->len == BUF) c->dead = 1; 
            }
        }
    }
    return 0;
}
