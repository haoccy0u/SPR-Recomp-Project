// Windows pre-game launcher. The host can share one message for both rooms.
// Invitations never go in settings or command lines. Only explicit Copy and
// Paste actions access the clipboard.
#include "lan_internal_win.h"
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define TXT(en, zh) (ui->chinese ? L##zh : L##en)
#define INK RGB(19, 43, 53)
#define MUTED RGB(77, 100, 112)
#define TEAL RGB(0, 111, 100)
#define PINE RGB(0, 78, 73)
#define MINT RGB(228, 247, 241)
#define LINE RGB(208, 222, 226)
#define PAPER RGB(255, 255, 255)
#define PALE RGB(241, 246, 248)
#define AMBER RGB(141, 77, 0)
#define SAND RGB(255, 245, 222)
#define RED RGB(166, 52, 46)
#define ROSE RGB(255, 239, 236)
enum { HOST = 100, GUEST, LOCAL, CLOUD, REFRESH, INVITATION, PASTE, ROOM_ID, SHARE, CHECK_LINK,
       ADAPTER, COPY_ID, HEAD, SUMMARY, DETAIL, NOTE, TIP, FIELD, SHARE_LABEL, SHARE_HINT, FOOT };
enum { WIDTH = 678, HEIGHT = 526, WATCH = 1, POLL = 2 };
enum { QUIET, READY, WAITING, ERROR_STATE };
typedef struct {
    LanOptions *result, host, guest_options;
    int (*start)(LanOptions *);
    LanAdapter list[LAN_ADAPTER_MAX];
    int count, chinese, guest, cloud, done, ready, checking, checked, copied, tone, changing, error;
    uint32_t selected;
    LanReach reply;
    wchar_t room[LAN_ROOM_ID_MAX];
    unsigned dpi;
    HWND window, edit, room_edit;
    HFONT title, bold, body, small;
    HBRUSH card;
    WNDPROC original_edit;
} Dialog;

static int px(Dialog *ui, int n) { return MulDiv(n, ui->dpi, 96); }
static HWND item(Dialog *ui, int id) { return GetDlgItem(ui->window, id); }
static void visible(Dialog *ui, int id, int show) { ShowWindow(item(ui, id), show ? SW_SHOWNOACTIVATE : SW_HIDE); }
static void enable(Dialog *ui, int id, int ok) { EnableWindow(item(ui, id), ok); }

static HFONT font(Dialog *ui, int size, int weight) {
    return CreateFontW(-px(ui, size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                       TXT("Segoe UI", "Microsoft YaHei UI"));
}

static HWND add(Dialog *ui, const wchar_t *type, const wchar_t *text, DWORD style, int id,
                int x, int y, int w, int h, HFONT f) {
    HWND ctrl = CreateWindowExW(0, type, text, WS_VISIBLE | WS_CHILD | style, px(ui, x), px(ui, y),
                                px(ui, w), px(ui, h), ui->window, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(ctrl, WM_SETFONT, (WPARAM)f, FALSE);
    return ctrl;
}

static void label(Dialog *ui, int id, const wchar_t *caption, int x, int y, int w, HFONT f) {
    add(ui, L"STATIC", caption, SS_NOPREFIX | SS_CENTERIMAGE | SS_ENDELLIPSIS, id, x, y, w, 26, f);
}

static void button(Dialog *ui, int id, const wchar_t *caption, int x, int y, int w, int h) {
    add(ui, L"BUTTON", caption, BS_OWNERDRAW | WS_TABSTOP, id, x, y, w, h, ui->bold);
}

static RECT box(Dialog *ui, int x, int y, int w, int h) {
    return (RECT){px(ui, x), px(ui, y), px(ui, x + w), px(ui, y + h)};
}

static void rounded(Dialog *ui, HDC dc, RECT r, int radius, COLORREF fill, COLORREF edge) {
    HGDIOBJ a = SelectObject(dc, GetStockObject(DC_BRUSH)), b = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, edge);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, px(ui, radius * 2), px(ui, radius * 2));
    SelectObject(dc, b);
    SelectObject(dc, a);
}

static void stroke(Dialog *ui, HDC dc, int x, int y, int x1, int y1, int size, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, px(ui, size), color);
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, px(ui, x), px(ui, y), NULL);
    LineTo(dc, px(ui, x1), px(ui, y1));
    SelectObject(dc, old);
    DeleteObject(pen);
}

static COLORREF ink(const Dialog *ui) {
    return ui->tone == ERROR_STATE ? RED : ui->tone == WAITING ? AMBER : ui->tone == READY ? PINE : INK;
}
static COLORREF tint(const Dialog *ui) {
    return ui->tone == ERROR_STATE ? ROSE : ui->tone == WAITING ? SAND : ui->tone == READY ? MINT : PALE;
}

