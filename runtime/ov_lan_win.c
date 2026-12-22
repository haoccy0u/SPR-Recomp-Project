// Opt-in Raiders overrides. The normal offline service table is unchanged.
// Register before ldr_load so the game's own LDN, socket and NIFM imports
// use the same local network, including event descriptors in subsdk0.
#include <stdlib.h>
#include <string.h>
#include "host.h"
#include "lan_menu.h"
#include "lan_win.h"
#include "ov.h"

static int trace;
static void report(const char *s) { rt_log("LAN: %s", s); }

static void invoke(Cpu *c, enum LanOp op, int blocking) {
    const char *name = trace ? hostfn_name(c->pc) : NULL;
    if (op == L_ATTACH) {
        uint64_t event = arg_x(c, 0);
        if (!event) { ret_x(c, LAN_RESULT(96)); return; }
        kern_bind_system_event(c, event, 1);
        ret_x(c, (uint64_t)lan_call(op, (uint64_t[8]){event}));
        return;
    }
    int away = blocking ? kern_core_away() : 0;
    int64_t r = lan_call(op, c->x);
    if (blocking) kern_core_back(&away);
    if (name && ((op < S_INIT && op != L_STATE && op != L_REASON && op != L_IP && op != L_INFO && op != L_ADVERTISE) ||
                 (r < 0 && op != S_RECV_FROM && op != S_RECV))) {
        static unsigned entries;
        if (__atomic_fetch_add(&entries, 1, __ATOMIC_RELAXED) < 180)
            rt_log("LAN: %s -> %lld", name, (long long)r);
    }
    ret_x(c, (uint64_t)r);
}

#define CALL(op) static void run_##op(Cpu *c) { invoke(c, op, 0); }
#define WAIT(op) static void run_##op(Cpu *c) { invoke(c, op, 1); }
WAIT(L_INIT) WAIT(L_FINALIZE) CALL(L_PROTOCOL) CALL(L_STATE) CALL(L_ATTACH) CALL(L_REASON)
CALL(L_IP) CALL(L_INFO) CALL(L_PARAM) CALL(L_OPEN_AP) CALL(L_CREATE) CALL(L_CREATE_PRIVATE)
CALL(L_DESTROY) CALL(L_CLOSE_AP) CALL(L_ADVERTISE) CALL(L_OPEN_STATION) WAIT(L_SCAN)
WAIT(L_SCAN_PRIVATE) WAIT(L_CONNECT) WAIT(L_CONNECT_PRIVATE) CALL(L_DISCONNECT)
CALL(L_CLOSE_STATION) CALL(L_POLICY) CALL(L_ALLOW) CALL(L_REJECT) CALL(N_MODE)
CALL(N_SUBMIT) CALL(N_CANCEL) CALL(N_AVAILABLE) CALL(N_CONFIG) CALL(N_PROXY)
CALL(S_INIT) CALL(S_READY) CALL(S_SOCKET) CALL(S_BIND) CALL(S_SET_OPT) CALL(S_SEND_TO)
WAIT(S_RECV_FROM) WAIT(S_RECV) WAIT(S_POLL) WAIT(S_SELECT) CALL(S_EVENT) WAIT(S_EVENT_READ)
WAIT(S_EVENT_WRITE) CALL(S_SHUTDOWN) CALL(S_CLOSE) CALL(S_ERRNO) CALL(S_LOOKUP)
#undef CALL
#undef WAIT
static void run_noop(Cpu *c) { ret_x(c, 0); }

// An offline user cannot register a Nintendo play history entry. Return the
// same registration-required result as ov_system.c without contacting Friends.
static void no_history(Cpu *c) { ret_x(c, 0x1907cu); }

