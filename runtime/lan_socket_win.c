// Guest UDP and eventfd descriptors. None of the numbers returned here are OS handles.
// Waits release both the virtual core (ov_lan_win.c) and the service lock.
#include "lan_internal_win.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum { FIRST = 3, NFD = 64, MAX_PACKETS = 512, MAX_QUEUE = 2 * 1024 * 1024 };
enum { UDP = 1, EVENT, READABLE = 1, WRITABLE = 4, HANGUP = 16, INVALID = 32 };
enum { BAD_FD = 9, AGAIN = 11, INVALID_ARG = 22, TOO_MANY = 24, BROKEN = 32, TOO_BIG = 90,
       UNSUPPORTED = 95, BAD_FAMILY = 97, IN_USE = 98, NOT_LOCAL = 99, UNREACHABLE = 101 };
typedef struct Packet {
    struct Packet *next;
    LanSockAddr source;
    unsigned len;
    uint8_t data[];
} Packet;
typedef struct {
    uint32_t generation;
    int kind, no_wait, semaphore, read_closed, write_closed, reuse;
    uint16_t port;
    uint64_t value;
    unsigned timeout_ms, queued, bytes, budget;
    Packet *first, *last;
} Descriptor;

static Descriptor table[NFD];
static int initialized;
static _Thread_local int last_error;

static int fail(int code) { last_error = code; return -1; }
static Descriptor *get(int fd) {
    return fd >= FIRST && fd < NFD && table[fd].kind ? &table[fd] : NULL;
}

static void pop(Descriptor *s) {
    Packet *p = s->first;
    if (!(s->first = p->next)) s->last = NULL;
    --s->queued;
    s->bytes -= p->len;
    free(p);
}

void lan_flush_datagrams(void) {
    for (int i = FIRST; i < NFD; i++)
        while (table[i].first) pop(&table[i]);
}

static int allocate(int kind, int no_wait, int semaphore, uint64_t value) {
    for (int i = FIRST; i < NFD; i++) {
        if (table[i].kind) continue;
        table[i] = (Descriptor){.generation = table[i].generation + 1, .kind = kind, .no_wait = no_wait,
                                .semaphore = semaphore, .value = value, .budget = 256 * 1024};
        if (lan_options.trace) lan_log("%s fd %d, nonblocking %d", kind == UDP ? "UDP" : "event", i, !!no_wait);
        return i;
    }
    return fail(TOO_MANY);
}

static int in_use(uint16_t port, int reuse) {
    for (int i = FIRST; i < NFD; i++)
        if (table[i].kind == UDP && table[i].port == port && !(reuse && table[i].reuse)) return 1;
    return 0;
}

static int bind_port(Descriptor *s, const LanSockAddr *addr, unsigned size) {
    if (s->kind != UDP || s->port || !addr || size < 8) return fail(INVALID_ARG);
    if (addr->family != 2) return fail(BAD_FAMILY);
    uint32_t ip = ntohl(addr->address);
    if (ip && ip != lan_local_ip() && ip != INADDR_BROADCAST) return fail(NOT_LOCAL);
    uint16_t port = addr->port;
    if (!port) {
        static unsigned cursor;
        for (unsigned n = 0; n < 16384; n++) {
            port = htons((uint16_t)(49152 + (cursor++ % 16384)));
            if (!in_use(port, 0)) break;
        }
    }
    if (in_use(port, s->reuse)) return fail(IN_USE);
    s->port = port;
    if (lan_options.trace) lan_log("fd %d bound to virtual UDP port %u", (int)(s - table), ntohs(port));
    return 0;
}

static int64_t delay_ms(const LanTime *t) {
    if (!t) return -1;
    if (t->seconds < 0 || t->microseconds < 0 || t->microseconds >= 1000000) return -2;
    if (t->seconds > INT_MAX / 1000 - 1) return INT_MAX;
    return t->seconds * 1000 + (t->microseconds + 999) / 1000;
}

static int set_option(Descriptor *s, int level, int opt, const void *value, unsigned size) {
    if (!value || size < 4 || s->kind != UDP) return fail(INVALID_ARG);
    if (level != 0xffff) return fail(UNSUPPORTED);
    int v;
    memcpy(&v, value, 4);
    if (lan_options.trace) lan_log("socket option %#x, %u bytes", opt, size);
    switch (opt) {
    case 4:
    case 0x200: s->reuse = !!v; break;
    case 0x1002:
        if (v <= 0) return fail(INVALID_ARG);
        s->budget = (unsigned)(v > MAX_QUEUE ? MAX_QUEUE : v);
        break;
    case 0x1006: {
        if (size < sizeof(LanTime)) return fail(INVALID_ARG);
        int64_t ms = delay_ms(value);
        if (ms < 0) return fail(INVALID_ARG);
        s->timeout_ms = (unsigned)ms;
        break;
    }
    case 0x20: case 0x800: case 0x1001: case 0x1005: break;
    default: return fail(UNSUPPORTED);
    }
    return 0;
}