static void paint(Dialog *ui, HDC dc) {
    RECT client;
    GetClientRect(ui->window, &client);
    FillRect(dc, &client, GetStockObject(WHITE_BRUSH));
    rounded(ui, dc, box(ui, 30, 20, 40, 40), 11, PINE, PINE);
    stroke(ui, dc, 41, 44, 50, 33, 2, PAPER);
    stroke(ui, dc, 50, 33, 59, 44, 2, PAPER);
    stroke(ui, dc, 41, 44, 59, 44, 2, PAPER);
    rounded(ui, dc, box(ui, 37, 40, 9, 9), 5, PAPER, PAPER);
    rounded(ui, dc, box(ui, 55, 40, 9, 9), 5, PAPER, PAPER);
    rounded(ui, dc, box(ui, 45, 28, 11, 11), 6, RGB(147, 245, 185), PINE);
    if (ui->guest) {
        rounded(ui, dc, box(ui, 148, 146, 348, 40), 8, PAPER, GetFocus() == ui->edit ? TEAL : LINE);
    } else if (ui->cloud) {
        rounded(ui, dc, box(ui, 148, 312, 190, 40), 8, PAPER, GetFocus() == ui->room_edit ? TEAL : LINE);
    }
    COLORREF color = ink(ui), bg = tint(ui);
    rounded(ui, dc, box(ui, 30, 201, 618, 92), 12, bg, bg);
    rounded(ui, dc, box(ui, 49, 232, 30, 30), 16, color, color);
    if (ui->tone == READY) {
        stroke(ui, dc, 57, 247, 62, 252, 2, PAPER);
        stroke(ui, dc, 62, 252, 71, 242, 2, PAPER);
    } else if (ui->tone == WAITING) {
        stroke(ui, dc, 64, 239, 64, 247, 2, PAPER);
        stroke(ui, dc, 64, 247, 70, 251, 2, PAPER);
    } else if (ui->tone == QUIET) {
        rounded(ui, dc, box(ui, 62, 239, 4, 4), 2, PAPER, PAPER);
        stroke(ui, dc, 64, 246, 64, 254, 2, PAPER);
    } else {
        stroke(ui, dc, 64, 240, 64, 249, 2, PAPER);
        rounded(ui, dc, box(ui, 62, 252, 4, 4), 2, PAPER, PAPER);
    }
    stroke(ui, dc, 30, 446, 648, 446, 1, LINE);
}

static void draw_button(Dialog *ui, const DRAWITEMSTRUCT *d) {
    int id = (int)d->CtlID;
    int role = id == HOST || id == GUEST;
    int active = role ? id == (ui->guest ? GUEST : HOST) : id == (ui->cloud ? CLOUD : LOCAL);
    int off = !!(d->itemState & ODS_DISABLED);
    int solid = id == IDOK || (role && active);
    int plain = id == REFRESH || id == IDCANCEL;
    int inside = id == CHECK_LINK || id == ADAPTER;
    COLORREF bg = solid ? (role ? INK : TEAL) : active ? MINT : role ? PALE : PAPER;
    COLORREF fg = solid ? PAPER : role || id == IDCANCEL ? INK : TEAL;
    COLORREF edge = active && !solid ? TEAL : plain || solid || role ? bg : LINE;
    if (off) { bg = edge = RGB(234, 239, 241); fg = RGB(119, 135, 143); }
    else if (d->itemState & ODS_SELECTED) { bg = edge = solid ? PINE : MINT; }
    HDC dc = d->hDC;
    RECT rect = d->rcItem;
    FillRect(dc, &rect, inside ? ui->card : GetStockObject(WHITE_BRUSH));
    rounded(ui, dc, rect, 9, bg, edge);
    wchar_t text[100];
    GetWindowTextW(d->hwndItem, text, 100);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    HGDIOBJ old = SelectObject(dc, ui->bold);
    DrawTextW(dc, text, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT)) {
        InflateRect(&rect, -px(ui, 4), -px(ui, 4));
        DrawFocusRect(dc, &rect);
    }
}

static void note(Dialog *ui, const wchar_t *text, int error) {
    ui->error = error;
    SetWindowTextW(item(ui, NOTE), text);
    InvalidateRect(item(ui, NOTE), NULL, FALSE);
}

static void summary(Dialog *ui, int tone, const wchar_t *title, const wchar_t *detail) {
    if (!ui->card || tone != ui->tone) {
        ui->tone = tone;
        if (ui->card) DeleteObject(ui->card);
        ui->card = CreateSolidBrush(tint(ui));
    }
    SetWindowTextW(item(ui, SUMMARY), title);
    SetWindowTextW(item(ui, DETAIL), detail);
    InvalidateRect(ui->window, NULL, FALSE);
}

static void refresh(Dialog *ui);
static void stop_check(Dialog *ui) {
    if (!ui->checking) return;
    KillTimer(ui->window, POLL);
    lan_shutdown();
    ui->checking = 0;
}

// A role switch, changed message or new network must invalidate any old success.
static void reset_check(Dialog *ui) {
    stop_check(ui);
    ui->checked = 0;
}

