# Local play on Windows

This is an experimental feature for two to four Windows PCs on the same trusted IPv4 LAN. It implements the local wireless calls used by Raiders. Each PC runs its own game and keeps its own save. There is no account sign-in, public matchmaking, external lobby or connection to a console or emulator.

## Start a session

1. Use this branch's Windows setup on each machine with matching game versions. The preview was tested with game 1.1.0. Close other copies using the same profile. Keep a save backup before trying a preview.
2. Run `SPR-LAN.cmd` in the installed game folder. A direct build can be launched with `spr-recomp.exe --lan`. The normal executable without this flag still starts offline.
3. On one PC choose **Host a room**. Select the Ethernet or Wi-Fi adapter connected to the router. Click **Copy**, send the invitation privately to your teammates and start the game. Generate a fresh invitation by reopening the launcher for each session.
4. On every other PC choose **Join a friend**, paste the entire invitation and check the host address before starting. Treat the invitation like a room password. It identifies the host, the UDP port and a random shared key for this launch.
5. Unlock the radio by completing the first three raids on Erpp Island. At the hideout ship, walk up to the radio, press A, and select **Local Play**. First-time users may be asked for a player name.
6. The PC that generated the invitation must press Y to create the room. The game's optional four-digit password is separate. Other players can press X to refresh and A to join.
7. Step away from the radio to avoid interacting with it again. The host holds A to end recruitment and chooses a dungeon on the treasure map. Each player holds A until ready. At the ship, hold Minus to leave a room. Wait for saving to finish before exiting.

See [Nintendo's guide to local play](https://en-americas-support.nintendo.com/app/answers/detail/a_id/71702/p/1095/c/120) for the in-game steps.

## If the room is missing

- Run `spr-recomp.exe --version` in a terminal on both PCs and compare both versions. Do not copy a friend's profile or account file. Each PC needs its own local user.
- Use a shared private subnet. Guest Wi-Fi, client isolation and routed subnets can prevent two PCs from reaching each other. Pick the host's actual LAN adapter and send a fresh invitation if the address changes. Close an old host before starting a new one.
- The host listens on UDP 38943. Guests use ephemeral UDP ports. If Windows asks about firewall access, limit access to the game on the trusted private network. This build makes no firewall changes and needs no router port forwarding.
- Wait until the host is recruiting at the radio before refreshing. The invitation is valid for that launch. After a host exit, start a new room with a new invitation. Host migration and Internet play are unsupported.

## What runs locally

The Windows launcher selects a host or a guest before boot. The default launch leaves the offline services alone. For Raiders in LAN mode, `runtime/ov_lan_win.c` installs the local communication, network interface and socket imports used by the game. The game retains its matchmaking UI, simulation, synchronization and save logic.

`runtime/lan_room_win.c` keeps the advertised room, virtual addresses and membership. The host relays game datagrams between members. There is one Windows UDP endpoint per process, shared across radio sessions. Heartbeats run every 600 ms and a peer expires after eight seconds of silence. `runtime/lan_socket_win.c` implements the virtual UDP descriptors and wait operations. It does not expose a general-purpose network connection to game code.

`runtime/lan_wire_win.c` uses Windows CNG AES-GCM with a shared random invitation key. The transport accepts private IPv4 addresses or loopback and sets IP TTL to one. A shared invitation grants room access to people who have it. It does not establish individual identities. Only play with trusted peers. Keep invitations out of screenshots, public chat and issue reports.

For isolated tests, the default launch can opt in with process-local environment variables. Set `SPR_LAN_ROLE` to `host` or `guest`, `SPR_LAN_IP` to the host address, and `SPR_LAN_KEY` to the same fresh random 16 bytes encoded as 32 hexadecimal characters. `SPR_LAN_PORT` overrides the host port. `SPR_LAN_TRACE=1` enables diagnostic logging. Do not set these globally.

## Validation

Run the following from a source checkout on Windows with LLVM-MinGW and Python.

```text
python tests/lan_win_test.py --cc path/to/clang.exe
python tests/installer_raiders_test.py
python tests/build_game_sources_test.py
python tests/vk_ub_batch_test.py --cc path/to/clang.exe
```

The synthetic suite exercises four member slots, rejected joins, directed and broadcast packets, socket waits, teardown, rejoining and host loss. It needs no game data.

Two game processes with separate test profiles on one Windows PC joined through the ship radio, fought together on B1 of Chowda Buried Ruins, reached the same result and returned to the ship. The tests included loopback, the PC's LAN address, a password-protected room, another map and a guest leaving mid-raid. A match between different physical PCs, three or four actual game clients, deeper floors and a successful full raid still need verification.
