// The LAN tab is available only on an interactive --lan launch.
// Use the game's language. If no Chinese system font is available, use English.
#include <stdio.h>
#include "lan_menu.h"
#include "ui/lan_page.h"
#include "ui/option_rows.h"

namespace {
enum Text {
    TITLE, NETWORK, AUTOMATIC, LOCAL, CLOUD, COPY, PASTE, HOST, GUEST, LEAVE, CHECK, DISCONNECT, IN_TEAM,
    NETWORK_HELP, LOCKED_HELP, COPY_HELP, PASTE_HELP, CHECK_HELP, PARTY_HELP, DISCONNECT_HELP, ACTIVE_HELP,
    WORKING, CHECKING, SHARE, READY, STOPPED, INVALID, CLIPBOARD, NO_UU, NO_LAN, WRONG, OPEN, TIMEOUT, BUSY, FAILED, COUNT
};
struct Label { const char *en, *zh; };
constexpr Label labels[] = {
    {"LAN", "联机"}, {"Network", "网络"}, {"Auto", "自动"}, {"Local network", "局域网"}, {"UU cloud LAN", "UU 云联机"},
    {"Copy invite", "复制邀请"}, {"Paste invite", "粘贴邀请"}, {"Host", "房主"}, {"Guest", "队员"},
    {"Leave first", "请先离队"}, {"Check host", "检测房主"}, {"Disconnect", "断开"}, {"In party", "已组队"},
    {"Auto prefers a connected UU network. For remote play, join the same room in UU first.",
     "优先使用 UU 云联机。\n请先在 UU 加入同一个房间。"},
    {"Disconnect before switching networks.", "如需切换网络，请先断开。"},
    {"Send the invitation privately to friends. At the ship radio, choose Local Play and press Y to recruit.",
     "把邀请私发给好友。\n在通讯机选本地联机，按 Y 招募。"},
    {"Copy the host's invitation from chat, then paste it here. This also checks the connection.",
     "先复制好友发来的游戏邀请。\n粘贴后会自动检测连接。"},
    {"Check again without taking a slot. At the radio, press X to refresh and A to join.",
     "检测不会占用队伍名额。\n到通讯机按 X 刷新，按 A 加入。"},
    {"After the host chooses a stage, hold A to get ready.", "等房主选好关卡，长按 A 准备。"},
    {"End this connection to switch roles or invitations.", "断开后可以换房或切换身份。"},
    {"Leave the party in the game before disconnecting.", "请先在游戏里长按减号离队，再断开连接。"},
    {"Working...", "处理中..."}, {"Checking host...", "正在检测房主..."},
    {"Invite copied.", "邀请已复制。"},
    {"Host check passed.", "已检测到房主。"},
    {"Disconnected.", "已断开。"},
    {"Copy a complete game invite, then paste again.", "请先复制一条完整的游戏邀请，再粘贴。"},
    {"Could not copy. Please try again.", "复制失败，请重试。"},
    {"Join the host's UU room and try again.", "请确认双方已在 UU 进入同一个房间，再重试。"},
    {"No matching LAN. Check Wi-Fi or Ethernet.", "未找到匹配的局域网，请检查网络连接。"},
    {"Network mismatch. Reconnect using Auto.", "网络不匹配，请使用自动模式重试。"},
    {"Cannot open the connection. Check the network and UDP port 38943.",
     "连接失败，请检查网络和 UDP 端口 38943。"},
    {"No reply. Check the host and try again.", "房主未响应，请检查连接后重试。"},
    {"The radio is busy. Try again in a moment.", "通讯机正在连接，请稍后重试。"},
    {"Cannot start networking. Please try again.", "网络初始化失败，请重试。"}
};
static_assert(sizeof labels / sizeof *labels == COUNT);

bool zh;
const char *t(Text id) { return zh ? labels[id].zh : labels[id].en; }

const char *status(const LanMenuView &s) {
    if (s.pending == LM_PASTE || s.pending == LM_RETRY) return t(CHECKING);
    if (s.pending) return t(WORKING);
    switch (s.result) {
    case LM_COPIED: return t(SHARE);
    case LM_REACHABLE: return t(READY);
    case LM_STOPPED: return t(STOPPED);
    case LM_BAD_INVITE: return t(INVALID);
    case LM_CLIPBOARD: return t(CLIPBOARD);
    case LM_NO_UU: return t(NO_UU);
    case LM_NO_LOCAL: return t(NO_LAN);
    case LM_WRONG_NETWORK: return t(WRONG);
    case LM_OPEN_FAILED: return t(OPEN);
    case LM_TIMEOUT: return t(TIMEOUT);
    case LM_IN_USE: return t(BUSY);
    case LM_FAILED: return t(FAILED);
    default: return nullptr;
    }
}
} // namespace