static int read_field(HWND control, wchar_t input[LAN_MESSAGE_MAX]) {
    int n = GetWindowTextW(control, input, LAN_MESSAGE_MAX);
    return n > 0 && wcsspn(input, L" \r\n\t") != (size_t)n;
}

static int current_adapter(Dialog *ui, int *choices) {
    int best = -1;
    *choices = 0;
    for (int i = 0; i < ui->count; ++i) {
        if (ui->list[i].uu != ui->cloud) continue;
        if (best == -1 || ui->list[i].ip == ui->selected) best = i;
        ++*choices;
    }
    return best;
}

static void host_state(Dialog *ui) {
    int choices;
    int at = current_adapter(ui, &choices);
    uint32_t ip = at < 0 ? 0 : ui->list[at].ip;
    if (ip != ui->host.ip || ui->host.uu != ui->cloud) {
        ui->copied = 0;
        ui->host.uu = ui->cloud;
        ui->host.ip = 0;
        if (ip && lan_random(ui->host.key, sizeof ui->host.key)) ui->host.ip = ip;
    }
    wchar_t input[LAN_MESSAGE_MAX];
    int has_id = ui->cloud && read_field(ui->room_edit, input);
    int bad_id = has_id && !lan_room_id(input, ui->room);
    SecureZeroMemory(input, sizeof input);
    ui->ready = ui->host.ip && !bad_id;
    visible(ui, ADAPTER, choices > 1);
    visible(ui, ROOM_ID, ui->cloud);
    visible(ui, SHARE_HINT, ui->cloud);
    enable(ui, SHARE, ui->ready);
    SetWindowTextW(item(ui, SHARE), ui->copied ? TXT("Copied", "已复制") : TXT("Copy invite", "复制邀请"));
    SetWindowTextW(item(ui, SHARE_LABEL), ui->cloud ? TXT("UU room ID", "UU 房间号") :
                   TXT("Private game invite", "游戏邀请"));
    SetWindowTextW(item(ui, IDOK), ui->copied ? TXT("Start game", "启动游戏") : TXT("Copy & start game", "复制邀请并启动"));
    if (at < 0) {
        if (ui->cloud) summary(ui, WAITING, TXT("Waiting for UU", "等待 UU 分配地址"),
                              TXT("Open Cloud LAN in UU and enter a room.", "先打开 UU 加速器的「云联机」，进入通用联机房。"));
        else summary(ui, WAITING, TXT("Waiting for a LAN", "等待连接局域网"),
                     TXT("Connect to Wi-Fi or Ethernet.", "请连接 Wi-Fi 或插入网线，等待分配内网地址。"));
    } else if (!ui->host.ip) {
        summary(ui, ERROR_STATE, TXT("Cannot create the invite", "无法生成邀请"),
                TXT("Please reopen the launcher.", "请重新打开联机窗口。"));
    } else {
        summary(ui, READY, ui->cloud ? TXT("UU adapter ready", "UU 云联机网卡已就绪") : TXT("LAN adapter ready", "局域网网卡已就绪"),
                ui->list[at].label);
    }
    if (bad_id) note(ui, TXT("Enter two letters and 5–12 digits, or leave it blank.",
                             "请填两位英文字母和 5–12 位数字，例如 AI12345。也可以留空。"), 1);
    else if (!ui->host.ip) note(ui, TXT("This window checks for your connection automatically.",
                                        "连接后会自动识别，无需重新打开窗口。"), 0);
    else if (ui->copied) note(ui, TXT("Send the invite privately, then start so friends can test the link.",
                                      "邀请已复制。私发给好友后启动游戏，好友就能检测连接。"), 0);
    else if (ui->cloud && ui->room[0]) {
        wchar_t hint[128];
        swprintf(hint, 128, TXT("The invite will include room %ls. Check the prefix.",
                                "邀请将附上房间号 %ls。请核对开头的两个字母。"), ui->room);
        note(ui, hint, 0);
    } else if (ui->cloud) note(ui, TXT("Paste the room ID or share message from UU. Leave blank to invite separately.",
                                      "可粘贴 UU 房间号或分享消息。留空时，请在 UU 里另发房间邀请。"), 0);
    else note(ui, TXT("Share the invite with friends on the same Wi-Fi or Ethernet network.",
                      "把游戏邀请私发给同一局域网内的好友。请勿公开分享。"), 0);
}

