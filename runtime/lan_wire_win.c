// A private room uses one IPv4 UDP socket and a fresh 128-bit invitation.
// Only this file talks to Winsock. Guest IPs are never passed to sendto.
#include "lan_internal_win.h"
#include <bcrypt.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIGNATURE UINT32_C(0x014c5053)
#define PREFIX 28u       // 12-byte GCM nonce followed by a 16-byte tag
#define CAP (PREFIX + sizeof(LanHeader) + LAN_DATA_MAX)
_Static_assert(CAP <= 65507, "UDP payload");

static struct {
    SOCKET fd;
    WSAEVENT readable, stop;
    HANDLE worker;
    BCRYPT_ALG_HANDLE alg;
    BCRYPT_KEY_HANDLE key;
    LanAdapter cloud;
    uint64_t id;
    uint32_t counter;
    uint8_t tx[CAP], rx[CAP];
} wire = {.fd = INVALID_SOCKET};

static int nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int lan_parse(LanOptions *o, const char *role, const char *ip, const char *port, const char *key) {
    LanOptions v = {.port = LAN_PORT};
    IN_ADDR addr;
    if (!role || !ip || !key || strlen(key) != 32) return 0;
    if (!strcmp(role, "host")) v.host = 1;
    else if (strcmp(role, "guest")) return 0;
    if (InetPtonA(AF_INET, ip, &addr) != 1 || !lan_private(v.ip = ntohl(addr.s_addr))) return 0;
    if (port && *port) {
        if (strlen(port) > 5 || strspn(port, "0123456789") != strlen(port)) return 0;
        unsigned long n = strtoul(port, NULL, 10);
        if (n < 1024 || n > 65535) return 0;
        v.port = (uint16_t)n;
    }
    for (int i = 0; i < 16; i++) {
        int a = nibble(key[i * 2]), b = nibble(key[i * 2 + 1]);
        if (a < 0 || b < 0) return 0;
        v.key[i] = (uint8_t)(a * 16 + b);
    }
    if (!memcmp(v.key, (uint8_t[16]){0}, 16)) return 0;
    *o = v;
    return 1;
}

