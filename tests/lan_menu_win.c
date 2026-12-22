// Interactive menu fixture. Only a loopback peer and a private clipboard are visible.
#include "lan_internal_win.h"
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define CHECK(v) do { if (!(v)) { fprintf(stderr, "menu check failed at %s:%d: %s\n", __FILE__, __LINE__, #v); exit(1); } } while (0)
#define PTR(p) ((uint64_t)(uintptr_t)(p))
#define C(op, ...) lan_call(op, (uint64_t[8]){__VA_ARGS__})

static uint16_t fixture_port;
static int enumerate_calls, reads, writes, fail_copy;
static HANDLE entered, proceed;
static wchar_t clipboard[LAN_MESSAGE_MAX];

static int fixture_adapters(LanAdapter *out, int capacity) {
    CHECK(capacity > 0);
    ++enumerate_calls;
    out[0] = (LanAdapter){.ip = INADDR_LOOPBACK, .mask = 0xff000000};
    return 1;
}
static int fixture_on_link(const LanAdapter *a, uint32_t ip) {
    return a->ip == INADDR_LOOPBACK && ip == a->ip;
}
int lan_clipboard_write(const wchar_t *message) {
    ++writes;
    if (fail_copy) return 0;
    CHECK(wcslen(message) < LAN_MESSAGE_MAX);
    wcscpy(clipboard, message);
    return 1;
}
int lan_clipboard_read(wchar_t message[LAN_MESSAGE_MAX]) {
    ++reads;
    if (entered) {
        SetEvent(entered);
        CHECK(WaitForSingleObject(proceed, 5000) == WAIT_OBJECT_0);
    }
    wcscpy(message, clipboard);
    return *message != 0;
}

// Override the menu's adapter policy and default port only in this translation
// unit. The actual room and wire code still run against real loopback sockets.
#undef LAN_PORT
#define LAN_PORT fixture_port
#define lan_adapters fixture_adapters
#define lan_on_link fixture_on_link
#include "../runtime/lan_menu_win.c"

static LanMenuView view(void) {
    LanMenuView v;
    lan_menu_read(&v);
    return v;
}

static LanMenuView finished(int role, int result) {
    for (int i = 0; i < 2500; ++i) {
        LanMenuView v = view();
        if (!v.pending && v.players >= 0) {
            CHECK(v.role == role && v.result == result);
            return v;
        }
        Sleep(2);
    }
    CHECK(0);
    return (LanMenuView){0};
}
static LanMenuView act(enum LanMenuAction a, int role, int result) {
    CHECK(lan_menu_request(a));
    return finished(role, result);
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    fixture_port = (uint16_t)atoi(argv[1]);
    CHECK(fixture_port >= 1024 && fixture_port != atoi(argv[2]));
    CHECK(!lan_menu_enabled() && !lan_menu_request(LM_COPY));
    lan_menu_init(1, &(LanOptions){0});
    CHECK(lan_menu_chinese() && view().role == LM_OFFLINE && view().network == LM_AUTO);
    CHECK(!C(L_INIT, 0) && !C(L_OPEN_STATION, 0));
    int count = -1;
    LanInfo found;
    CHECK(!C(L_SCAN, PTR(&found), PTR(&count), 1, 0, 0) && count == 0);
    CHECK(!reads && !writes && !enumerate_calls && !lan_wire_id());
    act(LM_PASTE, LM_OFFLINE, LM_BAD_INVITE);
    wcscpy(clipboard, L"no invitation");
    entered = CreateEventW(NULL, TRUE, FALSE, NULL);
    proceed = CreateEventW(NULL, TRUE, FALSE, NULL);
    CHECK(entered && proceed && lan_menu_request(LM_PASTE));
    CHECK(WaitForSingleObject(entered, 5000) == WAIT_OBJECT_0);
    CHECK(view().pending == LM_PASTE && !lan_menu_request(LM_COPY) && !lan_menu_request(LM_PASTE));
    SetEvent(proceed);
    finished(LM_OFFLINE, LM_BAD_INVITE);
    CloseHandle(proceed);
    CloseHandle(entered);
    entered = NULL;
    CHECK(reads == 2 && !writes && !enumerate_calls && !lan_wire_id());
    CHECK(act(LM_NEXT, LM_OFFLINE, LM_IDLE).network == LM_UU);
    act(LM_COPY, LM_OFFLINE, LM_NO_UU);
    LanOptions peer;
    char code[80];
    CHECK(lan_parse(&peer, "host", "127.0.0.1", argv[2], getenv("LAN_TEST_INVITE")));
    lan_format_invitation(&peer, code);
    swprintf(clipboard, LAN_MESSAGE_MAX, L"Game invite: %hs.", code);
    act(LM_PASTE, LM_OFFLINE, LM_WRONG_NETWORK);
    CHECK(act(LM_PREV, LM_OFFLINE, LM_IDLE).network == LM_AUTO);
    CHECK(act(LM_PASTE, LM_GUEST, LM_REACHABLE).network == LM_LOCAL);
    CHECK(lan_wire_id() && C(L_STATE, 0) == LAN_STATION);
    act(LM_RETRY, LM_GUEST, LM_REACHABLE);
    act(LM_DISCONNECT, LM_OFFLINE, LM_STOPPED);
    CHECK(!lan_wire_id() && C(L_STATE, 0) == LAN_STATION);
    CHECK(!C(L_CLOSE_STATION, 0));
    fail_copy = 1;
    act(LM_COPY, LM_OFFLINE, LM_CLIPBOARD);
    CHECK(!lan_wire_id() && writes == 1);
    fail_copy = 0;
    act(LM_COPY, LM_HOST, LM_COPIED);
    CHECK(lan_wire_id() && !wcsncmp(clipboard, L"SPR1-", 5));
    wchar_t saved[LAN_MESSAGE_MAX];
    wcscpy(saved, clipboard);
    CHECK(!C(L_FINALIZE, 0) && !C(L_INIT, 0) && !C(L_OPEN_AP, 0));
    LanConfig config = {.intent = {.title = 17, .scene = 23}, .limit = 4, .version = 5};
    LanSecurity security = {.mode = 1, .length = 3, .bytes = {7, 0, 9}};
    LanUser user = {.name = "fixture"};
    CHECK(!C(L_CREATE, PTR(&config), PTR(&security), PTR(&user)));
    LanMenuView v = act(LM_DISCONNECT, LM_HOST, LM_IN_USE);
    CHECK(v.players == 1 && v.limit == 4 && C(L_STATE, 0) == LAN_CREATED);
    clipboard[0] = 0;
    act(LM_COPY, LM_HOST, LM_COPIED);
    CHECK(!wcscmp(clipboard, saved));
    CHECK(!C(L_DESTROY, 0) && !C(L_CLOSE_AP, 0));
    CHECK(act(LM_DISCONNECT, LM_OFFLINE, LM_STOPPED).network == LM_AUTO);
    CHECK(!lan_wire_id() && C(L_STATE, 0) == LAN_READY);
    act(LM_COPY, LM_HOST, LM_COPIED);
    CHECK(wcscmp(clipboard, saved));
    CHECK(!C(L_FINALIZE, 0));
    lan_menu_shutdown();
    CHECK(!lan_wire_id() && !lan_menu_request(LM_COPY));
    puts("PASS offline start, clipboard errors, duplicate actions, peer check, role swap, protected party and re-invite");
    return 0;
}