static void guest_state(Dialog *ui) {
    wchar_t input[LAN_MESSAGE_MAX];
    int has = read_field(ui->edit, input);
    LanOptions *o = &ui->guest_options;
    SecureZeroMemory(o, sizeof *o);
    int valid = has && lan_read_message(input, o, ui->room);
    int only_id = has && !valid && lan_room_id(input, ui->room);
    SecureZeroMemory(input, sizeof input);
    int cloud = valid && o->uu;
    int route = cloud ? lan_uu_adapter(ui->list, ui->count, o) : -1;
    ui->ready = valid && (!cloud || route >= 0);
    visible(ui, ADAPTER, 0);
    visible(ui, ROOM_ID, 0);
    visible(ui, SHARE_HINT, 0);
    visible(ui, COPY_ID, cloud && ui->room[0]);
    visible(ui, CHECK_LINK, valid);
    enable(ui, CHECK_LINK, ui->ready && !ui->checking);
    SetWindowTextW(item(ui, CHECK_LINK), ui->checking ? TXT("Testing…", "正在检测…") :
                   ui->checked ? TXT("Test again", "重新检测") : TXT("Test host", "检测房主"));
    SetWindowTextW(item(ui, IDOK), TXT("Start game", "启动游戏"));
    wchar_t msg[128];
    if (cloud && ui->room[0]) swprintf(msg, 128, TXT("UU room  %ls", "UU 房间号  %ls"), ui->room);
    else wcscpy(msg, cloud ? TXT("UU cloud LAN", "UU 云联机") :
                valid ? TXT("Local network", "同一局域网") : TXT("How to join", "加入步骤"));
    SetWindowTextW(item(ui, SHARE_LABEL), msg);
    if (!valid) {
        if (!has) summary(ui, QUIET, TXT("Waiting for a game invite", "等待好友邀请"),
                          TXT("Paste the SPR code or the whole message.", "可以粘贴整条分享消息，系统会识别联机方式。"));
        else if (only_id) summary(ui, WAITING, TXT("This is the UU room ID", "这是 UU 房间号"),
                                  TXT("Join in UU first. Ask the host for the SPR invite.", "先用它在 UU 里加房，再向房主索取 SPR 游戏邀请。"));
        else summary(ui, ERROR_STATE, TXT("Cannot read this invitation", "未识别到有效邀请"),
                     TXT("Paste one complete SPR1 or SPRU1 invite.", "请粘贴一条完整的 SPR1 或 SPRU1 游戏邀请。"));
        note(ui, TXT("For remote play, join the same room in UU before starting.",
                     "远程组队时，两人需要先在 UU 加速器里进入同一个云联机房间。"), 0);
        return;
    }
    if (cloud && route < 0) {
        int up = 0;
        for (int i = 0; i < ui->count; ++i) up |= ui->list[i].uu;
        summary(ui, WAITING, up ? TXT("UU network does not match", "UU 网段与房主不匹配") :
                                TXT("Waiting for UU", "等待加入 UU 房间"),
                TXT("Check the UU room and try the latest invite.", "确认已进入同一 UU 房间，并使用房主最新的邀请。"));
    } else if (ui->checking) {
        summary(ui, QUIET, TXT("Checking the host…", "正在检测房主…"),
                TXT("Waiting up to two seconds for a reply.", "正在等待房主回复，最长约 2 秒。"));
    } else if (ui->checked > 0) {
        const LanReach *r = &ui->reply;
        if (r->ms) swprintf(msg, 128, TXT("Host reached  ·  %u ms", "房主已连通  ·  %u 毫秒"), r->ms);
        else wcscpy(msg, TXT("Host reached  ·  < 1 ms", "房主已连通  ·  小于 1 毫秒"));
        wchar_t detail[120];
        if (r->limit) swprintf(detail, 120, TXT("Game room  %u/%u players", "游戏房间已有 %u / %u 人"), r->players, r->limit);
        else wcscpy(detail, TXT("Host started. Waiting for the in-game room.", "房主已启动游戏，等待在船上的通讯机建房。"));
        summary(ui, READY, msg, detail);
    } else if (ui->checked < 0) {
        summary(ui, WAITING, TXT("No reply from the host", "暂未收到房主回复"),
                TXT("Check the host is running and retry.", "请确认房主已启动联机版，使用最新邀请重试。"));
    } else {
        swprintf(msg, 128, TXT("Host  %u.%u.%u.%u    ·    UDP %u", "房主  %u.%u.%u.%u    ·    UDP %u"),
                 o->ip >> 24, o->ip >> 16 & 255, o->ip >> 8 & 255, o->ip & 255, (unsigned)o->port);
        summary(ui, QUIET, cloud ? TXT("UU game invite recognized", "已识别 UU 游戏邀请") :
                                  TXT("LAN invite recognized", "已识别局域网邀请"), msg);
    }
    if (cloud && route < 0) note(ui, TXT("Enter the UU room in UU Booster. Detection here is automatic.",
                                        "请到 UU 加速器的「云联机」里加入房间。此窗口会自动检测。"), 0);
    else if (ui->checked < 0) note(ui, cloud ? TXT("Check both UU rooms and game firewall permissions.",
                                                 "确认双方已在同一个 UU 房间，并检查游戏的防火墙权限。") :
                                               TXT("Check the local network and game firewall permissions.",
                                                   "确认在同一局域网，并检查游戏的防火墙权限。"), 0);
    else if (ui->checked > 0 && ui->reply.limit && ui->reply.players == ui->reply.limit)
        note(ui, TXT("The room is full. Ask the host to free a slot.", "游戏房间已满，等好友腾出位置后再加入。"), 0);
    else if (ui->checked > 0)
        note(ui, cloud ? TXT("Keep UU running while you play. You can start now.",
                            "可以启动游戏了。游玩期间请保持 UU 云联机运行。") :
                         TXT("You can now start the game and meet your friend on the ship.",
                             "可以启动游戏了。到船上的通讯机与好友会合。"), 0);
    else note(ui, cloud ? TXT("Keep UU open. Test the link after the host starts the game.",
                              "保持 UU 运行。房主启动游戏后，就可以先检测连接。") :
                          TXT("You can test the link after the host starts the game.",
                              "房主启动游戏后，就可以先检测连接。"), 0);
}

