// A process-local Windows launcher. An invitation is never written to disk,
// included in a command line or put in the clipboard without a Copy click.
#include "lan_internal_win.h"
#include <iphlpapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define TXT(en, zh) (ui->chinese ? L##zh : L##en)
#define TEAL RGB(0, 102, 93)
#define INK RGB(23, 43, 49)
#define MUTED RGB(68, 87, 95)
#define PAPER RGB(255, 255, 255)
enum { HOST = 100, GUEST, ADAPTER, INVITATION, ACTION, HEADING, HINT, STATUS };
enum { WIDTH = 636, HEIGHT = 444 };
typedef struct {
    LanOptions *result, host;
    HWND window, combo, edit, action, hint, status, primary, address;
    HFONT body, bold, title, mono;
    unsigned dpi;
    int chinese, guest, done, error, switching;
} Dialog;

static int px(Dialog *ui, int n) { return MulDiv(n, ui->dpi, 96); }

static HFONT font(Dialog *ui, int size, int weight, const wchar_t *family) {
    return CreateFontW(-px(ui, size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
}

static HWND add(Dialog *ui, const wchar_t *type, const wchar_t *caption, DWORD style,
                int id, int x, int y, int w, int h, HFONT f) {
    HWND item = CreateWindowExW(0, type, caption, WS_VISIBLE | WS_CHILD | style, px(ui, x), px(ui, y),
                                px(ui, w), px(ui, h), ui->window, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(item, WM_SETFONT, (WPARAM)f, TRUE);
    return item;
}

static HWND button(Dialog *ui, int id, const wchar_t *caption, int x, int y, int w) {
    return add(ui, L"BUTTON", caption, BS_OWNERDRAW | WS_TABSTOP, id, x, y, w, 38, ui->bold);
}

static void draw_button(Dialog *ui, const DRAWITEMSTRUCT *d) {
    int id = (int)d->CtlID;
    int primary = id == IDOK || id == (ui->guest ? GUEST : HOST);
    int disabled = !!(d->itemState & ODS_DISABLED);
    COLORREF bg = primary ? TEAL : RGB(232, 240, 240);
    if (disabled) bg = RGB(232, 236, 237);
    else if (d->itemState & ODS_SELECTED) bg = primary ? RGB(0, 74, 68) : RGB(203, 224, 222);
    RECT rect = d->rcItem;
    HDC dc = d->hDC;
    FillRect(dc, &rect, (HBRUSH)GetStockObject(WHITE_BRUSH));
    HBRUSH brush = CreateSolidBrush(bg);
    HGDIOBJ old = SelectObject(dc, brush), pen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, px(ui, 10), px(ui, 10));
    SelectObject(dc, old);
    SelectObject(dc, pen);
    DeleteObject(brush);
    wchar_t text[128];
    GetWindowTextW(d->hwndItem, text, 128);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? RGB(110, 122, 126) : primary ? PAPER : INK);
    old = SelectObject(dc, ui->bold);
    DrawTextW(dc, text, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    if (d->itemState & ODS_FOCUS) {
        InflateRect(&rect, -3, -3);
        DrawFocusRect(dc, &rect);
    }
}

static void status(Dialog *ui, const wchar_t *s, int error) {
    ui->error = error;
    SetWindowTextW(ui->status, s);
    InvalidateRect(ui->status, NULL, TRUE);
}

static int read_invite(Dialog *ui, LanOptions *out) {
    wchar_t txt[128];
    char ascii[128];
    int n = GetWindowTextW(ui->edit, txt, 128);
    for (int i = 0; i <= n; i++) {
        if (txt[i] > 127) return 0;
        ascii[i] = (char)txt[i];
    }
    return lan_invitation(out, ascii);
}

static void validate(Dialog *ui) {
    if (ui->switching) return;
    LanOptions opt;
    int ok = ui->guest ? read_invite(ui, &opt) : ui->host.ip != 0 && GetWindowTextLengthW(ui->edit);
    EnableWindow(ui->primary, ok);
    EnableWindow(ui->action, ui->guest || ok);
    if (!ui->guest) {
        if (ok) status(ui, TXT("Send the invitation privately. In Local Play, press Y to create a room.",
                               "将邀请私发给队员。进入船上的“本地联机”，按 Y 创建房间。"), 0);
        else status(ui, TXT("No private IPv4 address found. Connect to your router and reopen this window.",
                            "未找到内网 IPv4 地址。请连接路由器后重新打开。"), 1);
    } else if (ok) {
        wchar_t message[180];
        swprintf(message, 180, TXT("Host %u.%u.%u.%u  /  UDP %u. In Local Play, press X to refresh.",
                                   "房主 %u.%u.%u.%u  /  UDP %u。进入“本地联机”，按 X 刷新。"),
                 opt.ip >> 24, opt.ip >> 16 & 255, opt.ip >> 8 & 255, opt.ip & 255, (unsigned)opt.port);
        status(ui, message, 0);
    } else if (GetWindowTextLengthW(ui->edit))
        status(ui, TXT("Invalid invitation. Paste the entire code starting with SPR1-.",
                       "邀请格式有误。请粘贴以 SPR1- 开头的完整代码。"), 1);
    else status(ui, TXT("Use an invitation from someone you trust on this LAN.",
                        "请仅使用同一局域网中可信好友分享的邀请。"), 0);
}

static void choose(Dialog *ui, int guest) {
    ui->switching = 1;
    ui->guest = guest;
    ShowWindow(ui->combo, guest ? SW_HIDE : SW_SHOW);
    ShowWindow(ui->address, guest ? SW_HIDE : SW_SHOW);
    ShowWindow(ui->hint, guest ? SW_SHOW : SW_HIDE);
    SendMessageW(ui->edit, EM_SETREADONLY, !guest, 0);
    SetWindowTextW(ui->action, guest ? TXT("Paste", "粘贴邀请") : TXT("Copy", "复制邀请"));
    if (guest) {
        SetWindowTextW(ui->edit, L"");
        SetFocus(ui->edit);
    } else {
        LRESULT at = SendMessageW(ui->combo, CB_GETCURSEL, 0, 0);
        ui->host.ip = at == CB_ERR ? 0 : (uint32_t)SendMessageW(ui->combo, CB_GETITEMDATA, at, 0);
        char code[80] = {0};
        if (ui->host.ip) lan_format_invitation(&ui->host, code);
        SetWindowTextA(ui->edit, code);
    }
    InvalidateRect(GetDlgItem(ui->window, HOST), NULL, TRUE);
    InvalidateRect(GetDlgItem(ui->window, GUEST), NULL, TRUE);
    ui->switching = 0;
    validate(ui);
}

static void interfaces(Dialog *ui) {
    ULONG bytes = 16384, flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                 GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    IP_ADAPTER_ADDRESSES *head = NULL;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && result == ERROR_BUFFER_OVERFLOW; i++) {
        free(head);
        head = malloc(bytes);
        if (!head) return;
        result = GetAdaptersAddresses(AF_INET, flags, NULL, head, &bytes);
    }
    uint64_t best = UINT64_MAX;
    if (result == NO_ERROR) for (IP_ADAPTER_ADDRESSES *p = head; p; p = p->Next) {
        if (p->OperStatus != IfOperStatusUp || p->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (IP_ADAPTER_UNICAST_ADDRESS *a = p->FirstUnicastAddress; a; a = a->Next) {
            if (!a->Address.lpSockaddr || a->Address.lpSockaddr->sa_family != AF_INET ||
                a->DadState != IpDadStatePreferred) continue;
            struct sockaddr_in *sa = (struct sockaddr_in *)a->Address.lpSockaddr;
            uint32_t ip = ntohl(sa->sin_addr.s_addr);
            if ((ip >> 24) != 10 && (ip >> 20) != 0xac1 && (ip >> 16) != 0xc0a8) continue;
            wchar_t label[280];
            swprintf(label, 280, L"%u.%u.%u.%u    /    %.200ls", ip >> 24, ip >> 16 & 255, ip >> 8 & 255,
                     ip & 255, p->FriendlyName ? p->FriendlyName : L"");
            LRESULT n = SendMessageW(ui->combo, CB_ADDSTRING, 0, (LPARAM)label);
            if (n < 0) continue;
            SendMessageW(ui->combo, CB_SETITEMDATA, n, ip);
            // Prefer a LAN adapter with a gateway over a virtual adapter,
            // even when the virtual adapter has the lower route metric.
            uint64_t priority = (uint64_t)!p->FirstGatewayAddress << 33 |
                                (uint64_t)(p->IfType != IF_TYPE_ETHERNET_CSMACD && p->IfType != IF_TYPE_IEEE80211) << 32 |
                                p->Ipv4Metric;
            if (priority < best) {
                SendMessageW(ui->combo, CB_SETCURSEL, n, 0);
                best = priority;
            }
        }
    }
    free(head);
}

static void layout(Dialog *ui) {
    const wchar_t *face = TXT("Segoe UI", "Microsoft YaHei UI");
    ui->title = font(ui, 25, FW_BOLD, face);
    ui->bold = font(ui, 15, FW_SEMIBOLD, face);
    ui->body = font(ui, 15, FW_NORMAL, face);
    ui->mono = font(ui, 14, FW_NORMAL, L"Consolas");
    add(ui, L"STATIC", TXT("Local play", "局域网联机"), 0, HEADING, 28, 20, 570, 39, ui->title);
    add(ui, L"STATIC", TXT("2–4 players  /  Windows PCs on the same LAN  /  Use the same build",
                          "2–4 名玩家   /   同一局域网内的 Windows 电脑   /   请使用相同版本"),
        0, -1, 29, 65, 582, 24, ui->body);
    button(ui, HOST, TXT("Host a room", "我是房主"), 28, 101, 286);
    button(ui, GUEST, TXT("Join a friend", "加入好友"), 322, 101, 286);
    ui->address = add(ui, L"STATIC", TXT("Choose the adapter connected to your router", "选择连接路由器的网卡"),
                      0, -1, 29, 157, 568, 23, ui->bold);
    ui->combo = add(ui, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                    ADAPTER, 28, 185, 580, 184, ui->body);
    ui->hint = add(ui, L"STATIC", TXT("Ask the host for an invitation. Paste the full code below.\r\n"
                                       "Once the host creates the in-game room, use the radio on the ship.",
                                       "请向房主索取邀请，粘贴完整代码。\r\n等房主在游戏中建好房间，再去船上的通讯机加入。"),
                   0, HINT, 29, 163, 580, 57, ui->body);
    add(ui, L"STATIC", TXT("Invitation code", "邀请代码"), 0, -1, 29, 230, 425, 24, ui->bold);
    ui->edit = add(ui, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
                   INVITATION, 28, 267, 580, 29, ui->mono);
    SendMessageW(ui->edit, EM_LIMITTEXT, 120, 0);
    SendMessageW(ui->edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(px(ui, 5), px(ui, 4)));
    ui->action = button(ui, ACTION, L"", 503, 220, 105);
    ui->status = add(ui, L"STATIC", L"", 0, STATUS, 29, 312, 580, 51, ui->body);
    button(ui, IDCANCEL, TXT("Cancel", "取消"), 322, 378, 113);
    ui->primary = button(ui, IDOK, TXT("Start game", "启动游戏"), 445, 378, 163);
    interfaces(ui);
    choose(ui, 0);
}

static void act(Dialog *ui, int id, int event) {
    if (id == IDCANCEL) DestroyWindow(ui->window);
    else if (id == HOST || id == GUEST) {
        if (ui->guest != (id == GUEST)) choose(ui, id == GUEST);
    } else if (id == ADAPTER && event == CBN_SELCHANGE) choose(ui, 0);
    else if (id == INVITATION && event == EN_CHANGE) validate(ui);
    else if (id == IDOK && IsWindowEnabled(ui->primary)) {
        if (ui->guest) {
            if (!read_invite(ui, ui->result)) { validate(ui); return; }
        } else *ui->result = ui->host;
        ui->done = 1;
        DestroyWindow(ui->window);
    } else if (id == ACTION) {
        SendMessageW(ui->edit, EM_SETSEL, 0, -1);
        SetFocus(ui->edit);
        if (ui->guest) SendMessageW(ui->edit, WM_PASTE, 0, 0);
        else {
            DWORD before = GetClipboardSequenceNumber();
            SendMessageW(ui->edit, WM_COPY, 0, 0);
            if (GetClipboardSequenceNumber() != before)
                status(ui, TXT("Copied. Share privately with your teammates, then start the game.",
                               "已复制。请私发给队员，然后启动游戏。"), 0);
            else status(ui, TXT("Copy failed. Press Ctrl+C to copy the selected code.",
                                "未能复制。请按 Ctrl+C 复制选中的代码。"), 1);
        }
    }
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
    case WM_DRAWITEM: draw_button(ui, (const DRAWITEMSTRUCT *)b); return TRUE;
    case WM_CTLCOLORSTATIC: {
        int id = GetDlgCtrlID((HWND)b);
        SetBkColor((HDC)a, PAPER);
        SetTextColor((HDC)a, id == STATUS ? (ui->error ? RGB(166, 43, 46) : TEAL) :
                              id == HEADING || id == INVITATION ? INK : MUTED);
        return (LRESULT)GetStockObject(WHITE_BRUSH);
    }
    case WM_DESTROY: ui->window = NULL; return 0;
    }
    return DefWindowProcW(w, msg, a, b);
}

void lan_dialog_error(int chinese) {
    MessageBoxW(NULL, chinese ? L"无法启动局域网联机。请检查网卡是否可用，以及是否有其他程序占用 UDP 38943。"
                               : L"Cannot start local play. Check the selected adapter and make sure UDP port 38943 is free.",
                L"SPR Recomp", MB_ICONERROR);
}

int lan_dialog(LanOptions *o, int chinese) {
    Dialog state = {.chinese = chinese, .result = o, .dpi = GetDpiForSystem(),
                    .host = {.host = 1, .port = LAN_PORT}}, *ui = &state;
    WSADATA wsa;
    if (!lan_random(ui->host.key, sizeof ui->host.key) || WSAStartup(MAKEWORD(2, 2), &wsa)) {
        MessageBoxW(NULL, TXT("Could not initialize LAN play.", "无法初始化局域网联机。"), L"SPR Recomp", MB_ICONERROR);
        return 0;
    }
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {.lpfnWndProc = procedure, .hInstance = inst, .lpszClassName = L"SPRLocalPlay",
                    .hbrBackground = GetStockObject(WHITE_BRUSH), .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)),
                    .hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1))};
    RegisterClassW(&wc);
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT work, r = {0, 0, px(ui, WIDTH), px(ui, HEIGHT)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, ui->dpi);
    int w = r.right - r.left, h = r.bottom - r.top;
    HWND wnd = CreateWindowExW(0, wc.lpszClassName, TXT("SPR Recomp  /  Local play", "SPR Recomp  /  局域网联机"),
                               style, (work.left + work.right - w) / 2, (work.top + work.bottom - h) / 2,
                               w, h, NULL, NULL, inst, ui);
    if (wnd) {
        ShowWindow(wnd, SW_SHOW);
        SetFocus(GetDlgItem(wnd, HOST));
        MSG msg;
        while (ui->window && GetMessageW(&msg, NULL, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
                int id = GetDlgCtrlID(GetFocus());
                act(ui, id == HOST || id == GUEST || id == ACTION || id == IDCANCEL ? id : IDOK, 0);
            } else if (!IsDialogMessageW(wnd, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (ui->window) DestroyWindow(wnd);
    } else MessageBoxW(NULL, TXT("Could not open the LAN window.", "无法打开联机窗口。"), L"SPR Recomp", MB_ICONERROR);
    DeleteObject(ui->title);
    DeleteObject(ui->bold);
    DeleteObject(ui->body);
    DeleteObject(ui->mono);
    UnregisterClassW(wc.lpszClassName, inst);
    WSACleanup();
    SecureZeroMemory(ui->host.key, sizeof ui->host.key);
    return ui->done;
}
