// The LDN room state machine. Each client has one UDP endpoint. The host
// assigns a virtual IP per node and forwards only within this room.
#include "lan_internal_win.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define BAD_STATE LAN_RESULT(32)
#define BAD_INPUT LAN_RESULT(96)
#define NO_NETWORK LAN_RESULT(31)
#define HEARTBEAT_MS 600
#define TIMEOUT_MS 8000
#define A(i) args[i]
#define P(i) ((void *)(uintptr_t)A(i))

enum { FIND = 1, OFFER, JOIN, ROOM, DENIED, PING, LEAVE, CLOSED, DATA, CHECK_HOST, HOST_ALIVE };

typedef struct {
    LanEndpoint ep;
    uint64_t id, cookie, last_seen;
    uint32_t seq;
    uint64_t history;
} Peer;
typedef struct {
    LanNetworkId id;
    LanId parameter;
    uint64_t sender, cookie;
    LanMac mac;
    int16_t version;
    uint16_t security;
    uint8_t hidden, reserved;
    char name[33];
    uint8_t proof[32];
} Request;

SRWLOCK lan_lock = SRWLOCK_INIT;
CONDITION_VARIABLE lan_wake = CONDITION_VARIABLE_INIT;
LanOptions lan_options;
static int configured, allow_setup;
static LanOptions offline;
static LanMac identity;
static int network_mode, requested;
// The menu can ask whether a host is running before either player has
// reached the radio. A probe never joins a room or allocates a player slot.
static struct {
    uint64_t token, sent[3];
    unsigned tries;
    int answered;
    LanReach reply;
} check;
static struct {
    int state, reason, hidden, my_slot, protocol;
    uint64_t event, next_ping;
    LanInfo info;
    LanSecurity security;
    LanMac filter[8];
    unsigned filters;
    Peer peers[LAN_MAX_PLAYERS];   // The guest keeps its host in slot zero.
    uint32_t revision;
    uint64_t scanning, joining;
    int got_offer, private_scan;
    LanInfo offer;
    uint32_t join_result;
    uint64_t packets_in, packets_out;
} room;

void lan_log(const char *fmt, ...) {
    if (!lan_options.log) return;
    char text[300];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    lan_options.log(text);
}

// One UDP endpoint per invitation. Raiders finalizes LDN
// between scanning and creating a room, often within the same frame.
// Rebinding there can fail with WSAEADDRINUSE even when this is the only game.
int lan_configure(const LanOptions *o) {
    AcquireSRWLockExclusive(&lan_lock);
    if (configured) {
        ReleaseSRWLockExclusive(&lan_lock);
        return 0;
    }
    lan_options = *o;
    configured = lan_random(&identity, sizeof identity) && lan_wire_open(o);
    identity.b[0] = 2;
    SecureZeroMemory(lan_options.key, sizeof lan_options.key);
    if (!configured) lan_options = offline;
    ReleaseSRWLockExclusive(&lan_lock);
    return configured;
}

static void notify(void) {
    WakeAllConditionVariable(&lan_wake);
    if (room.event && lan_options.signal) lan_options.signal(room.event);
}

static void change(int state) {
    if (room.state != state) {
        lan_log("state %d -> %d, nodes %d, local slot %d", room.state, state, room.info.count, room.my_slot);
        room.state = state;
        notify();
    }
}

static int active(void) { return room.state == LAN_CREATED || room.state == LAN_CONNECTED; }

// The radio can already be open when the player visits the menu. It sees
// an empty scan until an invitation is configured. No socket is needed for this.
void lan_allow_setup(const LanOptions *callbacks) {
    AcquireSRWLockExclusive(&lan_lock);
    allow_setup = 1;
    offline = (LanOptions){.signal = callbacks->signal, .log = callbacks->log, .trace = callbacks->trace};
    if (!configured) lan_options = offline;
    ReleaseSRWLockExclusive(&lan_lock);
}

int lan_members(int *players, int *limit) {
    // Called on the present path. Never wait for a network operation or scan.
    if (!TryAcquireSRWLockShared(&lan_lock)) return 0;
    *players = active() ? room.info.count : 0;
    *limit = active() ? room.info.limit : 0;
    ReleaseSRWLockShared(&lan_lock);
    return 1;
}