static void refresh(Dialog *ui) {
    ui->changing = 1;
    ui->room[0] = 0;
    const int host_controls[] = {LOCAL, CLOUD, REFRESH, SHARE};
    for (int i = 0; i < 4; ++i) visible(ui, host_controls[i], !ui->guest);
    visible(ui, INVITATION, ui->guest);
    visible(ui, PASTE, ui->guest);
    visible(ui, CHECK_LINK, 0);
    visible(ui, COPY_ID, 0);
    SetWindowTextW(item(ui, FIELD), ui->guest ? TXT("Game invite", "好友邀请") : TXT("Connection", "连接方式"));
    SetWindowTextW(item(ui, TIP), ui->guest
        ? TXT("At the ship radio, select Local Play on the right. Press X to refresh, then A to join.",
              "到船上通讯机，选右侧「本地联机」，按 X 刷新、A 加入。")
        : TXT("At the ship radio, select Local Play on the right. Press Y to create a room.",
              "到船上通讯机，选右侧「本地联机」，按 Y 创建游戏房间。"));
    MoveWindow(item(ui, SHARE_LABEL), px(ui, 30), px(ui, 319), px(ui, ui->guest || !ui->cloud ? 462 : 115), px(ui, 26), FALSE);
    if (ui->guest) guest_state(ui);
    else host_state(ui);
    SetWindowTextW(item(ui, SHARE_HINT), TXT("Optional", "选填，可合并分享"));
    visible(ui, SHARE_HINT, !ui->guest && ui->cloud);
    // Keep the invite's key off screen even during a screen share.
    SetWindowTextW(item(ui, FOOT), TXT("Only share with trusted friends.", "邀请仅本次有效，请勿公开分享"));
    enable(ui, IDOK, ui->ready && !ui->checking);
    ui->changing = 0;
    RedrawWindow(ui->window, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static int networks(Dialog *ui, int initial) {
    LanAdapter fresh[LAN_ADAPTER_MAX] = {0};
    int count = lan_adapters(fresh, LAN_ADAPTER_MAX);
    if (!initial && count == ui->count && !memcmp(ui->list, fresh, count * sizeof *fresh)) return 0;
    reset_check(ui);
    memcpy(ui->list, fresh, count * sizeof *fresh);
    ui->count = count;
    if (initial) ui->cloud = count && fresh[0].uu;
    return 1;
}

static void choose_adapter(Dialog *ui) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (int i = 0; i < ui->count; ++i) {
        const LanAdapter *a = &ui->list[i];
        if (a->uu != ui->cloud) continue;
        AppendMenuW(menu, MF_STRING | (a->ip == ui->host.ip ? MF_CHECKED : 0), i + 1, a->label);
    }
    RECT pos;
    GetWindowRect(item(ui, ADAPTER), &pos);
    KillTimer(ui->window, WATCH);
    int choice = TrackPopupMenu(menu, TPM_RIGHTALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                pos.right, pos.bottom, 0, ui->window, NULL);
    DestroyMenu(menu);
    if (!ui->window) return;
    if (choice && choice <= ui->count) ui->selected = ui->list[choice - 1].ip;
    networks(ui, 0);
    refresh(ui);
    SetTimer(ui->window, WATCH, 2000, NULL);
}

static int copy_text(HWND window, const wchar_t *message) {
    size_t bytes = (wcslen(message) + 1) * sizeof(wchar_t);
    HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE, bytes);
    wchar_t *dst = block ? GlobalLock(block) : NULL;
    if (!dst) { if (block) GlobalFree(block); return 0; }
    memcpy(dst, message, bytes);
    GlobalUnlock(block);
    if (!OpenClipboard(window)) { GlobalFree(block); return 0; }
    int copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, block);
    if (copied) {
        UINT privacy = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
        if (privacy) {
            HGLOBAL flag = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
            if (flag && !SetClipboardData(privacy, flag)) GlobalFree(flag);
        }
    } else GlobalFree(block);
    CloseClipboard();
    return copied;
}

