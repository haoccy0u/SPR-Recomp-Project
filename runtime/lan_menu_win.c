// The render thread publishes one action and reads a small status snapshot.
// Clipboard owners, adapter enumeration, binding and reachability can all block.
// Run them off the present path, even when the player immediately closes the menu.
#include "lan_internal_win.h"
#include "lan_menu.h"
#include <process.h>
#include <stdio.h>
#include <string.h>

static SRWLOCK state_lock = SRWLOCK_INIT, work_lock = SRWLOCK_INIT;
static volatile LONG enabled, closing;
static int chinese;
static LanMenuView state;
static ULONGLONG completed;
static LanOptions callbacks, host_session;  // Only a host needs to copy its invitation again.

void lan_menu_init(int zh, const LanOptions *services) {
    chinese = zh;
    callbacks = *services;
    lan_allow_setup(services);
    InterlockedExchange(&enabled, 1);
}

int lan_menu_enabled(void) { return InterlockedCompareExchange(&enabled, 0, 0) != 0; }
int lan_menu_chinese(void) { return lan_menu_enabled() && chinese; }

void lan_menu_read(LanMenuView *v) {
    AcquireSRWLockShared(&state_lock);
    *v = state;
    v->age_ms = GetTickCount64() - completed;
    ReleaseSRWLockShared(&state_lock);
    if (v->role && !lan_members(&v->players, &v->limit)) v->players = -1;
}

static int stopping(void) { return InterlockedCompareExchange(&closing, 0, 0) != 0; }

// Automatic prefers an active UU tunnel. Manual choices never fall back
// to a different adapter. Multiple physical LANs share one selector row.
static int select_network(LanMenuView *v, int step) {
    LanAdapter list[LAN_ADAPTER_MAX];
    uint32_t choices[LAN_ADAPTER_MAX + 3] = {0};
    int n = lan_adapters(list, LAN_ADAPTER_MAX), count = 2, pos = v->network;
    for (int i = 0; i < n; ++i) {
        if (list[i].uu) continue;
        if (v->address == list[i].ip) pos = count;
        choices[count++] = list[i].ip;
    }
    if (count == 2) ++count;
    pos = (pos + step + count) % count;
    v->network = pos < 2 ? pos : LM_LOCAL;
    v->address = pos >= 2 && count > 3 ? choices[pos] : 0;
    return LM_IDLE;
}

static int open_endpoint(LanOptions *o) {
    o->log = callbacks.log;
    o->signal = callbacks.signal;
    o->trace = callbacks.trace;
    if (stopping() || !lan_configure(o)) return 0;
    if (o->log) o->log(o->host ? "host invitation ready" : "guest invitation configured");
    return 1;
}

static int copy_code(const LanOptions *o) {
    char code[80] = {0};
    wchar_t message[80] = {0};
    lan_format_invitation(o, code);
    for (size_t i = 0; i < sizeof code && code[i]; ++i) message[i] = (wchar_t)(unsigned char)code[i];
    int ok = message[0] && !stopping() && lan_clipboard_write(message);
    SecureZeroMemory(message, sizeof message);
    SecureZeroMemory(code, sizeof code);
    return ok;
}

static int copy_invite(LanMenuView *v) {
    LanAdapter list[LAN_ADAPTER_MAX];
    int n = lan_adapters(list, LAN_ADAPTER_MAX);
    if (v->role == LM_HOST) {
        for (int i = 0; i < n; ++i)
            if (list[i].ip == host_session.ip && list[i].uu == host_session.uu)
                return copy_code(&host_session) ? LM_COPIED : LM_CLIPBOARD;
        return LM_WRONG_NETWORK;
    }
    int at = -1;
    for (int i = 0; i < n; ++i) {
        if (v->network != LM_AUTO && list[i].uu != (v->network == LM_UU)) continue;
        if (v->address && list[i].ip != v->address) continue;
        at = i;
        break;
    }
    if (at < 0) return v->network == LM_UU ? LM_NO_UU : LM_NO_LOCAL;
    LanOptions o = {.host = 1, .ip = list[at].ip, .port = LAN_PORT, .uu = list[at].uu};
    int result = LM_OPEN_FAILED;
    if (lan_random(o.key, sizeof o.key) && open_endpoint(&o)) {
        int copied = copy_code(&o);
        if (copied || !lan_release_idle()) {
            v->role = LM_HOST;
            v->network = o.uu ? LM_UU : LM_LOCAL;
            host_session = o;
        }
        result = copied ? LM_COPIED : LM_CLIPBOARD;
    }
    SecureZeroMemory(&o, sizeof o);
    return result;
}