// Only the menu worker opens and closes interactive endpoints. Preserve
// the radio's state, event and protocol across a change of invitation.
int lan_release_idle(void) {
    AcquireSRWLockExclusive(&lan_lock);
    if (active() || room.scanning || room.joining) {
        ReleaseSRWLockExclusive(&lan_lock);
        return 0;
    }
    int close = configured;
    configured = 0;
    memset(&check, 0, sizeof check);
    room.got_offer = 0;
    SecureZeroMemory(&room.offer, sizeof room.offer);
    SecureZeroMemory(&identity, sizeof identity);
    lan_options = offline;
    ReleaseSRWLockExclusive(&lan_lock);
    if (close) lan_wire_close();
    return 1;
}

uint32_t lan_local_ip(void) { return LAN_BASE + room.my_slot; }

static int equal_id(LanId a, LanId b) { return !memcmp(&a, &b, sizeof a); }
static int equal_mac(LanMac a, LanMac b) { return !memcmp(&a, &b, sizeof a); }
static int match(Peer *p, LanEndpoint from, uint64_t sender, uint64_t cookie) {
    return p->id == sender && p->cookie == cookie && from.address == p->ep.address && from.port == p->ep.port;
}

// Drop duplicate datagrams, but allow reordering on Wi-Fi.
static int fresh(Peer *p, uint32_t serial) {
    if (serial > p->seq) {
        unsigned d = serial - p->seq;
        p->history = d >= 64 ? 1 : (p->history << d) | 1;
        p->seq = serial;
    } else {
        unsigned d = p->seq - serial;
        if (d >= 64 || ((p->history >> d) & 1)) return 0;
        p->history |= UINT64_C(1) << d;
    }
    p->last_seen = GetTickCount64();
    return 1;
}

static LanEndpoint server(void) {
    return (LanEndpoint){htonl(lan_options.ip), htons(lan_options.port)};
}

static int check_send(uint64_t now) {
    unsigned attempt = check.tries++;
    check.sent[attempt] = now;
    LanHeader h = {.kind = CHECK_HOST, .cookie = check.token, .revision = attempt};
    return lan_wire_send(server(), &h, NULL, 0);
}

int lan_check_begin(void) {
    AcquireSRWLockExclusive(&lan_lock);
    int ok = configured && !lan_options.host && !active() && !check.token;
    if (ok) {
        memset(&check, 0, sizeof check);
        ok = lan_random(&check.token, sizeof check.token) && check.token && check_send(GetTickCount64());
        if (!ok) check.token = 0;
    }
    ReleaseSRWLockExclusive(&lan_lock);
    return ok;
}

// Polled off the render thread. Zero means in progress, -1 means no answer.
int lan_check_poll(LanReach *result) {
    AcquireSRWLockExclusive(&lan_lock);
    uint64_t now = GetTickCount64();
    int r = 0;
    if (!check.token || !configured) r = -1;
    else if (check.answered) {
        *result = check.reply;
        r = 1;
    } else if (now - check.sent[0] >= 2000) r = -1;
    else if (check.tries < 3 && now - check.sent[check.tries - 1] >= 450) check_send(now);
    if (r) check.token = 0;
    ReleaseSRWLockExclusive(&lan_lock);
    return r;
}

static LanHeader header(int kind, const Peer *p) {
    return (LanHeader){.kind = (uint8_t)kind, .session = room.info.id.session, .revision = room.revision,
                       .target = p->id, .cookie = p->cookie, .src = (uint8_t)room.my_slot};
}

static void signal_peer(int slot, int kind, int reason) {
    Peer *p = &room.peers[slot];
    if (!p->id) return;
    LanHeader h = header(kind, p);
    h.dst = (uint8_t)slot;
    if (kind == ROOM) lan_wire_send(p->ep, &h, &room.info, sizeof room.info);
    else {
        h.revision = (uint32_t)reason;
        lan_wire_send(p->ep, &h, NULL, 0);
    }
}

static void publish(int signal) {
    ++room.revision;
    for (int i = 1; i < LAN_MAX_PLAYERS; i++) signal_peer(i, ROOM, 0);
    if (signal) notify();
}