static void paste_text(Dialog *ui, HWND field) {
    wchar_t message[LAN_MESSAGE_MAX];
    int n = 0;
    if (OpenClipboard(ui->window)) {
        HANDLE data = GetClipboardData(CF_UNICODETEXT);
        const wchar_t *src = data ? GlobalLock(data) : NULL;
        if (src) {
            SIZE_T max = GlobalSize(data) / sizeof(wchar_t);
            while ((SIZE_T)n < max && n < LAN_MESSAGE_MAX - 1 && src[n]) {
                message[n] = src[n] == L'\n' || src[n] == L'\r' || src[n] == L'\t' ? L' ' : src[n];
                ++n;
            }
            if ((SIZE_T)n >= max || src[n]) n = 0;
            GlobalUnlock(data);
        }
        CloseClipboard();
    }
    message[n] = 0;
    if (n) {
        SetWindowTextW(field, message);
        if (field == ui->edit && ui->guest_options.port) SetFocus(item(ui, PASTE));
        else {
            SetFocus(field);
            SendMessageW(field, EM_SETSEL, 0, -1);
        }
    } else note(ui, TXT("Copy one invite first, then try pasting it again.", "请先复制一条完整的邀请，再点粘贴。"), 1);
    SecureZeroMemory(message, sizeof message);
}

static LRESULT CALLBACK edit_proc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    Dialog *ui = (Dialog *)GetWindowLongPtrW(GetParent(w), GWLP_USERDATA);
    if (msg == WM_PASTE) { paste_text(ui, w); return 0; }
    if (msg == WM_CHAR && a == 1) { SendMessageW(w, EM_SETSEL, 0, -1); return 0; }
    LRESULT r = CallWindowProcW(ui->original_edit, w, msg, a, b);
    if (msg != WM_PAINT && msg != WM_PRINTCLIENT) return r;
    if (GetFocus() != w && (!GetWindowTextLengthW(w) || w == ui->edit)) {
        HDC dc = msg == WM_PAINT ? GetDC(w) : (HDC)a;
        RECT rect;
        GetClientRect(w, &rect);
        FillRect(dc, &rect, GetStockObject(WHITE_BRUSH));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, MUTED);
        HGDIOBJ old = SelectObject(dc, ui->body);
        const wchar_t *tip = w == ui->room_edit ? TXT("e.g. AI12345", "例如 AI12345") :
                             TXT("Paste an invite or full message", "粘贴游戏邀请或整条分享消息");
        if (w == ui->edit && GetWindowTextLengthW(w)) {
            tip = !ui->guest_options.port ? TXT("Check the invite and paste again", "请检查邀请并重新粘贴") :
                  ui->guest_options.uu ? TXT("UU cloud LAN invite", "UU 云联机邀请已识别") :
                                         TXT("Local network invite", "局域网邀请已识别");
            SetTextColor(dc, ui->guest_options.port ? TEAL : RED);
        }
        DrawTextW(dc, tip, -1, &rect, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        SelectObject(dc, old);
        if (msg == WM_PAINT) ReleaseDC(w, dc);
    }
    return r;
}

static int share(Dialog *ui) {
    wchar_t msg[LAN_MESSAGE_MAX] = {0};
    lan_share_message(&ui->host, ui->room, ui->chinese, msg);
    ui->copied = msg[0] && copy_text(ui->window, msg);
    SecureZeroMemory(msg, sizeof msg);
    refresh(ui);
    if (!ui->copied) note(ui, TXT("Clipboard busy. Please copy the invite again.", "剪贴板正忙，请重新复制邀请。"), 1);
    return ui->copied;
}

static void check_link(Dialog *ui) {
    ui->checked = 0;
    if (!lan_configure(&ui->guest_options)) {
        note(ui, TXT("Cannot open the connection. Check your network and retry.",
                     "连接没有打开，请确认网卡和房间后重试。"), 1);
        return;
    }
    ui->checking = 1;
    if (!lan_check_begin() || !SetTimer(ui->window, POLL, 50, NULL)) {
        stop_check(ui);
        ui->checked = -1;
    }
    refresh(ui);
}

