// Optional Raiders local wireless over a single, explicitly selected IPv4 LAN.
// Public to the host overrides and CPU-only tests. No guest or renderer dependencies.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define LAN_PORT 38943
#define LAN_MASK UINT32_C(0xffffff00)
#define LAN_BASE UINT32_C(0xc0a88901)
#define LAN_MAX_PLAYERS 4
#define LAN_AD_MAX 384
#define LAN_RESULT(desc) (((desc) << 9) | 203u)

enum { LAN_NONE, LAN_READY, LAN_AP, LAN_CREATED, LAN_STATION, LAN_CONNECTED, LAN_ERROR };
enum { LAN_ACCEPT, LAN_REFUSE, LAN_DENY_LIST, LAN_ALLOW_LIST };

typedef struct {
    int host, trace, uu;
    uint32_t ip;  // host byte order
    uint16_t port;
    uint8_t key[16];
    void (*signal)(uint64_t);
    void (*log)(const char *);
} LanOptions;

// Service layouts used by the guest. LDN IPs are host-order integers.
// The IPv4 socket API uses network byte order for addresses and ports.
typedef struct { uint8_t b[6]; } LanMac;
typedef struct { uint8_t b[16]; } LanId;
typedef struct { uint64_t title; uint16_t pad, scene; uint32_t reserved; } LanIntent;
typedef struct { LanIntent intent; LanId session; } LanNetworkId;
typedef struct { uint8_t len; char text[33]; } LanSsid;
typedef struct { uint32_t ip; LanMac mac; uint16_t reserved; } LanAddress;
typedef struct { uint16_t mode, length; uint8_t bytes[64]; } LanSecurity;
typedef struct { LanId data, session; } LanParameter;
typedef struct { char name[33]; uint8_t reserved[15]; } LanUser;
typedef struct {
    LanIntent intent;
    int16_t channel;
    uint8_t limit, reserved;
    int16_t version;
    uint8_t tail[10];
} LanConfig;
typedef struct {
    LanNetworkId id;
    uint32_t type;
    LanMac mac;
    LanSsid ssid;
    uint8_t reserved[16];
    uint32_t flags;
} LanFilter;
typedef struct {
    uint32_t ip;
    LanMac mac;
    uint8_t id, connected;
    char name[33];
    uint8_t reserved;
    int16_t version;
    uint8_t tail[16];
} LanNode;
typedef struct {
    LanNetworkId id;
    LanMac bssid;
    LanSsid ssid;
    int16_t channel;
    uint8_t strength, type, common_reserved[4];
    LanId parameter;
    uint16_t security;
    uint8_t policy, action, reserved[2], limit, count;
    LanNode nodes[8];
    uint16_t padding, ad_size;
    uint8_t ad[LAN_AD_MAX], tail[140];
    uint64_t auth_id;
} LanInfo;
_Static_assert(sizeof(LanConfig) == 0x20 && sizeof(LanFilter) == 0x60, "LDN request ABI");
_Static_assert(sizeof(LanNode) == 0x40 && sizeof(LanInfo) == 0x480, "LDN network ABI");
_Static_assert(offsetof(LanInfo, nodes) == 0x68 && offsetof(LanInfo, ad) == 0x26c, "LDN field offsets");

typedef struct { uint8_t size, family; uint16_t port; uint32_t address; uint8_t pad[8]; } LanSockAddr;
typedef struct { int32_t fd; uint16_t events, revents; } LanPoll;
typedef struct { int64_t seconds, microseconds; } LanTime;

enum LanOp {
    L_INIT, L_FINALIZE, L_PROTOCOL, L_STATE, L_ATTACH, L_REASON, L_IP, L_INFO, L_PARAM,
    L_OPEN_AP, L_CREATE, L_CREATE_PRIVATE, L_DESTROY, L_CLOSE_AP, L_ADVERTISE,
    L_OPEN_STATION, L_SCAN, L_SCAN_PRIVATE, L_CONNECT, L_CONNECT_PRIVATE, L_DISCONNECT,
    L_CLOSE_STATION, L_POLICY, L_ALLOW, L_REJECT,
    N_MODE, N_SUBMIT, N_CANCEL, N_AVAILABLE, N_CONFIG, N_PROXY,
    S_INIT, S_READY, S_SOCKET, S_BIND, S_SET_OPT, S_SEND_TO, S_RECV_FROM, S_RECV, S_POLL,
    S_SELECT, S_EVENT, S_EVENT_READ, S_EVENT_WRITE, S_SHUTDOWN, S_CLOSE, S_ERRNO, S_LOOKUP,
    LAN_OP_COUNT
};

// --lan registers the services at boot but defers the endpoint until a menu action.
int lan_parse(LanOptions *o, const char *role, const char *ip, const char *port, const char *key);
int lan_invitation(LanOptions *o, const char *text);
void lan_format_invitation(const LanOptions *o, char text[80]);
void lan_use_menu(void);
void lan_menu_init(int chinese, const LanOptions *callbacks);
void lan_allow_setup(const LanOptions *callbacks);
int lan_release_idle(void);
int lan_members(int *players, int *limit);
int lan_configure(const LanOptions *o);
void lan_shutdown(void);
int64_t lan_call(enum LanOp op, const uint64_t args[8]);
void lan_install(void);
