# Playing together on Windows

Two to four Windows PCs can use the ship radio on a trusted local network or in a shared UU cloud LAN room. Each player runs their own copy of the game and keeps their own save. The feature is experimental. Consoles, emulators and official online matchmaking are unsupported.

## Before starting

Use the same preview and game version on each PC. Tests used Raiders 1.1.0. Keep a backup of your own profile. Close other copies using that profile. Launch `SPR-LAN.cmd` in the installed game folder or run `spr-recomp.exe --lan` from a direct build. The normal launch stays offline.

### Playing remotely with UU

1. In the Windows UU client, open Cloud LAN (云联机) and create or enter a general-purpose room (通用联机). See [UU's instructions](https://www.uubooster.com/news/lan-multiplayer-guide-net.html). Keep UU connected while playing. The game does not sign in to UU or create a UU room for you.
2. Choose **Host a room** and **UU cloud LAN** in the game launcher. Wait for the UU adapter to appear. Paste a UU share message or the full room ID, including both letters and any leading zeroes (for example, `AI01234`). A number on its own still adds the `UU` prefix. Check the displayed ID before copying. If you leave the field blank, share the UU room separately.
3. Select **Copy & start game**. Send the clipboard text privately to your friends. The `SPRU1-` code includes the virtual address, UDP port and a fresh key. Keep the code out of public chat, screenshots and logs.
4. Guests choose **Join a friend** and **Paste invite**. Paste the whole message. **Copy room ID** helps guests join the same room in UU when the host included it. A UU room ID alone cannot identify the game session.
5. When the UU network is ready and the host has started the game, guests can select **Test host**. This reports a round trip to the game and the room count if the host has opened a game room. It takes no player slot. Select **Start game**, then use the ship radio below.

### Playing on the same router

Choose **Host a room** and **Local network**. If necessary, select the Ethernet or Wi-Fi adapter connected to the router. Select **Copy & start game** and send the `SPR1-` invitation privately. Guests choose **Join a friend**, paste the invitation, check the host and start. No UU client is required.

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

- **No UU adapter.** Check that Cloud LAN is connected in UU. The launcher checks every two seconds. A game acceleration TAP interface alone cannot host a cloud LAN room. If the networks differ, join the same UU room and use the host's latest invitation.
- **No host reply.** Confirm that the host is running the LAN launch and both players have matching versions. Compare `spr-recomp.exe --version` on each PC. If the host restarts or changes networks, send a fresh invitation. An older preview may lack the host test.
- **Host reached, no room.** Wait for the host to start recruiting at the radio. A successful test measures reachability at that moment. It cannot guarantee a stable session or an open slot.
- **Local network.** Both PCs need a shared private subnet. Guest Wi-Fi isolation or routed subnets can prevent access.
- **Firewall.** The host uses UDP 38943. Guests use ephemeral ports. If prompted, limit access to the game and the trusted network. Keep the firewall on. This build makes no firewall changes and needs no public port forwarding.
- **Interrupted session.** Keep the virtual address stable. If the host exits, start over with a fresh invitation. Host migration is unsupported.

## What runs locally

The Windows launcher selects a host or a guest before boot. The default launch leaves the offline services alone. For Raiders in LAN mode, `runtime/ov_lan_win.c` installs the local communication, network interface and socket imports used by the game. The game retains its matchmaking UI, simulation, synchronization and save logic.

`runtime/lan_room_win.c` keeps the advertised room, virtual addresses and membership. The host relays game datagrams between members. There is one Windows UDP endpoint per process, shared across radio sessions. Heartbeats run every 600 ms and a peer expires after eight seconds of silence. `runtime/lan_socket_win.c` implements the virtual UDP descriptors and wait operations. It does not expose a general-purpose network connection to game code.

`runtime/lan_wire_win.c` uses Windows CNG AES-GCM with a shared random invitation key. The transport accepts private IPv4 addresses or loopback and sets IP TTL to one. A shared invitation grants room access to people who have it. It does not establish individual identities. Only play with trusted peers. Keep invitations out of screenshots, public chat and issue reports.

In UU mode, `runtime/lan_adapter_win.c` looks for an active UU Lanplay or UU P2P LAN Play Wintun interface with an on-link private IPv4 address. Both ends bind to that address and select that interface for unicast. A missing or mismatched network prevents startup. Guest discovery and joins use longer retry windows in UU mode.

For isolated tests, the default launch can opt in with process-local environment variables. Set `SPR_LAN_ROLE` to `host` or `guest`, `SPR_LAN_IP` to the host address, and `SPR_LAN_KEY` to the same fresh random 16 bytes encoded as 32 hexadecimal characters. `SPR_LAN_UU=1` selects the UU interface on both peers. `SPR_LAN_PORT` overrides the host port. `SPR_LAN_TRACE=1` enables diagnostic logging. Do not set these globally.

## Validation

Run the following from a source checkout on Windows with LLVM-MinGW and Python.

```text
python tests/lan_win_test.py --cc path/to/clang.exe
python tests/installer_raiders_test.py
python tests/build_game_sources_test.py
python tests/vk_ub_batch_test.py --cc path/to/clang.exe
```

The synthetic suite exercises invitation parsing, adapter selection, reachability, four member slots, rejected joins, directed and broadcast packets, socket waits, teardown, rejoining and host loss. It needs no game data. To run the same checks using only this PC's own connected UU address, add `--uu-local` to the first command. The test fails if the adapter is unavailable.

Two game processes with separate test profiles on one Windows PC joined through the ship radio, fought together on B1 of Chowda Buried Ruins, reached the same result and returned to the ship. The tests included loopback, the PC's LAN address, a password-protected room, another map and a guest leaving mid-raid.

The UU test used two Vulkan instances with separate temporary profiles and a test-only sparse heap on one Windows PC. Both joined, fought on B1, reached the same result, returned to the ship and left. The host check tracked room membership before and after the raid. The Windows local network stack can deliver these packets locally. A game between two different PCs over the UU service, three or four actual game clients, deeper floors and a successful full raid still need verification.