static void drop(int slot, int reason) {
    if (!room.peers[slot].id) return;
    if (reason) signal_peer(slot, CLOSED, reason);
    room.peers[slot] = (Peer){0};
    room.info.nodes[slot] = (LanNode){.id = (uint8_t)slot};
    --room.info.count;
    lan_log("node %d left, reason %d, nodes %d", slot, reason, room.info.count);
    publish(1);
}

static void leave(int reason) {
    if (room.state == LAN_CREATED) {
        for (int i = 1; i < LAN_MAX_PLAYERS; i++) signal_peer(i, CLOSED, reason);
    } else if (room.state == LAN_CONNECTED && reason == 1) signal_peer(0, LEAVE, 0);
    if (active())
        lan_log("room ended, reason %d, game datagrams sent %llu received %llu", reason,
                (unsigned long long)room.packets_out, (unsigned long long)room.packets_in);
    room.reason = reason;
    room.my_slot = 0;
    room.scanning = room.joining = 0;
    room.filters = 0;
    room.info = (LanInfo){0};
    SecureZeroMemory(&room.security, sizeof room.security);
    memset(room.peers, 0, sizeof room.peers);
    lan_flush_datagrams();
    if (room.state == LAN_CREATED) change(LAN_AP);
    if (room.state == LAN_CONNECTED) change(LAN_STATION);
    WakeAllConditionVariable(&lan_wake);
}

static int allowed(LanMac mac) {
    if (room.info.policy == LAN_ACCEPT) return 1;
    if (room.info.policy == LAN_REFUSE) return 0;
    int listed = 0;
    for (unsigned i = 0; i < room.filters; i++) listed |= equal_mac(room.filter[i], mac);
    return room.info.policy == LAN_ALLOW_LIST ? listed : !listed;
}

static void node_init(unsigned slot, LanMac mac, const char *name, int16_t version) {
    LanNode *node = &room.info.nodes[slot];
    *node = (LanNode){.ip = LAN_BASE + slot, .mac = mac, .id = (uint8_t)slot, .connected = 1, .version = version};
    memcpy(node->name, name, strnlen(name, 32));
    ++room.info.count;
}

static uint32_t create(const LanConfig *cfg, const LanSecurity *sec, const LanParameter *param,
                       const LanUser *user, int count, const LanAddress *list) {
    if (!configured || room.state != LAN_AP || !lan_options.host) return BAD_STATE;
    if (!cfg || !sec || !user || sec->length > 64 || count < 0 || count > 8 || (count && !list)) return BAD_INPUT;
    if (!cfg->limit || cfg->limit > 8) return LAN_RESULT(30);
    LanInfo *info = &room.info;
    if (param) {
        info->parameter = param->data;
        info->id.session = param->session;
    } else if (!lan_random(&info->parameter, 16) || !lan_random(&info->id.session, 16)) return NO_NETWORK;
    if (!lan_random(&info->auth_id, 8)) return NO_NETWORK;
    info->id.intent = cfg->intent;
    info->bssid = identity;
    info->channel = cfg->channel ? cfg->channel : 6;
    info->type = 2;
    info->strength = 3;
    info->security = sec->mode;
    info->limit = cfg->limit < LAN_MAX_PLAYERS ? cfg->limit : LAN_MAX_PLAYERS;
    info->count = 0;
    info->ssid.len = (uint8_t)snprintf(info->ssid.text, sizeof info->ssid.text, "SPR-%08x", (unsigned)info->auth_id);
    for (int i = 0; i < 8; i++) info->nodes[i] = (LanNode){.id = (uint8_t)i};
    node_init(0, identity, user->name, cfg->version);
    room.security = *sec;
    room.hidden = param != NULL;
    room.reason = 0;
    room.revision = 1;
    room.packets_in = room.packets_out = 0;
    for (int i = 0; i < count; i++) room.filter[i] = list[i].mac;
    if (count) {
        room.filters = count;
        info->policy = LAN_ALLOW_LIST;
    }
    lan_log("created %s room, version %d, capacity %d, channel %d", param ? "private" : "public",
            cfg->version, info->limit, info->channel);
    change(LAN_CREATED);
    return 0;
}

static int same_intent(LanIntent a, LanIntent b) {
    return a.title == b.title && a.scene == b.scene;
}