void lan_deliver(uint8_t src, uint16_t sport, uint16_t dport, const void *data, size_t len) {
    if (len > LAN_DATA_MAX || src >= LAN_MAX_PLAYERS || !dport) return;
    for (int i = FIRST; i < NFD; i++) {
        Descriptor *s = &table[i];
        if (s->kind != UDP || s->port != dport || s->read_closed ||
            s->queued >= MAX_PACKETS || s->bytes + len > s->budget) continue;
        Packet *p = malloc(sizeof *p + len);
        if (!p) return;
        p->source = (LanSockAddr){.size = 16, .family = 2, .port = sport, .address = htonl(LAN_BASE + src)};
        p->len = (unsigned)len;
        p->next = NULL;
        if (len) memcpy(p->data, data, len);
        if (s->last) s->last->next = p;
        else s->first = p;
        s->last = p;
        ++s->queued;
        s->bytes += (unsigned)len;
        WakeAllConditionVariable(&lan_wake);
    }
}

static int send_datagram(Descriptor *s, const void *buf, uint64_t len, const LanSockAddr *to, unsigned size) {
    if (s->kind != UDP || !to || (len && !buf) || size < 8 || !to->port) return fail(INVALID_ARG);
    if (to->family != 2) return fail(BAD_FAMILY);
    if (s->write_closed) return fail(BROKEN);
    if (len > LAN_DATA_MAX) return fail(TOO_BIG);
    if (!s->port && bind_port(s, &(LanSockAddr){.family = 2}, 16)) return -1;
    if (!lan_transmit(ntohl(to->address), s->port, to->port, buf, len)) return fail(UNREACHABLE);
    return (int)len;
}

static uint64_t until(int64_t ms) { return ms < 0 ? UINT64_MAX : GetTickCount64() + ms; }
static int wait_more(uint64_t end) {
    uint64_t now = GetTickCount64();
    if (now >= end) return 0;
    SleepConditionVariableSRW(&lan_wake, &lan_lock, end == UINT64_MAX ? INFINITE : (DWORD)(end - now), 0);
    return 1;
}

static int receive(Descriptor *s, void *buf, uint64_t len, int flags, LanSockAddr *from, uint32_t *size) {
    if (s->kind != UDP || (len && !buf) || (from && !size)) return fail(INVALID_ARG);
    uint64_t end = s->timeout_ms ? until(s->timeout_ms) : UINT64_MAX;
    uint32_t generation = s->generation;
    while (!s->first && !s->read_closed) {
        if (s->no_wait || (flags & 0x80) || !wait_more(end)) return fail(AGAIN);
        if (!s->kind || s->generation != generation) return fail(BAD_FD);
    }
    if (s->read_closed) return 0;
    Packet *p = s->first;
    unsigned n = (unsigned)(len < p->len ? len : p->len);
    if (n) memcpy(buf, p->data, n);
    if (from) {
        memcpy(from, &p->source, *size < sizeof *from ? *size : sizeof *from);
        *size = sizeof *from;
    }
    if (!(flags & 2)) pop(s);
    return (int)n;
}

static int event_io(Descriptor *s, uint64_t *read_value, uint64_t write_value) {
    if (s->kind != EVENT || write_value == UINT64_MAX) return fail(INVALID_ARG);
    uint32_t generation = s->generation;
    while (read_value ? !s->value : write_value >= UINT64_MAX - s->value) {
        if (s->no_wait) return fail(AGAIN);
        wait_more(UINT64_MAX);
        if (!s->kind || s->generation != generation) return fail(BAD_FD);
    }
    if (read_value) {
        *read_value = s->semaphore ? 1 : s->value;
        s->value -= *read_value;
    } else s->value += write_value;
    WakeAllConditionVariable(&lan_wake);
    return 0;
}

static unsigned ready(Descriptor *s, unsigned events) {
    if (!s) return INVALID;
    unsigned bits = 0;
    if (s->kind == EVENT) {
        if (s->value) bits |= events & (READABLE | 64);
        if (s->value < UINT64_MAX - 1) bits |= events & WRITABLE;
    } else {
        if (s->first || s->read_closed) bits |= events & (READABLE | 64);
        if (!s->write_closed) bits |= events & WRITABLE;
        if (s->read_closed && s->write_closed) bits |= HANGUP;
    }
    return bits;
}