void lan_page_font(ImFontGlyphRangesBuilder &ranges) {
    for (const Label &label : labels) ranges.AddText(label.zh);
}

const char *lan_page_title() {
    zh = lan_menu_chinese() && ImGui::GetFont()->FindGlyphNoFallback(0x8054);
    return t(TITLE);
}

void lan_page(float scale, bool focus_page) {
    LanMenuView s;
    lan_menu_read(&s);
    const bool guest = s.role == LM_GUEST, host = s.role == LM_HOST;
    static int previous, players, limit;
    static double changed;
    const double now = ImGui::GetTime();
    // Skip the locked network row on re-entry. Never move from Paste straight to Disconnect.
    if (previous != s.role || (focus_page && s.role))
        opt_focus_key(guest ? "##lan_check" : host ? "##lan_copy" : "##lan_network");
    if (previous != s.role) {
        previous = s.role;
        changed = now;
        players = limit = 0;
    }
    // Keep the last known membership during brief contention on the network thread.
    if (s.players >= 0) {
        players = s.players;
        limit = s.limit;
    }
    opt_begin("##lan", scale);
    char label[64];
    const char *network = t(s.network == LM_AUTO ? AUTOMATIC : s.network == LM_UU ? CLOUD : LOCAL);
    if (s.address && !s.role) {
        snprintf(label, sizeof label, "LAN %u.%u.%u.%u", s.address >> 24, (s.address >> 16) & 255,
                 (s.address >> 8) & 255, s.address & 255);
        network = label;
    }
    int step = opt_action("##lan_network", t(NETWORK), t(s.role ? LOCKED_HELP : NETWORK_HELP), network, !s.role,
                          s.role != LM_OFFLINE);
    if (step && !s.role && !s.pending) lan_menu_request(step < 0 ? LM_PREV : LM_NEXT);

    const char *role = t(guest ? GUEST : HOST);
    if (players) {
        snprintf(label, sizeof label, "%s   %d / %d", role, players, limit);
        role = label;
    } else if (guest && !s.pending && s.result == LM_REACHABLE && s.age_ms <= 10000) {
        snprintf(label, sizeof label, "%d ms", s.ms);
        role = label;
    }
    if (!guest) {
        if (opt_action("##lan_copy", t(COPY), t(COPY_HELP), role) == 2 && !s.pending) lan_menu_request(LM_COPY);
    } else {
        if (opt_action("##lan_check", t(players ? IN_TEAM : CHECK), t(players ? PARTY_HELP : CHECK_HELP), role) == 2
            && !players && !s.pending) lan_menu_request(LM_RETRY);
    }
    if (!s.role) {
        if (opt_action("##lan_paste", t(PASTE), t(PASTE_HELP), t(GUEST)) == 2 && !s.pending)
            lan_menu_request(LM_PASTE);
    } else {
        // The row under the mouse has just changed from Paste to Disconnect.
        if (opt_action("##lan_stop", t(DISCONNECT), t(players ? ACTIVE_HELP : DISCONNECT_HELP),
                       players ? t(LEAVE) : "", false, players > 0) == 2 && !s.pending &&
            now - changed >= ImGui::GetIO().MouseDoubleClickTime)
            lan_menu_request(LM_DISCONNECT);
    }

    const char *note = status(s);
    const bool error = !s.pending && s.result >= LM_BAD_INVITE;
    if (!s.pending) {
        bool brief = s.result == LM_COPIED || s.result == LM_STOPPED || s.result == LM_IN_USE;
        if (players && s.result != LM_COPIED && s.result != LM_CLIPBOARD) note = nullptr;
        if (brief && s.age_ms > 3000) note = nullptr;
        if (s.result == LM_REACHABLE && s.age_ms > 10000) note = nullptr;
    }
    if (note) {
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(error ? opt_warn() : opt_accent(), "%s", note);
        ImGui::PopTextWrapPos();
    }
    opt_end();
}