static uint32_t check_request(const Request *r) {
    if (!same_intent(r->id.intent, room.info.id.intent) || !equal_id(r->id.session, room.info.id.session) ||
        r->hidden != room.hidden || (r->hidden && !equal_id(r->parameter, room.info.parameter))) return NO_NETWORK;
    if (r->security != room.security.mode || !allowed(r->mac)) return LAN_RESULT(20);
    uint8_t proof[32], diff = 0;
    if (!lan_proof(&room.security, r, offsetof(Request, proof), proof)) return LAN_RESULT(20);
    for (size_t i = 0; i < sizeof proof; i++) diff |= proof[i] ^ r->proof[i];
    if (diff) return LAN_RESULT(20);
    if (room.info.count >= room.info.limit) return LAN_RESULT(67);
    int local = room.info.nodes[0].version;
    if (r->version != local) return LAN_RESULT(r->version < local ? 113 : 114);
    return 0;
}

static void receive_join(LanEndpoint from, uint64_t sender, uint32_t serial, const LanHeader *h, const Request *r) {
    if (r->sender != sender || r->cookie != h->cookie || !h->cookie) return;
    int slot = 0;
    for (int i = 1; i < LAN_MAX_PLAYERS; i++) {
        Peer *p = &room.peers[i];
        if (match(p, from, sender, h->cookie)) {
            if (fresh(p, serial)) signal_peer(i, ROOM, 0);
            return;
        }
        if (p->id == sender || (p->id && equal_mac(r->mac, room.info.nodes[i].mac))) return;
        if (!slot && !p->id) slot = i;
    }
    uint32_t error = check_request(r);
    if (error || !slot || equal_mac(r->mac, identity)) {
        LanHeader no = {.kind = DENIED, .cookie = h->cookie, .target = sender, .session = room.info.id.session,
                        .revision = error ? error : LAN_RESULT(67)};
        lan_wire_send(from, &no, NULL, 0);
        lan_log("join refused, result %#x", no.revision);
        return;
    }
    room.peers[slot] = (Peer){.ep = from, .id = sender, .cookie = h->cookie};
    fresh(&room.peers[slot], serial);
    node_init(slot, r->mac, r->name, r->version);
    lan_log("node %d joined, nodes %d", slot, room.info.count);
    publish(1);
}

static int valid_info(const LanInfo *v) {
    if (!v->limit || v->limit > LAN_MAX_PLAYERS || !v->count || v->count > v->limit ||
        v->ad_size > LAN_AD_MAX || v->ssid.len > 32 || v->ssid.text[v->ssid.len] || v->type != 2 ||
        v->policy > LAN_ALLOW_LIST || !v->nodes[0].connected) return 0;
    unsigned n = 0;
    for (unsigned i = 0; i < 8; i++) {
        const LanNode *p = &v->nodes[i];
        if (p->id != i || p->name[32] || p->connected > 1) return 0;
        if (!p->connected) continue;
        if (i >= LAN_MAX_PLAYERS || p->ip != LAN_BASE + i) return 0;
        ++n;
    }
    return n == v->count;
}

static int matches(const LanInfo *v, const LanFilter *f, int channel) {
    if (channel > 0 && channel != v->channel) return 0;
    if (!f) return 1;
    unsigned mask = f->flags;
    if ((mask & 1) && f->id.intent.title != v->id.intent.title) return 0;
    if ((mask & 2) && !equal_id(f->id.session, v->id.session)) return 0;
    if ((mask & 4) && !(v->type & f->type)) return 0;
    if ((mask & 8) && !equal_mac(v->bssid, f->mac)) return 0;
    if ((mask & 16) && (v->ssid.len != f->ssid.len || memcmp(v->ssid.text, f->ssid.text, v->ssid.len))) return 0;
    if ((mask & 32) && f->id.intent.scene != v->id.intent.scene) return 0;
    return 1;
}