#define LDN(name, op) {"_ZN2nn3ldn" name, run_##op}
#define NIFM(name, op) {"_ZN2nn4nifm" name, run_##op}
#define SOCK(name, op) {"_ZN2nn6socket" name, run_##op}
static const RtHostEntry imports[] = {
    {"_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyEb", no_history},
    {"_ZN2nn7friends14AddPlayHistoryERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameES6_", no_history},
    LDN("10InitializeEv", L_INIT),
    LDN("8FinalizeEv", L_FINALIZE),
    LDN("11SetProtocolENS0_8ProtocolE", L_PROTOCOL),
    LDN("8GetStateEv", L_STATE),
    LDN("22AttachStateChangeEventEPNS_2os15SystemEventTypeE", L_ATTACH),
    LDN("19GetDisconnectReasonEv", L_REASON),
    LDN("14GetIpv4AddressEPNS0_11Ipv4AddressEPNS0_10SubnetMaskE", L_IP),
    LDN("14GetNetworkInfoEPNS0_11NetworkInfoE", L_INFO),
    LDN("20GetSecurityParameterEPNS0_17SecurityParameterE", L_PARAM),
    LDN("15OpenAccessPointEv", L_OPEN_AP),
    LDN("13CreateNetworkERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_10UserConfigE", L_CREATE),
    LDN("20CreateNetworkPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiPKNS0_12AddressEntryE", L_CREATE_PRIVATE),
    LDN("14DestroyNetworkEv", L_DESTROY),
    LDN("16CloseAccessPointEv", L_CLOSE_AP),
    LDN("16SetAdvertiseDataEPKvm", L_ADVERTISE),
    LDN("11OpenStationEv", L_OPEN_STATION),
    LDN("4ScanEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi", L_SCAN),
    LDN("11ScanPrivateEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi", L_SCAN_PRIVATE),
    LDN("7ConnectERKNS0_11NetworkInfoERKNS0_14SecurityConfigERKNS0_10UserConfigEiNS0_13ConnectOptionE", L_CONNECT),
    LDN("14ConnectPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiNS0_13ConnectOptionE", L_CONNECT_PRIVATE),
    LDN("10DisconnectEv", L_DISCONNECT),
    LDN("12CloseStationEv", L_CLOSE_STATION),
    LDN("22SetStationAcceptPolicyENS0_12AcceptPolicyE", L_POLICY),
    LDN("20AddAcceptFilterEntryENS0_10MacAddressE", L_ALLOW),
    LDN("6RejectENS0_11Ipv4AddressE", L_REJECT),
    NIFM("10InitializeEv", noop),
    NIFM("19SetLocalNetworkModeEb", N_MODE),
    NIFM("27SubmitNetworkRequestAndWaitEv", N_SUBMIT),
    NIFM("20CancelNetworkRequestEv", N_CANCEL),
    NIFM("18IsNetworkAvailableEv", N_AVAILABLE),
    NIFM("22GetCurrentIpConfigInfoEP7in_addrS2_S2_S2_S2_", N_CONFIG),
    NIFM("22GetCurrentIpConfigInfoEPNS_6socket6InAddrES3_S3_S3_S3_", N_CONFIG),
    NIFM("22GetCurrentProxySettingEPNS0_12ProxySettingE", N_PROXY),
    SOCK("12SetAllocatorEPNS_14MemoryResourceE", noop),
    SOCK("8internal10InitializeEi", S_INIT),
    SOCK("13IsInitializedEv", S_READY),
    SOCK("6SocketEiii", S_SOCKET),
    SOCK("6SocketENS0_6FamilyENS0_4TypeENS0_8ProtocolE", S_SOCKET),
    SOCK("4BindEiPK8sockaddrj", S_BIND),
    SOCK("4BindEiPKNS0_8SockAddrEj", S_BIND),
    SOCK("10SetSockOptEiNS0_5LevelENS0_6OptionEPKvj", S_SET_OPT),
    SOCK("6SendToEiPKvmiPK8sockaddrj", S_SEND_TO),
    SOCK("6SendToEiPKvmNS0_7MsgFlagEPKNS0_8SockAddrEj", S_SEND_TO),
    SOCK("8RecvFromEiPvmiP8sockaddrPj", S_RECV_FROM),
    SOCK("8RecvFromEiPvmNS0_7MsgFlagEPNS0_8SockAddrEPj", S_RECV_FROM),
    SOCK("4RecvEiPvmNS0_7MsgFlagE", S_RECV),
    SOCK("4PollEP6pollfdmi", S_POLL),
    SOCK("6SelectEiPNS0_5FdSetES2_S2_PNS0_7TimeValE", S_SELECT),
    SOCK("7EventFdEmNS0_12EventFdFlagsE", S_EVENT),
    SOCK("11EventFdReadEiPm", S_EVENT_READ),
    SOCK("12EventFdWriteEim", S_EVENT_WRITE),
    SOCK("8ShutdownEii", S_SHUTDOWN),
    SOCK("5CloseEi", S_CLOSE),
    SOCK("12GetLastErrnoEv", S_ERRNO),
    SOCK("12GetLastErrorEv", S_ERRNO),
    SOCK("11GetAddrInfoEPKcS2_PK8addrinfoPPS3_", S_LOOKUP),
    SOCK("11GetAddrInfoEPKcS2_PKNS0_8AddrInfoEPPS3_", S_LOOKUP),
    SOCK("12FreeAddrInfoEP8addrinfo", noop),
    SOCK("12FreeAddrInfoEPNS0_8AddrInfoE", noop),
};

static void callbacks(LanOptions *o) {
    const char *debug = getenv("SPR_LAN_TRACE");
    trace = o->trace = debug && !strcmp(debug, "1");
    o->log = report;
    o->signal = kern_signal_system_event;
}

// Set up before the boot screen builds the first menu font atlas.
void lan_use_menu(void) {
    LanOptions o = {0};
    callbacks(&o);
    lan_menu_init(!strncmp(ov_language(), "zh", 2), &o);
}

void lan_install(void) {
    if (strcmp(rt_game_target, "raiders")) return;
    if (lan_menu_enabled()) {
        // An interactive launch never inherits a room from the environment.
        report("in-game menu ready, offline until an invitation is copied or pasted");
    } else {
        const char *role = getenv("SPR_LAN_ROLE");
        if (!role || !*role) return;
        LanOptions o;
        if (!lan_parse(&o, role, getenv("SPR_LAN_IP"), getenv("SPR_LAN_PORT"), getenv("SPR_LAN_KEY"))) {
            report("invalid invitation or LAN address, staying offline");
            return;
        }
        o.uu = getenv("SPR_LAN_UU") && !strcmp(getenv("SPR_LAN_UU"), "1");
        callbacks(&o);
        if (!lan_configure(&o)) rt_fatal("LAN: could not open the selected network endpoint before boot");
        memset(o.key, 0, sizeof o.key);
        rt_log("LAN: %s, UDP %u, %s", role, o.port, o.uu ? "UU cloud LAN" : "local wireless only");
    }
    for (size_t i = 0; i < sizeof imports / sizeof *imports; i++)
        hostfn_add_override(imports[i].name, imports[i].fn);
}
