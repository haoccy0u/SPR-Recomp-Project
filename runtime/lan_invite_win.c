// An optional UU room ID is routing help for the player. Only the SPR
// invitation is used by the game. Neither is persisted by the launcher.
#include "lan_internal_win.h"
#include <string.h>
#include <wchar.h>

static int digit(wchar_t c) { return c >= L'0' && c <= L'9'; }
static int letter(wchar_t c) { return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z'); }
static wchar_t upper(wchar_t c) { return c >= L'a' && c <= L'z' ? c - L'a' + L'A' : c; }
static int word(wchar_t c) {
    return digit(c) || letter(c) || c == L'_';
}

int lan_room_id(const wchar_t *input, wchar_t id[LAN_ROOM_ID_MAX]) {
    id[0] = 0;
    if (!input) return 0;
    input += wcsspn(input, L" \t\r\n");
    // UU assigns different two-letter prefixes. Only a bare number uses
    // the original UU shorthand. Preserve leading zeroes and compare full IDs.
    wchar_t first[LAN_ROOM_ID_MAX] = {0};
    for (const wchar_t *p = input; *p; ++p) {
        int named = letter(p[0]) && letter(p[1]) && (p == input || !word(p[-1]));
        if (!named && (p != input || !digit(*p))) continue;
        const wchar_t *num = p + (named ? 2 : 0);
        size_t n = wcsspn(num, L"0123456789");
        if (n < 5 || n > LAN_ROOM_ID_MAX - 3 || word(num[n])) continue;
        if (!named && num[n + wcsspn(num + n, L" \t\r\n")]) continue;
        wchar_t candidate[LAN_ROOM_ID_MAX] = {L'U', L'U'};
        if (named) {
            candidate[0] = upper(p[0]);
            candidate[1] = upper(p[1]);
        }
        wmemcpy(candidate + 2, num, n);
        if (first[0] && wcscmp(first, candidate)) return 0;
        wcscpy(first, candidate);
        p = num + n - 1;
    }
    if (!first[0]) return 0;
    wcscpy(id, first);
    return 1;
}

int lan_read_message(const wchar_t *text, LanOptions *out, wchar_t id[LAN_ROOM_ID_MAX]) {
    id[0] = 0;
    if (!text || wcslen(text) >= LAN_MESSAGE_MAX) return 0;
    const wchar_t *start = NULL;
    for (const wchar_t *p = text; *p; ++p) {
        if (wcsncmp(p, L"SPR1-", 5) && wcsncmp(p, L"SPRU1-", 6)) continue;
        if (start || (p != text && word(p[-1]))) return 0;
        start = p;
    }
    if (!start) return 0;
    char token[80];
    int n = 0;
    while (word(start[n]) || start[n] == L'-' || start[n] == L'.') {
        if ((size_t)n + 1 >= sizeof token) return 0;
        token[n] = (char)start[n];
        ++n;
    }
    // A sentence-ending period is common when pasting a full chat message.
    if (n && token[n - 1] == '.') --n;
    token[n] = 0;
    int valid = lan_invitation(out, token);
    SecureZeroMemory(token, sizeof token);
    if (valid && out->uu) lan_room_id(text, id);
    return valid;
}

void lan_share_message(const LanOptions *o, const wchar_t *id, int chinese, wchar_t text[LAN_MESSAGE_MAX]) {
    char code[80];
    lan_format_invitation(o, code);
    // A LAN invitation remains a bare SPR1 token for older preview clients.
    if (!o->uu || !id[0]) swprintf(text, LAN_MESSAGE_MAX, L"%hs", code);
    else if (chinese)
        swprintf(text, LAN_MESSAGE_MAX, L"涂击队 · 先在 UU 云联机加入 %ls，再将整条消息粘贴到「加入好友」  %hs", id, code);
    else
        swprintf(text, LAN_MESSAGE_MAX, L"Raiders · Join %ls in UU, then paste this whole message in Join a friend.  %hs", id, code);
    SecureZeroMemory(code, sizeof code);
}