static void act(Dialog *ui, int id, int event) {
    if (ui->changing || !ui->window) return;
    if (id == INVITATION || id == ROOM_ID) {
        if (event == EN_CHANGE) {
            reset_check(ui);
            if (id == ROOM_ID) ui->copied = 0;
            refresh(ui);
        } else if (event == EN_KILLFOCUS || event == EN_SETFOCUS) {
            InvalidateRect(ui->window, NULL, FALSE);
            InvalidateRect(item(ui, id), NULL, TRUE);
        }
        return;
    }
    if (event != BN_CLICKED) return;
    if (id == IDCANCEL) { DestroyWindow(ui->window); return; }
    if (id == HOST || id == GUEST) {
        reset_check(ui);
        ui->guest = id == GUEST;
        refresh(ui);
        if (ui->guest) SetFocus(ui->edit);
    } else if (id == LOCAL || id == CLOUD) {
        ui->cloud = id == CLOUD;
        networks(ui, 0);
        refresh(ui);
    } else if (id == ADAPTER) choose_adapter(ui);
    else if (id == REFRESH) {
        networks(ui, 0);
        refresh(ui);
    } else if (id == PASTE) paste_text(ui, ui->edit);
    else if (id == COPY_ID && ui->guest && ui->room[0]) {
        if (copy_text(ui->window, ui->room))
            note(ui, TXT("Room ID copied. Paste it in UU Booster under Cloud LAN.", "房间号已复制，请到 UU 加速器的「云联机」中粘贴。"), 0);
        else note(ui, TXT("Clipboard busy. Please retry.", "剪贴板正忙，请重试。"), 1);
    } else if ((id == SHARE || id == IDOK || id == CHECK_LINK) && ui->ready && !ui->checking) {
        // Never launch with an invitation copied for an address that has changed.
        uint32_t previous = ui->host.ip;
        if (networks(ui, 0)) refresh(ui);
        if (!ui->ready) return;
        if (!ui->guest && previous != ui->host.ip) {
            note(ui, TXT("Address changed. Copy and send a new invite.", "网卡地址已变化，请重新复制邀请并发给好友。"), 1);
            return;
        }
        if (id == SHARE && !ui->guest) { share(ui); return; }
        if (id == CHECK_LINK && ui->guest) { check_link(ui); return; }
        if (id != IDOK) return;
        if (!ui->guest && !ui->copied && !share(ui)) return;
        LanOptions selected = ui->guest ? ui->guest_options : ui->host;
        if (!ui->start(&selected)) {
            SecureZeroMemory(&selected, sizeof selected);
            note(ui, ui->guest ? TXT("Cannot open the connection. Check the adapter and retry.",
                                      "连接失败，请检查网卡和 UU 房间后重试。") :
                                 TXT("Check the adapter and close any other host using UDP 38943.",
                                     "请检查网卡，并关闭占用 UDP 38943 的旧房主进程。"), 1);
            return;
        }
        *ui->result = selected;
        SecureZeroMemory(&selected, sizeof selected);
        ui->done = 1;
        DestroyWindow(ui->window);
    }
}

static void layout(Dialog *ui) {
    ui->changing = 1;
    ui->title = font(ui, 25, FW_BOLD);
    ui->bold = font(ui, 16, FW_SEMIBOLD);
    ui->body = font(ui, 15, FW_NORMAL);
    ui->small = font(ui, 14, FW_NORMAL);
    add(ui, L"STATIC", TXT("Play together", "好友联机"), SS_CENTERIMAGE, HEAD, 84, 18, 331, 44, ui->title);
    add(ui, L"STATIC", TXT("RAIDERS   /   2–4 players", "涂击队    /    2–4 人合作"), SS_CENTERIMAGE | SS_RIGHT,
        -1, 409, 25, 239, 30, ui->body);
    button(ui, HOST, TXT("Host a room", "我来建房"), 30, 80, 304, 44);
    button(ui, GUEST, TXT("Join a friend", "加入好友"), 344, 80, 304, 44);
    label(ui, FIELD, L"", 30, 153, 115, ui->bold);
    button(ui, LOCAL, TXT("Local network", "同一局域网"), 148, 146, 169, 40);
    button(ui, CLOUD, TXT("UU cloud LAN", "UU 云联机"), 327, 146, 169, 40);
    button(ui, REFRESH, TXT("Refresh", "刷新网卡"), 510, 146, 138, 40);
    ui->edit = add(ui, L"EDIT", L"", ES_PASSWORD | ES_AUTOHSCROLL | WS_TABSTOP, INVITATION,
                   159, 154, 326, 25, ui->body);
    button(ui, PASTE, TXT("Paste invite", "粘贴邀请"), 510, 146, 138, 40);
    label(ui, SUMMARY, L"", 94, 216, 395, ui->bold);
    label(ui, DETAIL, L"", 94, 249, 395, ui->small);
    button(ui, ADAPTER, TXT("Adapter", "切换网卡"), 498, 228, 130, 38);
    button(ui, CHECK_LINK, TXT("Test host", "检测房主"), 498, 228, 130, 38);
    label(ui, SHARE_LABEL, L"", 30, 319, 115, ui->bold);
    ui->room_edit = add(ui, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, ROOM_ID, 159, 320, 168, 25, ui->body);
    label(ui, SHARE_HINT, L"", 350, 319, 156, ui->small);
    button(ui, SHARE, TXT("Copy invite", "复制邀请"), 510, 312, 138, 40);
    button(ui, COPY_ID, TXT("Copy room ID", "复制房间号"), 510, 312, 138, 40);
    label(ui, NOTE, L"", 30, 359, 618, ui->body);
    label(ui, TIP, L"", 30, 398, 618, ui->body);
    label(ui, FOOT, L"", 30, 472, 284, ui->small);
    button(ui, IDCANCEL, TXT("Cancel", "取消"), 317, 463, 105, 44);
    button(ui, IDOK, TXT("Start game", "启动游戏"), 430, 463, 218, 44);
    SendMessageW(ui->edit, EM_SETPASSWORDCHAR, 0x2022, FALSE);
    SendMessageW(ui->edit, EM_LIMITTEXT, LAN_MESSAGE_MAX - 1, 0);
    SendMessageW(ui->room_edit, EM_LIMITTEXT, LAN_MESSAGE_MAX - 1, 0);
    ui->original_edit = (WNDPROC)SetWindowLongPtrW(ui->edit, GWLP_WNDPROC, (LONG_PTR)edit_proc);
    SetWindowLongPtrW(ui->room_edit, GWLP_WNDPROC, (LONG_PTR)edit_proc);
    networks(ui, 1);
    refresh(ui);
    SetTimer(ui->window, WATCH, 2000, NULL);
}

