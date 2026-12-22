// Accept a single game invitation, including one embedded in a legacy share
// message. Any surrounding text stays out of the UI, settings and logs.
#include "lan_internal_win.h"
#include <wchar.h>

static int word(wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_';
}

int lan_read_message(const wchar_t *text, LanOptions *out) {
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
    return valid;
}