int lan_random(void *dst, size_t size) {
    return BCryptGenRandom(NULL, dst, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

void lan_format_invitation(const LanOptions *o, char text[80]) {
    char ip[INET_ADDRSTRLEN];
    IN_ADDR addr;
    addr.s_addr = htonl(o->ip);
    if (!InetNtopA(AF_INET, &addr, ip, sizeof ip)) { text[0] = 0; return; }
    int pos = snprintf(text, 80, "%s-%s-%u-", o->uu ? "SPRU1" : "SPR1", ip, o->port);
    for (size_t i = 0; i < sizeof o->key; i++) snprintf(text + pos + 2 * i, 3, "%02x", o->key[i]);
}

int lan_invitation(LanOptions *o, const char *text) {
    if (!text) return 0;
    text += strspn(text, " \t\r\n");
    size_t len = strcspn(text, " \t\r\n");
    if (len >= 80 || len < 5 || text[len + strspn(text + len, " \t\r\n")]) return 0;
    char copy[80];
    memcpy(copy, text, len);
    copy[len] = 0;
    int uu = !strncmp(copy, "SPRU1-", 6);
    if (!uu && strncmp(copy, "SPR1-", 5)) return 0;
    char *ip = copy + (uu ? 6 : 5), *port = strchr(ip, '-');
    if (!port) return 0;
    *port++ = 0;
    char *key = strchr(port, '-');
    if (!key || port == key) return 0;
    *key++ = 0;
    LanOptions parsed;
    if (!lan_parse(&parsed, "guest", ip, port, key) || (uu && parsed.ip == INADDR_LOOPBACK)) return 0;
    parsed.uu = uu;
    *o = parsed;
    return 1;
}

// Bind a join to the game's security configuration without sending or logging its secret.
int lan_proof(const LanSecurity *security, const void *msg, size_t len, uint8_t out[32]) {
    BCRYPT_ALG_HANDLE alg = NULL;
    if (security->length > sizeof security->bytes ||
        BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG)) return 0;
    NTSTATUS r = BCryptHash(alg, (PUCHAR)security->bytes, security->length, (PUCHAR)msg, (ULONG)len, out, 32);
    BCryptCloseAlgorithmProvider(alg, 0);
    return r == 0;
}

static int crypt_packet(int sending, uint8_t *buf, size_t size) {
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = buf;
    info.cbNonce = 12;
    info.pbTag = buf + 12;
    info.cbTag = 16;
    ULONG n = (ULONG)(size - PREFIX), written = 0;
    PUCHAR data = buf + PREFIX;
    NTSTATUS r = sending ? BCryptEncrypt(wire.key, data, n, &info, NULL, 0, data, n, &written, 0)
                         : BCryptDecrypt(wire.key, data, n, &info, NULL, 0, data, n, &written, 0);
    return r == 0 && n == written;
}

uint64_t lan_wire_id(void) { return wire.id; }

int lan_wire_send(LanEndpoint to, const LanHeader *h, const void *data, size_t len) {
    if (len > LAN_DATA_MAX || wire.fd == INVALID_SOCKET || !to.port || wire.counter == UINT32_MAX) return 0;
    if (wire.cloud.index && !lan_on_link(&wire.cloud, ntohl(to.address))) return 0;
    struct sockaddr_in dst = {.sin_family = AF_INET, .sin_port = to.port};
    dst.sin_addr.s_addr = to.address;
    LanHeader header = *h;
    header.signature = SIGNATURE;
    ++wire.counter;
    memcpy(wire.tx, &wire.id, 8);
    memcpy(wire.tx + 8, &wire.counter, 4);
    memcpy(wire.tx + PREFIX, &header, sizeof header);
    if (len) memcpy(wire.tx + PREFIX + sizeof header, data, len);
    int size = (int)(len + PREFIX + sizeof header);
    if (!crypt_packet(1, wire.tx, size)) return 0;
    return sendto(wire.fd, (const char *)wire.tx, size, 0, (struct sockaddr *)&dst, sizeof dst) == size;
}

static void handle_packet(const struct sockaddr_in *from, int size) {
    uint32_t ip = ntohl(from->sin_addr.s_addr);
    if (size < (int)(PREFIX + sizeof(LanHeader)) || !lan_private(ip) ||
        (wire.cloud.index && !lan_on_link(&wire.cloud, ip)) ||
        (ip == INADDR_LOOPBACK) != (lan_options.ip == INADDR_LOOPBACK)) return;
    if (!lan_options.host && (ip != lan_options.ip || ntohs(from->sin_port) != lan_options.port)) return;
    uint64_t id;
    uint32_t serial;
    LanHeader header;
    memcpy(&id, wire.rx, 8);
    memcpy(&serial, wire.rx + 8, 4);
    if (!id || id == wire.id || !serial || !crypt_packet(0, wire.rx, size)) return;
    memcpy(&header, wire.rx + PREFIX, sizeof header);
    if (header.signature != SIGNATURE || (header.target && header.target != wire.id)) return;
    LanEndpoint ep = {from->sin_addr.s_addr, from->sin_port};
    lan_receive(ep, id, serial, &header, wire.rx + PREFIX + sizeof header, size - PREFIX - sizeof header);
}

static unsigned __stdcall pump(void *unused) {
    (void)unused;
    WSAEVENT events[] = {wire.stop, wire.readable};
    for (;;) {
        DWORD r = WSAWaitForMultipleEvents(2, events, FALSE, 100, FALSE);
        if (r == WSA_WAIT_EVENT_0 || r == WSA_WAIT_FAILED) break;
        if (r == WSA_WAIT_EVENT_0 + 1) {
            WSANETWORKEVENTS ev;
            if (WSAEnumNetworkEvents(wire.fd, wire.readable, &ev)) break;
            for (int k = 0; k < 64; k++) {
                struct sockaddr_in src;
                int n = sizeof src;
                int got = recvfrom(wire.fd, (char *)wire.rx, sizeof wire.rx, 0, (struct sockaddr *)&src, &n);
                if (got == SOCKET_ERROR) {
                    int e = WSAGetLastError();
                    if (e == WSAECONNRESET || e == WSAEMSGSIZE) continue;
                    break;
                }
                AcquireSRWLockExclusive(&lan_lock);
                handle_packet(&src, got);
                ReleaseSRWLockExclusive(&lan_lock);
            }
        }
        AcquireSRWLockExclusive(&lan_lock);
        lan_tick(GetTickCount64());
        ReleaseSRWLockExclusive(&lan_lock);
    }
    return 0;
}

void lan_wire_close(void) {
    if (wire.worker) {
        WSASetEvent(wire.stop);
        WaitForSingleObject(wire.worker, INFINITE);
        CloseHandle(wire.worker);
    }
    if (wire.fd != INVALID_SOCKET) closesocket(wire.fd);
    if (wire.stop) WSACloseEvent(wire.stop);
    if (wire.readable) WSACloseEvent(wire.readable);
    if (wire.key) BCryptDestroyKey(wire.key);
    if (wire.alg) BCryptCloseAlgorithmProvider(wire.alg, 0);
    SecureZeroMemory(&wire, sizeof wire);
    wire.fd = INVALID_SOCKET;
    WSACleanup();
}

int lan_wire_open(const LanOptions *o) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return 0;
    struct sockaddr_in local = {.sin_family = AF_INET, .sin_port = htons(o->host ? o->port : 0)};
    local.sin_addr.s_addr = htonl(o->host || o->ip == INADDR_LOOPBACK ? o->ip : INADDR_ANY);
    if (o->uu) {
        // Recheck immediately before opening. A stale UU address must never
        // silently fall back to the PC's default route or another tunnel.
        LanAdapter adapters[LAN_ADAPTER_MAX];
        int count = lan_adapters(adapters, LAN_ADAPTER_MAX);
        int i = lan_uu_adapter(adapters, count, o);
        if (i < 0) {
            lan_log("no matching UU cloud LAN adapter");
            lan_wire_close();
            return 0;
        }
        wire.cloud = adapters[i];
        local.sin_addr.s_addr = htonl(wire.cloud.ip);
    }
    int yes = 1, ttl = 1, bytes = 1024 * 1024;
    if (!lan_random(&wire.id, sizeof wire.id) || !wire.id ||
        BCryptOpenAlgorithmProvider(&wire.alg, BCRYPT_AES_ALGORITHM, NULL, 0) ||
        BCryptSetProperty(wire.alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof BCRYPT_CHAIN_MODE_GCM, 0) ||
        BCryptGenerateSymmetricKey(wire.alg, &wire.key, NULL, 0, (PUCHAR)o->key, sizeof o->key, 0)) goto fail;
    // A translator process may be started with inheritable handles while
    // the room is open. It must never keep the LAN port alive.
    wire.fd = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, NULL, 0,
                         WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    wire.readable = WSACreateEvent();
    wire.stop = WSACreateEvent();
    DWORD route = htonl(wire.cloud.index); // IP_UNICAST_IF expects network byte order.
    if (wire.fd == INVALID_SOCKET || !wire.readable || !wire.stop ||
        (route && setsockopt(wire.fd, IPPROTO_IP, IP_UNICAST_IF, (const char *)&route, sizeof route)) ||
        setsockopt(wire.fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&yes, sizeof yes) ||
        setsockopt(wire.fd, IPPROTO_IP, IP_TTL, (const char *)&ttl, sizeof ttl) ||
        bind(wire.fd, (struct sockaddr *)&local, sizeof local) ||
        WSAEventSelect(wire.fd, wire.readable, FD_READ)) goto fail;
    setsockopt(wire.fd, SOL_SOCKET, SO_RCVBUF, (const char *)&bytes, sizeof bytes);
    wire.worker = (HANDLE)_beginthreadex(NULL, 0, pump, NULL, 0, NULL);
    if (wire.worker) return 1;
fail:
    lan_log("could not open LAN endpoint (Winsock error %d)", WSAGetLastError());
    lan_wire_close();
    return 0;
}
