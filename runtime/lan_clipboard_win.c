// Only the two explicit invitation actions touch the Windows clipboard.
#include "lan_internal_win.h"
#include "input_win.h"
#include <string.h>
#include <wchar.h>

int lan_clipboard_write(const wchar_t *message) {
    HWND window = gfx_window_handle();
    if (!window) return 0;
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

int lan_clipboard_read(wchar_t message[LAN_MESSAGE_MAX]) {
    int n = 0;
    if (OpenClipboard(gfx_window_handle())) {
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
    return n != 0;
}
