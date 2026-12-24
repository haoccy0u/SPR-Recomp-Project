# Playing together on Windows

[中文联机指南](lan.zh-CN.md) · [中文项目介绍](../README.zh-CN.md) · [Project overview](../README.md)

Two to four Windows PCs can use the ship radio on a trusted local network or in a shared UU cloud LAN room. Each player runs their own copy of the game and keeps their own save. The feature is experimental. Consoles, emulators and official online matchmaking are unsupported.

## Before starting

Use the same preview and game version on each PC. Tests used Raiders 1.1.0. Keep a backup of your own profile. Close other copies using that profile. Launch `SPR-LAN.cmd` in the installed game folder or run `spr-recomp.exe --lan` from a direct build. The normal launch stays offline.

### Open the in-game LAN page

Press **F1** or **Esc**, then select **LAN**. On a controller press Minus and Plus together. From the first tab, press the left shoulder button or Q once to reach LAN. Starting the game and walking up to the radio open no separate setup window. You can exchange invitations before visiting the radio or while its Local Play screen is open.

1. **Network** defaults to **Auto**. For remote play, everyone first joins the same general-purpose Cloud LAN room in the [Windows UU client](https://www.uubooster.com/news/lan-multiplayer-guide-net.html). Stay connected to UU while playing. The room ID stays in UU. Auto prefers a connected UU adapter. To require UU, select **UU cloud LAN**. On the same router, choose **Local network** or cycle to the matching LAN address if several are available.
2. **Copy invite** makes you the host. Send the clipboard text privately to your friends. It includes the host address, UDP port and a fresh session key. Keep invitations out of public chat, screenshots and logs. Copying again shares the same invitation until you disconnect or quit.
3. **Paste invite** makes you a guest. Copy the host's game invitation from chat, then select this row. The game checks the host and shows the result here. A legacy message containing one game invitation also works. A test takes no player slot. **Check host** repeats it. The briefly displayed time is the last round trip.

The page stays open after each action. Return to the game to recruit or join. During play the page shows your role and the party size. To switch networks or roles, first leave the in-game party, then choose **Disconnect**. This releases the invitation without closing the game or leaving UU.

### At the ship radio

1. Complete the first three raids on Erpp Island to unlock the radio. Walk up to it, press A and choose **Local Play** on the right. First-time players may be asked for a name.
2. The person who made the game invitation presses Y to start recruiting. The game's optional four-digit password is separate. Once the room appears, guests press X to refresh if needed, then A to join.
3. The host steps away from the radio and holds A to finish recruiting. Press X and choose the treasure map to select a dungeon. Everyone holds A until ready.
4. Back on the ship, guests can hold Minus to leave. Follow the prompt on the left. If the host sees **Resume recruiting**, holding Minus reopens recruitment. Hold Minus again when **Leave room** appears. Wait for saving to finish before exiting.

See [Nintendo's guide to local play](https://en-americas-support.nintendo.com/app/answers/detail/a_id/71702/p/1095/c/120) for the in-game steps.

### DualSense rumble without trigger effects

To keep normal grip vibration and disable both sources of trigger feedback for one launch, put these lines before `start` in your local `SPR-LAN.cmd`. Leave `TOTK_RUMBLE` and `TOTK_RUMBLE_STRENGTH` unset to use the game's settings. The launcher does not need to change shared settings or saves.

```bat
setlocal
set "TOTK_RUMBLE_TRIGGERS=0"
set "TOTK_ADAPTIVE_TRIGGERS=off"
set "SPR_RENHDRUM_TRIGGERS=0"
```

With the last variable unset, RenHDrum retains its usual trigger behavior. These settings do not affect the other players.

## Troubleshooting

- **No UU adapter.** Check that Cloud LAN is connected in UU, then try the invitation again. Each attempt checks the available adapters. A game acceleration TAP interface alone cannot host a cloud LAN room.
- **No host reply.** Confirm that the host is running the LAN launch and both players have matching versions. Compare `spr-recomp.exe --version` on each PC. If the host restarts or changes networks, send a fresh invitation. An older preview may lack the host test.
- **Host reached, no room.** Wait for the host to start recruiting at the radio. A successful test measures reachability at that moment. It cannot guarantee a stable session or an open slot.
- **Local network.** Both PCs need a shared private subnet. Guest Wi-Fi isolation or routed subnets can prevent access.
- **Firewall.** The host uses UDP 38943. Guests use ephemeral ports. If prompted, limit access to the game and the trusted network. Keep the firewall on. This build makes no firewall changes and needs no public port forwarding.
- **Interrupted session.** Keep the virtual address stable. If the host exits, start over with a fresh invitation. Host migration is unsupported.

## What runs locally

The default launch keeps the original menu and offline services. With `--lan`, `runtime/ov_lan_win.c` installs the local communication, network interface and socket imports used by Raiders. Scans return an empty list until a player sets up an invitation. The game retains its matchmaking UI, simulation, synchronization and save logic.

`runtime/ui/lan_page_win.cpp` draws three rows and reads a small status snapshot. `runtime/lan_menu_win.c` runs clipboard access, network selection and connectivity checks off the render thread. Only an explicit Copy or Paste touches the clipboard. A pending action blocks duplicate requests. The room service rejects disconnects while a scan, join or party is active.

`runtime/lan_room_win.c` keeps the advertised room, virtual addresses and membership. The host relays game datagrams between members. There is one Windows UDP endpoint per process, shared across radio sessions. Heartbeats run every 600 ms and a peer expires after eight seconds of silence. `runtime/lan_socket_win.c` implements the virtual UDP descriptors and wait operations. It does not expose a general-purpose network connection to game code.

`runtime/lan_wire_win.c` uses Windows CNG AES-GCM with a shared random invitation key. The transport accepts private IPv4 addresses or loopback and sets IP TTL to one. A shared invitation grants room access to people who have it. It does not establish individual identities. Only play with trusted peers. Keep invitations out of screenshots, public chat and issue reports.

In UU mode, `runtime/lan_adapter_win.c` looks for an active UU Lanplay or UU P2P LAN Play Wintun interface with an on-link private IPv4 address. Both ends bind to that address and select that interface for unicast. A missing or mismatched network prevents the connection. Guest discovery and joins use longer retry windows in UU mode.

For isolated tests, the default launch can opt in with process-local environment variables. Set `SPR_LAN_ROLE` to `host` or `guest`, `SPR_LAN_IP` to the host address, and `SPR_LAN_KEY` to the same fresh random 16 bytes encoded as 32 hexadecimal characters. `SPR_LAN_UU=1` selects the UU interface on both peers. `SPR_LAN_PORT` overrides the host port. `SPR_LAN_TRACE=1` enables diagnostic logging. Do not set these globally.

## Validation

Run the following from a source checkout on Windows with LLVM-MinGW and Python.

```text
python tests/lan_win_test.py --cc path/to/clang.exe
python tests/installer_raiders_test.py
python tests/build_game_sources_test.py
python tests/vk_ub_batch_test.py --cc path/to/clang.exe
```

The synthetic suite exercises invitation parsing, adapter selection, reachability, four member slots, rejected joins, directed and broadcast packets, socket waits, teardown, rejoining and host loss. It needs no game data. The loopback run also checks menu startup, clipboard errors, repeated actions, role changes and protection against disconnecting a live party. It uses a private clipboard fixture. Add `--uu-local` to the first command to run the transport checks on this PC's own connected UU address. The test fails if the adapter is unavailable.

Two isolated Windows game instances also opened the radio before configuring the menu, copied and pasted a game invitation, reached a two-player party, left and swapped roles without restarting. A test clipboard kept the real desktop clipboard untouched.

Two game processes with separate test profiles on one Windows PC joined through the ship radio, fought together on B1 of Chowda Buried Ruins, reached the same result and returned to the ship. The tests included loopback, the PC's LAN address, a password-protected room, another map and a guest leaving mid-raid.

The UU test used two Vulkan instances with separate temporary profiles and a test-only sparse heap on one Windows PC. Both joined, fought on B1, reached the same result, returned to the ship and left. The host check tracked room membership before and after the raid. The Windows local network stack can deliver these packets locally. A game between two different PCs over the UU service, three or four actual game clients, deeper floors and a successful full raid still need verification.