static int check_host(LanMenuView *v) {
    LanReach r;
    v->ms = 0;
    if (!lan_check_begin()) return LM_IN_USE;
    int result = -1;
    while (!stopping() && !(result = lan_check_poll(&r))) Sleep(25);
    if (stopping() || result < 0) return LM_TIMEOUT;
    v->ms = (int)r.ms;
    return LM_REACHABLE;
}

static int use_invite(LanMenuView *v, LanOptions *o) {
    if (v->network != LM_AUTO && (v->network == LM_UU) != o->uu) return LM_WRONG_NETWORK;
    LanAdapter list[LAN_ADAPTER_MAX];
    int n = lan_adapters(list, LAN_ADAPTER_MAX);
    if (o->uu) {
        if (lan_uu_adapter(list, n, o) < 0) return LM_NO_UU;
    } else {
        int found = 0;
        for (int i = 0; i < n; ++i)
            if (!list[i].uu && (!v->address || v->address == list[i].ip) && lan_on_link(list + i, o->ip)) found = 1;
        if (!found) return LM_NO_LOCAL;
    }
    if (!open_endpoint(o)) return LM_OPEN_FAILED;
    v->role = LM_GUEST;
    v->network = o->uu ? LM_UU : LM_LOCAL;
    return check_host(v);
}

static int paste_invite(LanMenuView *v) {
    wchar_t message[LAN_MESSAGE_MAX];
    LanOptions o = {0};
    int valid = lan_clipboard_read(message) && lan_read_message(message, &o);
    SecureZeroMemory(message, sizeof message);
    int result = valid ? use_invite(v, &o) : LM_BAD_INVITE;
    SecureZeroMemory(&o, sizeof o);
    return result;
}

static int run_action(LanMenuView *v) {
    switch (v->pending) {
    case LM_PREV: case LM_NEXT:
        if (!v->role) return select_network(v, v->pending == LM_NEXT ? 1 : -1);
        break;
    case LM_COPY:
        if (v->role != LM_GUEST) return copy_invite(v);
        break;
    case LM_PASTE:
        if (!v->role) return paste_invite(v);
        break;
    case LM_RETRY:
        if (v->role == LM_GUEST) return check_host(v);
        break;
    case LM_DISCONNECT:
        if (v->role && lan_release_idle()) {
            SecureZeroMemory(&host_session, sizeof host_session);
            *v = (LanMenuView){0};
            return LM_STOPPED;
        }
        break;
    }
    return LM_IN_USE;
}

static unsigned __stdcall worker(void *unused) {
    (void)unused;
    AcquireSRWLockExclusive(&work_lock);
    if (!stopping()) {
        AcquireSRWLockShared(&state_lock);
        LanMenuView next = state;
        ReleaseSRWLockShared(&state_lock);
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data)) next.result = LM_FAILED;
        else {
            next.result = run_action(&next);
            WSACleanup();
        }
        next.pending = 0;
        AcquireSRWLockExclusive(&state_lock);
        completed = GetTickCount64();
        state = next;
        ReleaseSRWLockExclusive(&state_lock);
    }
    ReleaseSRWLockExclusive(&work_lock);
    return 0;
}

int lan_menu_request(enum LanMenuAction action) {
    if (!lan_menu_enabled() || stopping() || action < LM_PREV || action > LM_DISCONNECT) return 0;
    AcquireSRWLockExclusive(&state_lock);
    int available = !state.pending;
    if (available) state.pending = action;
    ReleaseSRWLockExclusive(&state_lock);
    if (!available) return 0;
    HANDLE thread = (HANDLE)_beginthreadex(NULL, 0, worker, NULL, 0, NULL);
    if (thread) {
        CloseHandle(thread);
        return 1;
    }
    AcquireSRWLockExclusive(&state_lock);
    state.pending = 0;
    state.result = LM_FAILED;
    completed = GetTickCount64();
    ReleaseSRWLockExclusive(&state_lock);
    return 0;
}

void lan_menu_shutdown(void) {
    InterlockedExchange(&closing, 1);
    AcquireSRWLockExclusive(&work_lock);
    SecureZeroMemory(&host_session, sizeof host_session);
    lan_shutdown();
    ReleaseSRWLockExclusive(&work_lock);
}