static uint32_t scan(LanInfo *out, int32_t *count, int max, const LanFilter *filter, int channel, int hidden) {
    if (!count || !out || max < 1) return BAD_INPUT;
    *count = 0;
    // Raiders scans for other access points while ending recruitment.
    // This invitation exposes exactly one room, never its own beacon.
    if (active()) {
        if (lan_options.trace) lan_log("scan while active, private %d, filter %#x", hidden, filter ? filter->flags : 0);
        return 0;
    }
    if (room.state != LAN_READY && room.state != LAN_STATION) return BAD_STATE;
    if (!configured || lan_options.host) return 0;
    if (room.scanning || room.joining) return BAD_STATE;
    uint64_t token;
    if (!lan_random(&token, sizeof token) || !token) return NO_NETWORK;
    room.scanning = token;
    room.got_offer = 0;
    room.private_scan = hidden;
    LanHeader h = {.kind = FIND, .cookie = token, .src = (uint8_t)hidden};
    uint64_t end = GetTickCount64() + (lan_options.uu ? 900 : 300), retry = 0;
    for (uint64_t now; room.scanning == token && !room.got_offer && (now = GetTickCount64()) < end;) {
        // Unrelated eventfd and socket notifications must not trigger extra scans.
        if (now >= retry) {
            lan_wire_send(server(), &h, NULL, 0);
            retry = now + (lan_options.uu ? 180 : 100);
        }
        SleepConditionVariableSRW(&lan_wake, &lan_lock, (DWORD)((end < retry ? end : retry) - now), 0);
    }
    if (room.scanning != token) return BAD_STATE;
    room.scanning = 0;
    if (room.got_offer && matches(&room.offer, filter, channel)) {
        out[0] = room.offer;
        *count = 1;
    }
    if (lan_options.trace)
        lan_log("scan private %d, max %d, filter %#x, channel %d, offers %d, matched %d", hidden, max,
                filter ? filter->flags : 0, channel, room.got_offer, *count);
    return 0;
}

static uint32_t join_room(const LanInfo *info, const LanConfig *cfg, const LanSecurity *sec,
                          const LanParameter *param, const LanUser *user, int version) {
    if (!configured || lan_options.host || room.state != LAN_STATION || room.scanning || room.joining) return BAD_STATE;
    if (!sec || !user || sec->length > 64 || (!info && (!param || !cfg))) return BAD_INPUT;
    Request r;
    memset(&r, 0, sizeof r);
    if (info) r.id = info->id;
    else {
        r.id = (LanNetworkId){cfg->intent, param->session};
        r.parameter = param->data;
        r.hidden = 1;
    }
    r.mac = identity;
    r.sender = lan_wire_id();
    r.version = (int16_t)version;
    r.security = sec->mode;
    memcpy(r.name, user->name, strnlen(user->name, 32));
    if (!lan_random(&r.cookie, sizeof r.cookie) || !r.cookie ||
        !lan_proof(sec, &r, offsetof(Request, proof), r.proof)) return NO_NETWORK;
    room.joining = r.cookie;
    room.info.id = r.id;
    room.join_result = NO_NETWORK;
    room.peers[0] = (Peer){.ep = server(), .cookie = r.cookie};
    LanHeader h = {.kind = JOIN, .cookie = r.cookie, .session = r.id.session};
    uint64_t end = GetTickCount64() + (lan_options.uu ? 3600 : 2200), retry = 0;
    for (uint64_t now; room.joining == r.cookie && (now = GetTickCount64()) < end;) {
        if (now >= retry) {
            lan_wire_send(server(), &h, &r, sizeof r);
            retry = now + (lan_options.uu ? 300 : 150);
        }
        SleepConditionVariableSRW(&lan_wake, &lan_lock, (DWORD)((end < retry ? end : retry) - now), 0);
    }
    if (room.joining == r.cookie) room.joining = 0;
    lan_log("join returned %#x", room.join_result);
    return room.state == LAN_CONNECTED ? 0 : room.join_result ? room.join_result : NO_NETWORK;
}

static void relay(int src, int dst, uint16_t sport, uint16_t dport, const void *data, size_t len) {
    if (src && (dst == 0 || dst == LAN_BROADCAST)) {
        lan_deliver((uint8_t)src, sport, dport, data, len);
        ++room.packets_in;
    }
    for (int i = 1; i < LAN_MAX_PLAYERS; i++) {
        Peer *p = &room.peers[i];
        if (!p->id || src == i || (dst != LAN_BROADCAST && dst != i)) continue;
        LanHeader h = header(DATA, p);
        h.src = (uint8_t)src;
        h.dst = (uint8_t)dst;
        h.sport = sport;
        h.dport = dport;
        lan_wire_send(p->ep, &h, data, len);
    }
}

