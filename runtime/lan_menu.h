// Nonblocking interface to the Windows in-game LAN page. No clipboard text,
// invitation keys or game data cross into the renderer.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum LanMenuAction { LM_PREV = 1, LM_NEXT, LM_COPY, LM_PASTE, LM_RETRY, LM_DISCONNECT };
enum LanMenuRole { LM_OFFLINE, LM_HOST, LM_GUEST };
enum LanMenuNetwork { LM_AUTO, LM_UU, LM_LOCAL };
enum LanMenuResult {
    LM_IDLE, LM_COPIED, LM_REACHABLE, LM_STOPPED, LM_BAD_INVITE, LM_CLIPBOARD, LM_NO_UU, LM_NO_LOCAL,
    LM_WRONG_NETWORK, LM_OPEN_FAILED, LM_TIMEOUT, LM_IN_USE, LM_FAILED
};

typedef struct {
    int role, network, result, pending;
    int players, limit;          // Zero before joining, -1 if the room lock is busy.
    int ms;                      // Last successful host check, not a live ping.
    uint64_t age_ms;             // Time since the last result, including time the menu was closed.
    uint32_t address;            // Manual LAN selection only, to distinguish multiple adapters.
} LanMenuView;

int lan_menu_enabled(void);
int lan_menu_chinese(void);
void lan_menu_read(LanMenuView *view);
int lan_menu_request(enum LanMenuAction action);
void lan_menu_shutdown(void);
#ifdef __cplusplus
}
#endif
