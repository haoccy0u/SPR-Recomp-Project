// Use the adapter description as Windows users can rename their connection.
// UU's game accelerator TAP device is separate from its cloud LAN interface.
#include "lan_internal_win.h"
#include <iphlpapi.h>
#include <stdlib.h>
#include <wchar.h>

int lan_private(uint32_t ip) {
    return ip == INADDR_LOOPBACK || (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8;
}

int lan_is_uu(const wchar_t *description) {
    static const wchar_t *const names[] = {L"UU Lanplay Wintun Tunnel", L"UU P2P LAN Play Wintun Tunnel"};
    if (!description) return 0;
    for (int i = 0; i < 2; ++i) {
        size_t len = wcslen(names[i]);
        if (_wcsnicmp(description, names[i], len)) continue;
        const wchar_t *tail = description + len;
        if (!*tail || (!wcsncmp(tail, L" #", 2) && tail[2] && !tail[2 + wcsspn(tail + 2, L"0123456789")])) return 1;
    }
    return 0;
}

static int compare_adapter(const void *a, const void *b) {
    const LanAdapter *x = a, *y = b;
    if (x->preference != y->preference) return x->preference < y->preference ? -1 : 1;
    if (x->index != y->index) return x->index < y->index ? -1 : 1;
    return (x->ip > y->ip) - (x->ip < y->ip);
}

int lan_adapters(LanAdapter *out, int capacity) {
    ULONG bytes = 16384, flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                 GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    IP_ADAPTER_ADDRESSES *head = NULL;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && result == ERROR_BUFFER_OVERFLOW; ++i) {
        free(head);
        head = malloc(bytes);
        if (!head) return 0;
        result = GetAdaptersAddresses(AF_INET, flags, NULL, head, &bytes);
    }
    int n = 0;
    if (result == NO_ERROR) for (IP_ADAPTER_ADDRESSES *p = head; p && n < capacity; p = p->Next) {
        if (p->OperStatus != IfOperStatusUp || !p->IfIndex || p->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        int uu = lan_is_uu(p->Description);
        for (IP_ADAPTER_UNICAST_ADDRESS *a = p->FirstUnicastAddress; a && n < capacity; a = a->Next) {
            if (!a->Address.lpSockaddr || a->Address.lpSockaddr->sa_family != AF_INET ||
                a->DadState != IpDadStatePreferred) continue;
            uint32_t ip = ntohl(((struct sockaddr_in *)a->Address.lpSockaddr)->sin_addr.s_addr);
            if (ip == INADDR_LOOPBACK || !lan_private(ip)) continue;
            unsigned bits = a->OnLinkPrefixLength;
            if (uu && (!bits || bits > 31)) continue; // No on-link peer can be identified.
            LanAdapter *entry = &out[n++];
            *entry = (LanAdapter){.ip = ip, .index = p->IfIndex, .uu = uu,
                                  .mask = bits && bits <= 32 ? UINT32_MAX << (32 - bits) : 0};
            // The cloud LAN is a tunnel and normally has no default gateway.
            entry->preference = (uint64_t)!uu << 34 | (uint64_t)!p->FirstGatewayAddress << 33 |
                                (uint64_t)(p->IfType != IF_TYPE_ETHERNET_CSMACD && p->IfType != IF_TYPE_IEEE80211) << 32 |
                                p->Ipv4Metric;
            swprintf(entry->label, 128, L"%.79ls   /   %u.%u.%u.%u",
                     p->FriendlyName ? p->FriendlyName : L"IPv4", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
        }
    }
    free(head);
    qsort(out, (size_t)n, sizeof *out, compare_adapter);
    return n;
}

// Do not turn a private invitation into a subnet broadcast or route it
// through an unrelated adapter with a matching address range.
int lan_on_link(const LanAdapter *a, uint32_t ip) {
    if (!a->mask || ip == INADDR_LOOPBACK || !lan_private(ip) || ((a->ip ^ ip) & a->mask)) return 0;
    return a->mask == UINT32_MAX - 1 || ((ip & ~a->mask) && (ip | a->mask) != UINT32_MAX);
}

int lan_uu_adapter(const LanAdapter *list, int n, const LanOptions *o) {
    for (int i = 0; i < n; ++i)
        if (list[i].uu && lan_on_link(list + i, o->ip) && (!o->host || o->ip == list[i].ip)) return i;
    return -1;
}