int lan_transmit(uint32_t address, uint16_t sport, uint16_t dport, const void *data, size_t len) {
    uint32_t slot = address - LAN_BASE;
    if (address == INADDR_BROADCAST || address == (LAN_BASE | ~LAN_MASK)) slot = LAN_BROADCAST;
    else if (slot >= LAN_MAX_PLAYERS) return 0;
    if (!active()) return 0;
    if (slot == (unsigned)room.my_slot) {
        lan_deliver((uint8_t)slot, sport, dport, data, len);
    } else if (room.state == LAN_CREATED) {
        relay(0, slot, sport, dport, data, len);
    } else {
        Peer *p = &room.peers[0];
        LanHeader h = header(DATA, p);
        h.dst = (uint8_t)slot;
        h.sport = sport;
        h.dport = dport;
        if (!lan_wire_send(p->ep, &h, data, len)) return 0;
    }
    ++room.packets_out;
    return 1;
}

static void guest_update(LanEndpoint from, uint64_t sender, uint32_t serial, const LanHeader *h, const LanInfo *v) {
    int slot = h->dst;
    if (slot < 1 || slot >= LAN_MAX_PLAYERS || !valid_info(v) || !v->nodes[slot].connected ||
        !equal_mac(v->nodes[slot].mac, identity) || !equal_id(v->id.session, h->session) ||
        !same_intent(room.info.id.intent, v->id.intent)) return;
    Peer *p = &room.peers[0];
    if (room.joining && h->cookie == room.joining) {
        *p = (Peer){.ep = from, .id = sender, .cookie = h->cookie};
        fresh(p, serial);
        room.my_slot = slot;
        room.info = *v;
        room.revision = h->revision;
        room.join_result = room.reason = 0;
        room.joining = 0;
        room.next_ping = 0;
        room.packets_in = room.packets_out = 0;
        change(LAN_CONNECTED);
    } else if (room.state == LAN_CONNECTED && slot == room.my_slot && match(p, from, sender, h->cookie) &&
               fresh(p, serial) && h->revision > room.revision) {
        int changed = memcmp(room.info.nodes, v->nodes, sizeof v->nodes);
        room.revision = h->revision;
        room.info = *v;
        if (changed) notify();
    }
}

