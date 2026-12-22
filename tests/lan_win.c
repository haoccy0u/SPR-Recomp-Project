// CPU-only guest ABI fixture for lan_win_test.py. Each process is one local player.
#include "lan_internal_win.h"
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(v) do { if (!(v)) { fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #v); exit(1); } } while (0)
#define PTR(p) ((uint64_t)(uintptr_t)(p))
#define C(op, ...) lan_call(op, (uint64_t[8]){__VA_ARGS__})
static LanConfig config = {.intent = {.title = 17, .scene = 23}, .limit = 4, .version = 5};
static LanSecurity security = {.mode = 1, .length = 3, .bytes = {7, 0, 9}};
static LanParameter private_id = {{ {1, 2, 3} }, { {4, 5, 6} }};
static LanUser user;
static LanInfo found;
static int fd;
static LONG changes;

static void signal_event(uint64_t event) {
    CHECK(event == 99);
    InterlockedIncrement(&changes);
}

static unsigned __stdcall emit(void *arg) {
    Sleep(30);
    CHECK(C(S_EVENT_WRITE, (uintptr_t)arg, 9) == 0);
    return 0;
}

static void descriptor_tests(void) {
    CHECK(C(S_INIT, 0) == 0 && C(S_READY, 0) == 1);
    CHECK(C(S_SOCKET, 2, 1, 6) == -1 && C(S_ERRNO, 0) == 95);
    CHECK(C(S_SOCKET, 10, 2, 17) == -1 && C(S_ERRNO, 0) == 97);
    int e = (int)C(S_EVENT, 0, 4);
    CHECK(e > 0);
    uint64_t value = 0;
    CHECK(C(S_EVENT_READ, e, PTR(&value)) == -1 && C(S_ERRNO, 0) == 11);
    LanPoll p[2] = {{e, 1, 0}, {-1, 1, 0}};
    CHECK(C(S_POLL, PTR(p), 2, 0) == 0);
    HANDLE worker = (HANDLE)_beginthreadex(NULL, 0, emit, (void *)(uintptr_t)e, 0, NULL);
    CHECK(worker && C(S_POLL, PTR(p), 2, 1000) == 1 && p[0].revents == 1 && !p[1].revents);
    CHECK(WaitForSingleObject(worker, 1000) == WAIT_OBJECT_0);
    CloseHandle(worker);
    LanTime tv = {.microseconds = 5000};
    uint64_t mask = UINT64_C(1) << e;
    CHECK(C(S_SELECT, e + 1, PTR(&mask), 0, 0, PTR(&tv)) == 1);
    CHECK(mask == (UINT64_C(1) << e));
    CHECK(!C(S_EVENT_READ, e, PTR(&value)) && value == 9);
    CHECK(C(S_SELECT, e + 1, PTR(&mask), 0, 0, PTR(&tv)) == 0 && mask == 0);
    CHECK(!C(S_CLOSE, e) && C(S_POLL, PTR(p), 2, 0) == 1 && p[0].revents == 32);
    CHECK(C(S_CLOSE, e) == -1 && C(S_ERRNO, 0) == 9);
    CHECK(C(S_SELECT, 65, 0, 0, 0, 0) == -1);
    CHECK(C(S_POLL, PTR(p), UINT64_MAX, 0) == -1);
    e = (int)C(S_EVENT, 2, 5);
    CHECK(!C(S_EVENT_READ, e, PTR(&value)) && value == 1);
    CHECK(!C(S_EVENT_READ, e, PTR(&value)) && value == 1);
    CHECK(C(S_EVENT_READ, e, PTR(&value)) < 0 && !C(S_CLOSE, e));

    fd = (int)C(S_SOCKET, 2, 2, 17);
    CHECK(fd >= 0);
    LanSockAddr addr = {.size = 16, .family = 2, .port = htons(41234)};
    CHECK(!C(S_BIND, fd, PTR(&addr), sizeof addr));
    e = (int)C(S_SOCKET, 2, 2, 0);
    CHECK(C(S_BIND, e, PTR(&addr), 16) == -1 && C(S_ERRNO, 0) == 98 && !C(S_CLOSE, e));
    CHECK(C(S_RECV, fd, PTR(&value), 8, 0x80) == -1 && C(S_ERRNO, 0) == 11);
    CHECK(!C(S_SET_OPT, fd, 0xffff, 0x1006, PTR(&tv), sizeof tv));
    CHECK(C(S_RECV, fd, PTR(&value), 8, 0) == -1 && C(S_ERRNO, 0) == 11);
    CHECK(C(S_SEND_TO, fd, PTR(&value), LAN_DATA_MAX + 1, 0, PTR(&addr), 16) == -1 && C(S_ERRNO, 0) == 90);
}

static void open_room(int hidden) {
    CHECK(!C(L_OPEN_AP, 0));
    uint8_t ad[] = {1, 9, 0, 255};
    CHECK(C(L_ADVERTISE, PTR(ad), LAN_AD_MAX + 1) == LAN_RESULT(10));
    CHECK(!C(L_ADVERTISE, PTR(ad), sizeof ad));
    if (hidden) CHECK(!C(L_CREATE_PRIVATE, PTR(&config), PTR(&security), PTR(&private_id), PTR(&user), 0, 0));
    else CHECK(!C(L_CREATE, PTR(&config), PTR(&security), PTR(&user)));
    CHECK(C(L_STATE, 0) == LAN_CREATED);
    int count = -1;
    CHECK(!C(L_SCAN, PTR(&found), PTR(&count), 1, 0, 0) && !count);
}

static void scan(int mode) {
    if (C(L_STATE, 0) == LAN_READY) CHECK(!C(L_OPEN_STATION, 0));
    int count = -1;
    LanFilter f = {.id.intent = config.intent, .type = 2, .flags = 0x25};
    if (mode == 3) f.id.intent.scene++;
    if (mode == 4) f.id.intent.title++;
    int r = (int)C(mode == 2 ? L_SCAN_PRIVATE : L_SCAN, PTR(&found), PTR(&count), 1, PTR(&f), 0);
    CHECK(!r && count == (mode == 1 || mode == 2));
    if (count) CHECK(found.ad_size == 4 && found.ad[1] == 9 && found.ad[3] == 255);
}

static void join(int test) {
    LanSecurity sec = security;
    if (test == 1) sec.bytes[2]++;
    int version = config.version + (test == 2) - (test == 3);
    int result = test == 6
        ? (int)C(L_CONNECT_PRIVATE, PTR(&config), PTR(&sec), PTR(&private_id), PTR(&user), version, 0)
        : (int)C(L_CONNECT, PTR(&found), PTR(&sec), PTR(&user), version, 0);
    unsigned want[] = {0, 20, 114, 113, 67, 20, 0};
    CHECK((unsigned)result == (want[test] ? LAN_RESULT(want[test]) : 0));
    CHECK(C(L_STATE, 0) == (result ? LAN_STATION : LAN_CONNECTED));
}

static void members(int n, int me) {
    LanInfo view;
    uint32_t ip = 0, mask = 0;
    for (int i = 0; i < 180; i++) {
        CHECK(!C(L_INFO, PTR(&view)));
        if (view.count == n) break;
        Sleep(10);
    }
    CHECK(view.count == n && view.limit == 4 && view.nodes[me].connected);
    CHECK(!C(L_IP, PTR(&ip), PTR(&mask)) && ip == LAN_BASE + me && mask == LAN_MASK);
    CHECK(view.nodes[me].ip == ip && !strcmp(view.nodes[me].name, user.name));
    CHECK(!C(N_CONFIG, PTR(&ip), PTR(&mask), 0, 0, 0) && ntohl(ip) == LAN_BASE + me && ntohl(mask) == LAN_MASK);
    CHECK(InterlockedCompareExchange(&changes, 0, 0) > 0);
}

static void send_packet(int to, int tag) {
    uint8_t data[512];
    memset(data, tag, sizeof data);
    uint32_t dest = to == 255 ? LAN_BASE | ~LAN_MASK : LAN_BASE + to;
    if (to == -1) dest = 0xcb007101;
    LanSockAddr addr = {.size = 16, .family = 2, .address = htonl(dest), .port = htons(41234)};
    int r = (int)C(S_SEND_TO, fd, PTR(data), sizeof data, 0, PTR(&addr), 16);
    CHECK(r == (to == -1 ? -1 : 512));
}

static void receive_packet(int from, int tag) {
    LanPoll p = {fd, 1, 0};
    if (from == -1) { CHECK(C(S_POLL, PTR(&p), 1, 80) == 0); return; }
    CHECK(C(S_POLL, PTR(&p), 1, 1500) == 1 && p.revents == 1);
    uint8_t data[512];
    LanSockAddr remote;
    uint32_t size = 4;
    CHECK(C(S_RECV_FROM, fd, PTR(data), 16, 2, PTR(&remote), PTR(&size)) == 16 && size == 16);
    CHECK(C(S_RECV_FROM, fd, PTR(data), sizeof data, 0, PTR(&remote), PTR(&size)) == 512);
    CHECK(size == 16 && remote.family == 2 && ntohs(remote.port) == 41234 && ntohl(remote.address) == LAN_BASE + from);
    for (unsigned i = 0; i < sizeof data; i++) CHECK(data[i] == (uint8_t)tag);
}

static void check_host(int members_expected) {
    int state = (int)C(L_STATE, 0);
    CHECK(lan_check_begin() && !lan_check_begin());
    LanReach result = {0};
    int r;
    while (!(r = lan_check_poll(&result))) Sleep(10);
    CHECK(r == (members_expected < 0 ? -1 : 1));
    if (r == 1) {
        CHECK(result.players == members_expected && result.limit == (members_expected ? 4 : 0));
        CHECK(result.ms < 2000);
    }
    CHECK(C(L_STATE, 0) == state);
}

static void adapter_tests(void) {
    CHECK(lan_is_uu(L"UU Lanplay Wintun Tunnel"));
    CHECK(lan_is_uu(L"UU P2P LAN Play Wintun Tunnel #3"));
    CHECK(!lan_is_uu(NULL) && !lan_is_uu(L"UU Lanplay Wintun Tunnel extra"));
    CHECK(!lan_is_uu(L"Netease UU TAP-Win32 Adapter V9.21") && !lan_is_uu(L"Other Wintun Tunnel"));
    LanAdapter net[] = {{.ip = 0xac130113, .mask = 0xffffff00, .index = 4},
                        {.ip = 0xac130107, .mask = 0xffffff00, .index = 15, .uu = 1}};
    LanOptions o = {.ip = 0xac130113, .uu = 1};
    CHECK(lan_uu_adapter(net, 1, &o) < 0 && lan_uu_adapter(net, 2, &o) == 1);
    o.host = 1;
    CHECK(lan_uu_adapter(net, 2, &o) < 0);
    o.ip = net[1].ip;
    CHECK(lan_uu_adapter(net, 2, &o) == 1);
    CHECK(!lan_on_link(net+1, 0xac130107 + 256) && !lan_on_link(net+1, 0xac130100));
    CHECK(!lan_on_link(net+1, 0xac1301ff) && !lan_on_link(net+1, 0x7f000001));
}

static void invite_tests(const LanOptions *host) {
    LanOptions guest;
    wchar_t id[LAN_ROOM_ID_MAX], message[LAN_MESSAGE_MAX], two[LAN_MESSAGE_MAX];
    CHECK(lan_room_id(L"  01357 ", id) && !wcscmp(id, L"UU01357"));
    CHECK(lan_room_id(L"Join uu01357 in UU", id) && !wcscmp(id, L"UU01357"));
    CHECK(lan_room_id(L"AI01234", id) && !wcscmp(id, L"AI01234"));
    CHECK(lan_room_id(L"Room: aI01234 (AI01234)", id) && !wcscmp(id, L"AI01234"));
    CHECK(lan_room_id(L"加入房间【zX000000000001】", id) && !wcscmp(id, L"ZX000000000001"));
    CHECK(!lan_room_id(L"AI01357 and UU01357", id) && !id[0]);
    CHECK(!lan_room_id(L"XAI01357", id) && !lan_room_id(L"AI01357x", id));
    CHECK(!lan_room_id(L"AI0135", id) && !lan_room_id(L"AI1234567890123", id));
    CHECK(!lan_room_id(L"A01357", id) && !lan_room_id(L"AI-01357", id));
    CHECK(!lan_room_id(L"UU123", id) && !lan_room_id(L"UU12345 and UU54321", id));
    CHECK(!lan_read_message(L"UU12345", &guest, id));
    CHECK(!lan_read_message(L"AI01234", &guest, id));
    for (int i = 0; i < 2; ++i) {
        lan_share_message(host, L"AI01234", i, message);
        CHECK(lan_read_message(message, &guest, id) && guest.uu == host->uu);
        CHECK(!wcscmp(id, host->uu ? L"AI01234" : L""));
        CHECK(guest.ip == host->ip && guest.port == host->port && !memcmp(guest.key, host->key, 16));
        lan_share_message(host, L"UU01357", i, message);
        CHECK(lan_read_message(message, &guest, id) && guest.uu == host->uu);
        CHECK(!wcscmp(id, host->uu ? L"UU01357" : L""));
        CHECK(guest.ip == host->ip && guest.port == host->port && !memcmp(guest.key, host->key, 16));
        swprintf(two, LAN_MESSAGE_MAX, L"Join with %ls.\r\n", message);
        CHECK(lan_read_message(two, &guest, id) && guest.ip == host->ip && guest.uu == host->uu);
        swprintf(two, LAN_MESSAGE_MAX, L"%ls.invalid", message);
        CHECK(!lan_read_message(two, &guest, id));
        swprintf(two, LAN_MESSAGE_MAX, L"%ls\n%ls", message, message);
        CHECK(!lan_read_message(two, &guest, id));
        message[wcslen(message) - 1] = 0;
        CHECK(!lan_read_message(message, &guest, id));
    }
    lan_share_message(host, L"", 0, message);
    CHECK(lan_read_message(message, &guest, id) && guest.uu == host->uu && !id[0]);
}

int main(int argc, char **argv) {
    CHECK(argc == 4);
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *key = getenv("LAN_TEST_INVITE");
    LanOptions o;
    adapter_tests();
    CHECK(!lan_parse(&o, argv[1], "203.0.113.1", NULL, key));
    CHECK(!lan_parse(&o, argv[1], "0.0.0.0", NULL, key));
    CHECK(!lan_parse(&o, argv[1], "192.168.1.1", "65536", key));
    CHECK(!lan_parse(&o, argv[1], "192.168.1.1", "33", key));
    CHECK(!lan_parse(&o, argv[1], "192.168.1.1", NULL, "00"));
    CHECK(!lan_parse(&o, "bad", "10.0.0.1", NULL, key));
    CHECK(lan_parse(&o, argv[1], "172.16.0.1", NULL, key));
    char text[80];
    lan_format_invitation(&o, text);
    LanOptions parsed;
    CHECK(lan_invitation(&parsed, text) && !parsed.host && parsed.ip == o.ip && parsed.port == o.port &&
          !memcmp(parsed.key, o.key, sizeof o.key));
    CHECK(!lan_invitation(&parsed, "SPR2-127.0.0.1-0-abcd"));
    CHECK(!lan_invitation(&parsed, NULL));
    char padded[128];
    snprintf(padded, sizeof padded, " \t%s\n", text);
    CHECK(lan_invitation(&parsed, padded));
    snprintf(padded, sizeof padded, "%s extra", text);
    CHECK(!lan_invitation(&parsed, padded));
    invite_tests(&o);
    o.uu = 1;
    invite_tests(&o);
    lan_format_invitation(&o, text);
    CHECK(!strncmp(text, "SPRU1-", 6) && lan_invitation(&parsed, text) && parsed.uu &&
          !parsed.host && parsed.ip == o.ip && !memcmp(parsed.key, o.key, sizeof o.key));
    o.ip = INADDR_LOOPBACK;
    lan_format_invitation(&o, text);
    CHECK(!lan_invitation(&parsed, text));
    CHECK(lan_parse(&o, argv[1], "127.0.0.1", argv[2], key));
    if (getenv("LAN_FIXTURE_UU")) {
        LanAdapter adapters[LAN_ADAPTER_MAX];
        int n = lan_adapters(adapters, LAN_ADAPTER_MAX);
        CHECK(n && adapters[0].uu);
        o.ip = adapters[0].ip; // The other fixtures run on this same PC.
        o.uu = 1;
    }
    o.signal = signal_event;
    CHECK(lan_configure(&o));
    snprintf(user.name, sizeof user.name, "%s", argv[3]);
    CHECK(!C(N_SUBMIT, 0) && !C(N_AVAILABLE, 0));
    CHECK(!C(N_MODE, 1) && !C(N_SUBMIT, 0) && C(N_AVAILABLE, 0));
    CHECK(!C(N_CANCEL, 0) && !C(N_AVAILABLE, 0) && !C(N_MODE, 0));
    descriptor_tests();
    CHECK(!C(L_INIT, 0) && !C(L_ATTACH, 99));
    puts("ok");
    char line[96], cmd[32];
    while (fgets(line, sizeof line, stdin)) {
        int a = 0, b = 0;
        CHECK(sscanf(line, "%31s%d%d", cmd, &a, &b) >= 1);
        if (!strcmp(cmd, "check")) check_host(a);
        else if (!strcmp(cmd, "create")) open_room(a);
        else if (!strcmp(cmd, "scan")) scan(a);
        else if (!strcmp(cmd, "join")) join(a);
        else if (!strcmp(cmd, "members")) members(a, b);
        else if (!strcmp(cmd, "policy")) CHECK(!C(L_POLICY, a));
        else if (!strcmp(cmd, "send")) send_packet(a, b);
        else if (!strcmp(cmd, "receive")) receive_packet(a, b);
        else if (!strcmp(cmd, "kick")) CHECK(!C(L_REJECT, LAN_BASE + a));
        else if (!strcmp(cmd, "leave")) CHECK(!C(L_DISCONNECT, 0));
        else if (!strcmp(cmd, "close")) CHECK(!C(L_DESTROY, 0) && !C(L_CLOSE_AP, 0));
        else if (!strcmp(cmd, "reset")) {
            CHECK(!C(L_FINALIZE, 0) && C(L_STATE, 0) == LAN_NONE);
            CHECK(!C(L_INIT, 0) && !C(L_ATTACH, 99));
        } else if (!strcmp(cmd, "reason")) {
            for (int i = 0; i < 1100 && C(L_STATE, 0) == LAN_CONNECTED; i++) Sleep(10);
            CHECK(C(L_STATE, 0) == LAN_STATION && C(L_REASON, 0) == a);
        } else if (!strcmp(cmd, "exit")) break;
        else CHECK(0);
        puts("ok");
    }
    CHECK(!C(S_CLOSE, fd));
    CHECK(!C(L_FINALIZE, 0) && C(L_STATE, 0) == LAN_NONE);
    lan_shutdown();
    lan_shutdown();
    return 0;
}