static LRESULT CALLBACK procedure(HWND w, UINT msg, WPARAM a, LPARAM b) {
    Dialog *ui = (Dialog *)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (msg == WM_CREATE) {
        ui = ((CREATESTRUCTW *)b)->lpCreateParams;
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)ui);
        ui->window = w;
        layout(ui);
        return 0;
    }
    if (ui) switch (msg) {
    case WM_COMMAND: act(ui, LOWORD(a), HIWORD(a)); return 0;
    case WM_TIMER:
        if (a == WATCH && !ui->checking && networks(ui, 0)) refresh(ui);
        if (a == POLL && ui->checking) {
            ui->checked = lan_check_poll(&ui->reply);
            if (ui->checked) { stop_check(ui); refresh(ui); }
        }
        return 0;
    case WM_DRAWITEM: draw_button(ui, (const DRAWITEMSTRUCT *)b); return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: paint(ui, (HDC)a); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        paint(ui, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
        int id = GetDlgCtrlID((HWND)b);
        int card = id == SUMMARY || id == DETAIL;
        SetBkColor((HDC)a, card ? tint(ui) : PAPER);
        COLORREF fg = id == NOTE && ui->error ? RED : id == SUMMARY ? ink(ui) :
                      id == HEAD || id == FIELD || id == SHARE_LABEL || id == TIP || msg == WM_CTLCOLOREDIT ? INK : MUTED;
        SetTextColor((HDC)a, fg);
        return (LRESULT)(card && ui->card ? ui->card : GetStockObject(WHITE_BRUSH));
    }
    case WM_DESTROY:
        KillTimer(w, WATCH);
        stop_check(ui);
        ui->window = NULL;
        return 0;
    }
    return DefWindowProcW(w, msg, a, b);
}

static void dispose(Dialog *ui) {
    if (ui->card) DeleteObject(ui->card);
    DeleteObject(ui->title);
    DeleteObject(ui->bold);
    DeleteObject(ui->body);
    DeleteObject(ui->small);
    SecureZeroMemory(ui, sizeof *ui);
}

int lan_dialog(LanOptions *o, int chinese, int (*start)(LanOptions *)) {
    Dialog state = {.chinese = chinese, .result = o, .start = start, .dpi = GetDpiForSystem(),
                    .host = {.host = 1, .port = LAN_PORT}}, *ui = &state;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) {
        MessageBoxW(NULL, TXT("Could not initialize networking.", "无法初始化网络。"), L"SPR Recomp", MB_ICONERROR);
        return 0;
    }
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {.lpfnWndProc = procedure, .hInstance = inst, .lpszClassName = L"SPRLocalPlay",
                    .hbrBackground = GetStockObject(WHITE_BRUSH), .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)),
                    .hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1))};
    RegisterClassW(&wc);
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT work, r;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    for (;;) {
        r = box(ui, 0, 0, WIDTH, HEIGHT);
        AdjustWindowRectExForDpi(&r, style, FALSE, 0, ui->dpi);
        if (ui->dpi <= 84 || (r.right - r.left <= work.right - work.left &&
                              r.bottom - r.top <= work.bottom - work.top)) break;
        ui->dpi -= 6;
    }
    int w = r.right - r.left, h = r.bottom - r.top;
    HWND wnd = CreateWindowExW(0, wc.lpszClassName, TXT("SPR Recomp  /  Play together", "SPR Recomp  /  好友联机"),
                               style, (work.left + work.right - w) / 2, (work.top + work.bottom - h) / 2,
                               w, h, NULL, NULL, inst, ui);
    if (wnd) {
        ShowWindow(wnd, SW_SHOW);
        SetFocus(item(ui, HOST));
        MSG msg;
        while (ui->window && GetMessageW(&msg, NULL, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
                int id = GetDlgCtrlID(GetFocus());
                act(ui, id == INVITATION || id == ROOM_ID ? IDOK : id, BN_CLICKED);
            } else if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                DestroyWindow(wnd);
            } else if (!IsDialogMessageW(wnd, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (ui->window) DestroyWindow(wnd);
    } else MessageBoxW(NULL, TXT("Could not open the launcher.", "无法打开联机窗口。"), L"SPR Recomp", MB_ICONERROR);
    int done = ui->done;
    dispose(ui);
    UnregisterClassW(wc.lpszClassName, inst);
    WSACleanup();
    return done;
}