void lan_receive(LanEndpoint from, uint64_t sender, uint32_t serial, const LanHeader *h, const void *data, size_t len) {
    if (!configured) return;
    if (h->kind == CHECK_HOST || h->kind == HOST_ALIVE) {
        if (len || !h->cookie || h->revision >= 3) return;
        if (lan_options.host && h->kind == CHECK_HOST && !h->target) {
            LanHeader reply = {.kind = HOST_ALIVE, .cookie = h->cookie, .revision = h->revision, .target = sender};
            if (room.state == LAN_CREATED) {
                reply.src = room.info.count;
                reply.dst = room.info.limit;
            }
            lan_wire_send(from, &reply, NULL, 0);
        } else if (!lan_options.host && h->kind == HOST_ALIVE && h->target == lan_wire_id() &&
                   check.token == h->cookie && h->revision < check.tries && !check.answered &&
                   h->src <= h->dst && h->dst <= LAN_MAX_PLAYERS) {
            check.answered = 1;
            check.reply = (LanReach){(uint32_t)(GetTickCount64() - check.sent[h->revision]), h->src, h->dst};
        }
        return;
    }
    if (room.state == LAN_NONE) return;
    if (room.state == LAN_CREATED) {
        if (h->kind == FIND && !len && h->src == room.hidden && h->cookie) {
            LanHeader out = {.kind = OFFER, .target = sender, .cookie = h->cookie, .src = h->src};
            lan_wire_send(from, &out, &room.info, sizeof room.info);
            return;
        }
        if (!equal_id(h->session, room.info.id.session)) return;
        if (h->kind == JOIN && len == sizeof(Request)) {
            Request r;
            memcpy(&r, data, sizeof r);
            receive_join(from, sender, serial, h, &r);
            return;
        }
        int i = h->src;
        if (i < 1 || i >= LAN_MAX_PLAYERS || h->target != lan_wire_id()) return;
        Peer *p = &room.peers[i];
        if (!match(p, from, sender, h->cookie) || !fresh(p, serial)) return;
        if (h->kind == LEAVE) drop(i, 0);
        else if (h->kind == PING) signal_peer(i, ROOM, 0);
        else if (h->kind == DATA && h->dport && h->sport) relay(i, h->dst, h->sport, h->dport, data, len);
        return;
    }
    if (lan_options.host || h->target != lan_wire_id()) return;
    if (h->kind == OFFER && len == sizeof(LanInfo) && room.scanning && h->cookie == room.scanning &&
        h->src == room.private_scan) {
        LanInfo v;
        memcpy(&v, data, sizeof v);
        if (valid_info(&v)) {
            room.offer = v;
            room.got_offer = 1;
            WakeAllConditionVariable(&lan_wake);
        }
        return;
    }
    if (!equal_id(h->session, room.info.id.session)) return;
    if (h->kind == ROOM && len == sizeof(LanInfo)) {
        LanInfo v;
        memcpy(&v, data, sizeof v);
        guest_update(from, sender, serial, h, &v);
    } else if (room.joining && h->cookie == room.joining && h->kind == DENIED) {
        room.join_result = h->revision ? h->revision : NO_NETWORK;
        room.joining = 0;
        WakeAllConditionVariable(&lan_wake);
    } else if (room.state == LAN_CONNECTED && match(&room.peers[0], from, sender, h->cookie) &&
               fresh(&room.peers[0], serial)) {
        if (h->kind == CLOSED) leave(h->revision <= 6 ? h->revision : 6);
        else if (h->kind == DATA && h->src < LAN_MAX_PLAYERS && room.info.nodes[h->src].connected &&
                 (h->dst == room.my_slot || h->dst == LAN_BROADCAST) && h->sport && h->dport) {
            lan_deliver(h->src, h->sport, h->dport, data, len);
            ++room.packets_in;
        }
    }
}

void lan_tick(uint64_t now) {
    if (room.state == LAN_CONNECTED) {
        if (now - room.peers[0].last_seen > TIMEOUT_MS) leave(6);
        else if (now >= room.next_ping) {
            signal_peer(0, PING, 0);
            room.next_ping = now + HEARTBEAT_MS;
        }
    } else if (room.state == LAN_CREATED) {
        for (int i = 1; i < LAN_MAX_PLAYERS; i++)
            if (room.peers[i].id && now - room.peers[i].last_seen > TIMEOUT_MS) drop(i, 6);
    }
}