static int poll_many(LanPoll *fds, uint64_t count, int ms) {
    if (count > NFD || (count && !fds)) return fail(INVALID_ARG);
    int found;
    uint64_t end = until(ms);
    do {
        found = 0;
        for (size_t i = 0; i < count; i++) {
            LanPoll *p = &fds[i];
            p->revents = p->fd < 0 ? 0 : (uint16_t)ready(get(p->fd), p->events);
            if (p->revents) ++found;
        }
    } while (!found && wait_more(end));
    return found;
}

static int select_many(int nfds, void *rd, void *wr, void *ex, const LanTime *time) {
    int64_t ms = delay_ms(time);
    if (nfds < 0 || nfds > NFD || ms < -1) return fail(INVALID_ARG);
    size_t size = (nfds + 7) / 8;
    uint64_t read_set = 0, write_set = 0, except_set = 0, readable, writable;
    if (rd) memcpy(&read_set, rd, size);
    if (wr) memcpy(&write_set, wr, size);
    if (ex) memcpy(&except_set, ex, size);
    uint64_t end = until(ms);
    int found;
    do {
        readable = writable = 0;
        found = 0;
        for (int i = 0; i < nfds; i++) {
            uint64_t mask = UINT64_C(1) << i;
            if (!((read_set | write_set | except_set) & mask)) continue;
            unsigned bits = ready(get(i), READABLE | WRITABLE);
            if (bits & INVALID) return fail(BAD_FD);
            if ((read_set & mask) && (bits & READABLE)) { readable |= mask; ++found; }
            if ((write_set & mask) && (bits & WRITABLE)) { writable |= mask; ++found; }
        }
    } while (!found && wait_more(end));
    if (rd) memcpy(rd, &readable, size);
    if (wr) memcpy(wr, &writable, size);
    if (ex) memset(ex, 0, size);
    return found;
}

#define P(i) ((void *)(uintptr_t)a[i])
int64_t lan_socket_call(enum LanOp op, const uint64_t *a) {
    int fd = (int)a[0];
    switch (op) {
    case S_INIT: initialized = 1; return 0;
    case S_READY: return initialized;
    case S_ERRNO: return last_error;
    case S_LOOKUP:
        // No DNS or internet route from a local wireless network.
        if (P(3)) *(void **)P(3) = NULL;
        return 8;
    case S_SOCKET:
        if (fd != 2) return fail(BAD_FAMILY);
        if (((uint32_t)a[1] & ~UINT32_C(0x20000000)) != 2 || ((int)a[2] && (int)a[2] != IPPROTO_UDP))
            return fail(UNSUPPORTED);
        return allocate(UDP, !!(a[1] & 0x20000000), 0, 0);
    case S_EVENT:
        if (a[0] == UINT64_MAX) return fail(INVALID_ARG);
        return allocate(EVENT, !!(a[1] & 4), !!(a[1] & 1), a[0]);
    case S_POLL: return poll_many(P(0), a[1], (int)a[2]);
    case S_SELECT: return select_many(fd, P(1), P(2), P(3), P(4));
    default: break;
    }
    Descriptor *s = get(fd);
    if (!s) return fail(BAD_FD);
    switch (op) {
    case S_EVENT_READ: return P(1) ? event_io(s, P(1), 0) : fail(INVALID_ARG);
    case S_EVENT_WRITE: return event_io(s, NULL, a[1]);
    case S_BIND: return bind_port(s, P(1), (unsigned)a[2]);
    case S_SET_OPT: return set_option(s, (int)a[1], (int)a[2], P(3), (unsigned)a[4]);
    case S_SEND_TO: return send_datagram(s, P(1), a[2], P(4), (unsigned)a[5]);
    case S_RECV_FROM: return receive(s, P(1), a[2], (int)a[3], P(4), P(5));
    case S_RECV: return receive(s, P(1), a[2], (int)a[3], NULL, NULL);
    case S_SHUTDOWN:
        if ((unsigned)a[1] > 2 || s->kind != UDP) return fail(INVALID_ARG);
        if ((int)a[1] != 1) s->read_closed = 1;
        if ((int)a[1] != 0) s->write_closed = 1;
        break;
    case S_CLOSE:
        while (s->first) pop(s);
        s->kind = 0;
        break;
    default: return fail(UNSUPPORTED);
    }
    WakeAllConditionVariable(&lan_wake);
    return 0;
}