static int64_t service(enum LanOp op, const uint64_t *args) {
    switch (op) {
    case N_MODE:
        network_mode = !!(uint8_t)A(0);
        if (lan_options.trace) lan_log("local network mode %d", network_mode);
        return 0;
    case N_SUBMIT: requested = network_mode; return 0;
    case N_CANCEL: requested = 0; return 0;
    case N_AVAILABLE: return network_mode && requested;
    case N_CONFIG:
        if (!network_mode && !active()) return 110;
        for (int i = 0; i < 5; i++)
            if (P(i)) *(uint32_t *)P(i) = htonl(i == 0 ? lan_local_ip() : i == 1 ? LAN_MASK : i == 2 ? LAN_BASE : 0);
        return 0;
    case N_PROXY: return 110;
    case L_STATE: return room.state;
    case L_REASON: return room.reason;
    case L_PROTOCOL: room.protocol = (int)A(0); return 0;
    case L_ATTACH: room.event = A(0); return 0;
    case L_IP:
        if (!active()) return LAN_RESULT(33);
        if (P(0)) *(uint32_t *)P(0) = lan_local_ip();
        if (P(1)) *(uint32_t *)P(1) = LAN_MASK;
        return 0;
    case L_INFO:
        if (!active() || !P(0)) return BAD_STATE;
        memcpy(P(0), &room.info, sizeof room.info);
        return 0;
    case L_PARAM:
        if (!active() || !P(0)) return BAD_STATE;
        *(LanParameter *)P(0) = (LanParameter){room.info.parameter, room.info.id.session};
        return 0;
    case L_OPEN_AP:
    case L_OPEN_STATION:
        if (room.state != LAN_READY) return BAD_STATE;
        change(op == L_OPEN_AP ? LAN_AP : LAN_STATION);
        return 0;
    case L_CREATE: return create(P(0), P(1), NULL, P(2), 0, NULL);
    case L_CREATE_PRIVATE:
        if (!P(2)) return BAD_INPUT;
        return create(P(0), P(1), P(2), P(3), (int)A(4), P(5));
    case L_ADVERTISE:
        if (A(1) > LAN_AD_MAX) return LAN_RESULT(10);
        if (A(1) && !P(0)) return BAD_INPUT;
        if (room.state != LAN_AP && room.state != LAN_CREATED) return BAD_STATE;
        if (room.info.ad_size == A(1) && (!A(1) || !memcmp(room.info.ad, P(0), A(1)))) return 0;
        room.info.ad_size = (uint16_t)A(1);
        memset(room.info.ad, 0, LAN_AD_MAX);
        if (A(1)) memcpy(room.info.ad, P(0), A(1));
        if (room.state == LAN_CREATED) publish(0);
        return 0;
    case L_SCAN:
    case L_SCAN_PRIVATE: return scan(P(0), P(1), (int)A(2), P(3), (int)A(4), op == L_SCAN_PRIVATE);
    case L_CONNECT: return join_room(P(0), NULL, P(1), NULL, P(2), (int)A(3));
    case L_CONNECT_PRIVATE: return join_room(NULL, P(0), P(1), P(2), P(3), (int)A(4));
    case L_POLICY:
        if ((unsigned)A(0) > LAN_ALLOW_LIST) return BAD_INPUT;
        room.info.policy = (uint8_t)A(0);
        if (room.state == LAN_CREATED) publish(0);
        return 0;
    case L_ALLOW: {
        LanMac mac;
        memcpy(&mac, &A(0), sizeof mac);
        for (unsigned i = 0; i < room.filters; i++) if (equal_mac(mac, room.filter[i])) return 0;
        if (room.filters >= 8) return BAD_INPUT;
        room.filter[room.filters++] = mac;
        return 0;
    }
    case L_REJECT: {
        unsigned slot = (uint32_t)A(0) - LAN_BASE;
        if (room.state != LAN_CREATED || !slot || slot >= LAN_MAX_PLAYERS || !room.peers[slot].id) return BAD_INPUT;
        drop(slot, 5);
        return 0;
    }
    case L_DESTROY:
    case L_DISCONNECT:
        if (room.state != (op == L_DESTROY ? LAN_CREATED : LAN_CONNECTED)) return BAD_STATE;
        leave(op == L_DESTROY ? 3 : 1);
        return 0;
    case L_CLOSE_AP:
    case L_CLOSE_STATION:
        if (op == L_CLOSE_AP ? (room.state != LAN_AP && room.state != LAN_CREATED)
                             : (room.state != LAN_STATION && room.state != LAN_CONNECTED)) return BAD_STATE;
        leave(active() ? (op == L_CLOSE_AP ? 3 : 1) : 0);
        change(LAN_READY);
        return 0;
    default: return BAD_INPUT;
    }
}

int64_t lan_call(enum LanOp op, const uint64_t args[8]) {
    AcquireSRWLockExclusive(&lan_lock);
    int64_t result = 0;
    if (op == L_INIT) {
        if (!configured && !allow_setup) result = LAN_RESULT(22);
        else if (room.state == LAN_NONE) change(LAN_READY);
    } else if (op == L_FINALIZE) {
        if (room.state != LAN_NONE) {
            room.event = 0;
            leave(lan_options.host ? 3 : 1);
            SecureZeroMemory(&room, sizeof room);
        }
    } else result = op < S_INIT ? service(op, args) : lan_socket_call(op, args);
    ReleaseSRWLockExclusive(&lan_lock);
    return result;
}

void lan_shutdown(void) {
    AcquireSRWLockExclusive(&lan_lock);
    int close = configured;
    if (close) {
        configured = 0;
        memset(&check, 0, sizeof check);
        room.event = 0;
        leave(lan_options.host ? 3 : 1);
        SecureZeroMemory(&room, sizeof room);
    }
    ReleaseSRWLockExclusive(&lan_lock);
    // The receiver can be finishing a callback that needs lan_lock.
    if (close) lan_wire_close();
}
