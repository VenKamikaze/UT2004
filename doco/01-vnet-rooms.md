# 01: vnet as a transport for UT2004

- **Repo:** `VenKamikaze/UT2004` (this fork)
- **Branch:** `claude/great-davinci-zjl4vj`
- **Depends on:** [vnet](https://github.com/VenKamikaze/vnet) 0.7.0 (briefs 16 and 17), its release candidate `5e57c8e` until `v0.7.0` is tagged
- **Status:** design settled by the user 24 Dec 2026, see [Decisions](#decisions). Step 2 (transport) implemented 24 Dec 2026, see [Outcome of step 2](#outcome-of-step-2). Step 3 (menus and web) implemented 26 Dec 2026, see [Outcome of step 3](#outcome-of-step-3). Step 1 (measurement) done 26 Dec 2026, see [Outcome of step 1](#outcome-of-step-1). Step 4 (platforms): all but macOS, which could not be tried, build with rooms since 27 Dec 2026. Releases still leave rooms out, see [Outcome of step 4](#outcome-of-step-4). Step 5 (room list) implemented 27 Dec 2026, see [Outcome of step 5](#outcome-of-step-5). The relay is the user's own and private, see [Decisions](#decisions).

## Summary

**The question:** can vnet replace the game's networking?

**The answer:** it can carry the game, but it should not replace what is there. Add it as a **third transport, "rooms"**, beside UDP and the existing WebRTC layer.

- UE2's network code fits vnet well. The packets are unreliable, at most 512 bytes, and leave through one function. No protocol change is needed.
- The port **already has** direct WebRTC with a TURN fallback, and browsers can join a native server with no relay at all. vnet cannot do the last one. Removing the current layer would make many games slower and add relay traffic.
- UDP has to stay in any case: it is what retail 3369 clients and servers speak.
- What vnet adds is **independence and private games**: a six-letter code to share, one small relay you run yourself, and no need for `master.ut2004.dev`, its list of allowed origins, or its TURN server.

**Decided:** rooms are added beside the existing paths, which do not change.

## What exists today

Line numbers are for commit `d443c2b`.

| Path | How it connects | Needs |
|---|---|---|
| Native to native, retail included | UDP to `ip:port` (`IpDrv/Src/TcpNetDriver.cpp`) | An open or forwarded port on the server |
| Browser to native server | WebRTC straight to the server's port +2, from the port and certificate fingerprint in the listing (`IpDrv/Src/WebRtc.cpp`) | That port open. No relay and no signalling |
| Anyone to a browser host, or to a native server whose WebRTC port is closed | WebRTC, with the offer and answer passed through the web master (`signal:<id>`) | The web master and STUN; TURN when no direct path works |

- A native client tries UDP first and falls back to WebRTC after 5 s.
- The web master is a separate project, `UT2004-web-master`. It is not in this repository, and a web search did not find its source.
- A web build served from **your own domain** cannot list, host or join games through it unless its operator allows your origin (`README.md:27`).
- A web link (`#join=`) is resolved through the public list (`linked()` in `Emscripten/index.html`), so an unlisted game cannot be shared by link.

## Would vnet do the same job?

| | Today | vnet 0.6.0 |
|---|---|---|
| Retail 3369 compatible | Yes (UDP) | No |
| Browser to native server | Direct | **Through the relay** |
| Browser to browser | Direct, else TURN | Direct, else the relay |
| Native to native behind NAT | WebRTC: direct, else TURN | **Through the relay** |
| Works where UDP is blocked | Browsers, by TURN over TLS | Browsers, by WebSocket. Native clients need UDP |
| Third-party services | Web master, its STUN and TURN | Your relay; a STUN server if direct paths are on |
| Private game by short code or web link | No | Yes |
| Public server list, pings | Yes | No |
| Server sees players' real addresses | Yes | **No**, only `10.0.0.N` |
| Host comes back after a crash or page reload | Same id, by key | **No**, a new room and code |
| Native dependencies | libdatachannel, OpenSSL or MbedTLS | None |

## Options

| | Verdict |
|---|---|
| **A. Replace everything** | No. Cuts off every retail client and server |
| **B. Keep UDP, replace the WebRTC layer** | Not now. Removes about 1,900 lines and libdatachannel, but loses direct joins to native servers, the listing and real addresses. See [Before vnet could replace WebRTC](#before-vnet-could-replace-webrtc) |
| **C. Add rooms as a third transport** | **Chosen.** Nothing existing changes, and it can be compiled out |
| **D. Run your own web master and TURN** | Little or no game code (`WebMasterServer` is an ini setting) and keeps every feature. Not chosen. It depends on source that is not public as far as a search could tell. Asking upstream about it stays worthwhile, but C does not wait for the answer |

The rest of this brief is option C.

## What was checked

These were run for this brief, not taken from documentation.

**The web toolchain.** The game needs emsdk 7.0.0; vnet pins 6.0.13. vnet at 0.6.0 was built with emsdk 7.0.0, `-fwasm-exceptions` and `-sJSPI`, as the game is, and warnings as errors. It compiled unchanged. vnet's Chromium tests then passed on that build: WebSocket, WebTransport, bursts, wake-ups and direct paths. Left out were the long idle test, the test against an older vnet, and Firefox.

**Relay capacity.** One host and N clients in a room on one machine over UDP, sending at a UT2004-like rhythm. The packet counts and sizes are **assumptions**, not a capture of the game.

| Clients | Host sends, per client | Host total | Delivered |
|---|---|---|---|
| *Default limits: 600 packets/s and 600 kB/s per member* | | | |
| 7 | 60/s, 200 B | 420/s | 100% |
| 15 | 60/s, 200 B | 900/s | **83%** |
| 7 | 120/s, 500 B | 840/s | **89%** |
| 15 | 40/s, 500 B (dedicated server at 20 ticks/s) | 600/s | 100% |
| *Limits raised to 20,000 packets/s and 20 MB/s* | | | |
| 15 | 120/s, 500 B | 1,800/s, 945 kB/s | 100% |
| 31 | 120/s, 500 B | 3,720/s, 1,953 kB/s | 100% |

Every client also sent 90 packets/s (the client frame rate cap), all delivered. So the default limits do not fit a listen server, and raising them is enough. The real game sends less than assumed here, see [Outcome of step 1](#outcome-of-step-1).

**Struct packing.** The game compiles with `/Zp4` on Windows. With 4-byte packing on x64, `vnet_config` is 196 bytes instead of 216, so the library would read garbage. The include must be wrapped in `#pragma pack(push, 8)`, as `WebRtc.cpp` already does for libdatachannel.

**Not checked:** the game was not built or run. vnet has not been built with MSVC (its CI uses MinGW), or for Android, UWP or the Switch.

## Design

### 1. Where it plugs in

Follow the WebRTC layer, which is already a second transport inside `UTcpNetDriver`:

- **`URoomConnection : UTcpipConnection`**, like `UWebRtcConnection`. It overrides `LowLevelSend()` to call `vnet_sendto()`. `MaxPacket` stays 512, because both ends use it to read bunch headers.
- **New files** `IpDrv/Src/Room.cpp` and `Room.h`. `UTcpNetDriver` gets `RoomListen()`, `RoomConnect()`, `RoomTick()` and `RoomDestroy()`, called beside their `WebRtc*` counterparts.
- **Incoming** datagrams go to `ReceivedRawPacket()`. A new source address asks `NotifyAcceptingConnection()` first, as `WebRtcAccept()` does.
- **No new `NetworkDevice` class.** The uplink and other code cast to `UTcpNetDriver`.
- A CMake option `UT_VNET` (off by default at first) fetches vnet at a fixed commit.

### 2. The room outlives the level

A map change deletes the net driver and creates another (`Engine/Src/UnGame.cpp:2327`, `Engine/Src/UnLevel.cpp:947`). A room tied to the driver would die at every map change and the code with it.

So **one process-wide session owns the vnet context**, as the static `HostSocket` does for the web master:

- The driver opens a vnet **port** on it: 7777 for a host, an ephemeral one for a client. The driver closes the port and never the room.
- A client that follows a map change briefly has two drivers. Each has its own port, so the server sees a new connection, as over UDP.
- The session leaves the room when the player goes back to the menu, at exit, and otherwise when no driver has used it for two minutes. After a switch straight from one room to another game it is therefore held for up to two minutes more.
- The host sends an empty datagram to its own address every few minutes. The relay closes a room without data after 30 minutes, which would otherwise end a room still waiting for its first player.

### 3. Loading must not lose the room

A native member that sends nothing for 15 s is dropped by the relay, and a large map can take longer to load on a slow device. **Native builds therefore pump the context from a small thread of its own** every 20 ms. The game thread sends and receives directly. A vnet context may only be used by one thread at a time, so one lock covers every call except the one that creates it, which may wait for DNS.

The web build has no threads and does not need one: the browser keeps the connection alive while the game loads. It polls from the game loop and from vnet's wake callback. That callback may run while the game is suspended in a file read, so it may only call `vnet_poll()`, never engine code.

### 4. Addresses and bans

`RemoteAddr` is an IPv4 address used for matching, limits and bans. Virtual addresses must not be put there as they are: `10.0.0.3` could also be a real player on the LAN, and per-address limits count all transports together.

- Use a stand-in in `0.0.0.0/8`, `0.<two bytes from the code>.<member>`, and log the member number beside it. It is a range of its own, so that scripts can tell room players from the IPv6 players in `240.0.0.0/4`, whose bans by address are fine.
- **IP bans are useless in a room.** The next member may get the same address. For room players a ban must always go by id, or it would be saved against whoever holds that number later. This fork's own ban script (`XAdminFix/Classes/BanList.uc`) adds the address beside the id for everyone, so it leaves the address out for this range. **Players without a CD key share one id, which is never banned, so in a room they can only be kicked.**

### 5. Send rate

The server raises each player's rate to at least 250 kB/s in play and 500 kB/s while downloading (`MinClientRate`, `MinDownloadRate`). One package download would use most of the relay's default 600 kB/s, and the relay drops what is over.

Add a rate cap to the connection, applied in `UNetConnection::Tick()`, and set it from `RoomClientRate` in the ini. It is 60 kB/s, which the measurement in step 1 confirmed: the busiest second of any player was 47 kB.

**Packets need a limit too.** A dedicated server is held to its tick rate, but a listen server has no such cap (`UGameEngine::GetMaxTickRate()` returns 0 for it), so a host at 144 frames/s can send up to 144 small packets/s to each player. A room connection holds time-sensitive data back to 60 flushes per second. Full packets go out besides, so a busy player gets a little more, 72/s on average for the busiest one measured. Only the host's side does: a client's frame rate is capped already, and holding its input back would only add delay.

### 6. Hosting and joining

- **Host:** `?Listen?Room` in the URL, set by a "Private room" box on the host page. The code is shown on screen, in the log, and as a link on the web.
- **Join:** the host name `<code>.room`, handled in `Engine/Inc/HostText.h` like `<id>.signal`. It is never looked up in DNS and never tried over UDP. A menu field accepts the bare code.
- **Web link:** `#room=<code>`. `linked()` must check it against the relay's alphabet, because it becomes part of the game's command line.
- **A room is not listed.** It is not sent to the masters or the web master.
- **Password:** codes are not secret (30 bits, and the relay limits guesses). The existing game password still applies.

```ini
[IpDrv.TcpNetDriver]
RoomRelayUdp=relay.example.org:7777
RoomDirect=True
RoomClientRate=60000
```

On the web the page's `config.js` names the relay instead, see [Outcome of step 3](#outcome-of-step-3). With no relay set, which is the default, the menu entries are hidden. `RoomDirect` is also a checkbox in the menu, on by default, with a line saying that players in the room can then learn each other's addresses. It only has an effect in browsers.

The relay always comes from the ini or, on the web, from the page's own build. A link or a code never names one.

### 7. When something drops

| Event | What happens |
|---|---|
| A client loses its session | It joins again with the same code and gets a new address. Each client puts **eight random bytes of its own before every packet to the host**, and the host knows its players by those and never by address. So the first packet from the new address moves the connection, during login and downloads too. After 30 s of silence the engine logs in again by itself and tries for 15 s, as on the other transports |
| The host loses its session | The host cannot return to its place, nobody ever gets it again. It makes a new room and shows the new code; players have to join again. The relay keeps the old room while a member is in it, so players see a timeout there and not "no such room" |
| The relay restarts | As above |
| A player leaves without saying so | The normal 30 s timeout. The relay does not announce departures |

### 8. The relay

One server with a public address, a domain and a certificate, for TCP 443 and UDP. Suggested flags for games of up to 32:

```bash
vnet-relay -max-members 33 -client-pps 4000 -client-bps 2500000 -origins play.example.org
```

- The limits apply to every member, not only to hosts, so raising them also raises what one abusive client may send. A separate limit for the room's creator belongs in vnet (see below).
- These limits hold 32 players at the full 60 kB/s cap, about 1.9 MB/s and at most some 3,800 packets/s from the host. The default limits (600 packets/s) are enough for about 8 players; with 12 the relay dropped 13% of what the host sent.
- **Traffic:** with 8 players 0.4 to 0.9 GB in and as much out per hour of play, if nothing goes direct. The host uploads 0.6 to 1.7 Mbit/s on average and 3 at peaks. The relay itself used 0.04 of a core and 8 MB of memory for it.
- WebTransport also needs `-wt` with a certificate, and the WebSocket port a TLS proxy; vnet's `relay/README.md` has both.
- Set `-origins`, or any website can use the relay.

## Steps

1. **Measure.** Log packets and bytes per second for a listen server with 4 and 8 players and bots on the current transport. Settle the rate cap and the relay flags. *Stop here if the traffic makes a relay unattractive.*
2. **Transport.** Session, connection class, thread, rate cap, `.room` names, ini settings. Join by console: `open <code>.room`.
3. **Menus and web.** Host box, join field, `#room=` link, the code on screen.
4. **Platforms.** Turn it on for each platform once it has been built and tried there.
5. **Room list.** Optional, once vnet has its brief 17 (`doco/17-room-list.md` there): a box on the host page, off by default, that puts the room on the relay's public page, with a line of text the host types.

### Outcome of step 1

**The traffic is low enough for a relay.** A listen server with scripted players who run, aim and shoot, and with bots, on Linux x64 with every program on one machine. Bytes include the IP and UDP headers, each run is 45 to 50 s.

| Players (+ host and bots) | Map | Host fps | Path | To one player, average | Busiest second of a player | Host sends in all |
|---|---|---|---|---|---|---|
| 4 (8 in the game) | DM-Rankin | 60 | UDP | 58/s, 5.2 kB/s | 7.6 kB | 21 kB/s |
| 4 (8) | DM-Rankin | 60 | room | 59/s, 5.8 kB/s | 8.6 kB | 27 kB/s |
| 8 (16) | DM-Rankin | 60 | UDP | 59/s, 8.2 kB/s | 11 kB | 66 kB/s |
| 8 (16) | DM-Rankin | 60 | room | 59/s, 8.8 kB/s | 11 kB | 78 kB/s |
| 8 (16) | DM-TokaraForest | 60 | room | 59/s, 12 kB/s | 14 kB | 104 kB/s |
| 8 (16) | ONS-RedPlanet | 60 | UDP | 60/s, 12 kB/s | 17 kB | 96 kB/s |
| 8 (16) | ONS-RedPlanet | 60 | room | 59 to 60/s, 11 to 13 kB/s | 17 to 22 kB | 97 to 114 kB/s |
| 8 (16) | ONS-RedPlanet | 144 | UDP | **140/s**, 21 kB/s | 35 kB | 167 kB/s |
| 8 (16) | ONS-RedPlanet | 144 | room | 61 to 71/s, 18 to 25 kB/s | 37 to 47 kB | 154 to 210 kB/s |

Each player sends the host 44 to 88 packets/s, 3 to 8 kB/s. While joining, a player gets up to 55 kB in a second.

**Settled by it**

- `RoomClientRate` stays at 60,000. A test with 15,000 also held the players' traffic to that.
- The packet limit of room connections is needed: without it a 144 fps host sends more than twice the packets.
- The relay flags in section 8. They were lower in the test, 3,000 packets/s, and nothing was dropped in the heaviest game or in an artificial room of 32 clients at 1.9 MB/s.

**Limits of the measurement:** the scripted players do not drive vehicles (the bots may) and hardly fought on ONS-RedPlanet, so a real vehicle battle can be heavier. The cap covers that, at the price of less frequent updates. No game had more than 12 joined players. No voice chat and no package downloads, which the cap also holds to 60 kB/s: 10 MB take almost three minutes. The same setup varies by about a third between runs.

### Outcome of step 2

`IpDrv/Src/Room.cpp` has the transport. It is off by default (`UT_VNET`), and builds without it only answer `.room` names with an error. How to use it is in the README under "Rooms".

**Different from the design above when it was written** (the sections now say what was built)

- A lock and a pump thread in place of two queues, so a packet does not wait for the other thread's next round.
- Stand-in addresses in `0.0.0.0/8` in place of `240.0.0.0/4`, and a change to this fork's ban script.
- **The player's own secret in each packet**, in place of the rebind token of the other transports. The relay gives the address of a player who dropped out to the next one who joins, within the 30 s in which the host still keeps the old connection. By address alone the newcomer could have taken over that player's session, admin rights included. The token also left a returning player stuck when a game packet arrived before it.
- `?Room` also works on a dedicated server, without `Listen`.

**Also decided on the way**

- A room starts neither the WebRTC listener nor the server actors that announce a game (`MasterServerUplink`, `UdpGamespyUplink`). UDP still listens, as the engine stops when a driver cannot listen; a player who knows the host's address can join there.
- `?Room` without a relay in the ini, or in a build without rooms, hosts an unlisted game and says so in the log.
- The console command `ROOM` shows the code.

**Known limits**

- Someone who gets a dropped player's address still receives what the host sends to that player until the timeout. They cannot act as the player.
- The login throttle counts wrong passwords by address, as for players behind one router. In a room the next member with that address can be locked out for up to ten minutes, and one person with several places in the room gets as many separate counts.
- LAN and direct queries to the host's UDP port are answered as for any other server.

**Tested** on Linux x64 with the full game content:

- `Tests/Src/RoomTest.cpp`, with a small relay in the test: the code over a map change, a stalled game thread, a newcomer on a dropped player's address, a returning player, the rate and packet caps, bans, a relay restart, leaving, and no relay at all.
- `Tools/RoomSmoke.py`, with a real relay, a dedicated server and the real game client: join by code, a map change and a client frozen until the relay dropped it while someone else took its address, at 3 to 9% loss and 20 to 60 ms each way. By hand with `--outage` also network cuts of 25 and 36 s (the player is back in the game) and 45 s (past the engine's limit, the player ends up in the menu). CTest runs it when `UT_VNET_RELAY` names a relay binary.
- A server alone in its room for nine minutes, on a relay that closes idle rooms after 260 s.
- All other tests, with `UT_VNET` on and off. The build with it off has no vnet symbols.
- An independent review of the code; its findings are fixed or listed above.

**Not tested in step 2:** the web build with rooms (step 3 did that); Windows, macOS, Android, Switch and Xbox; more than one real player at a time; a relay on a real network; a full game with real players. Step 1's measurement came later.

### Outcome of step 3

- **Host:** a "Private Room" box in the footer of the Host Game page, remembered for the next game. It adds `?Room` for a listen and a dedicated server.
- **Join:** a "Join Room" button in the footer of the server browser. Its dialog takes the code in either case, `<code>.room` or a whole link.
- **The code** shows at the top of the screen for 20 s, and with the menu and the scoreboard, for the host and the players. A room with a problem says so there all the time ("The relay does not answer, trying again"). The engine draws it (`DrawRoomStatus` in `UnRender.cpp`), as the menus and HUDs in a game are retail scripts that have to stay unchanged.
- **Web:** `#room=<code>` joins, checked against the relay's alphabet. While hosting or playing in a room the address is that link.
- **Direct connections:** a box on both pages, only in browsers. It counts from the next map or join on.
- **Relay of a web page:** `relay` in `config.js`, which is deployed next to the WASM, as in the user's other browser games. The repository has a template that names none. The web version takes it from nowhere else: not from the ini, and not from the address. The same file can name a folder with the game content (`content`), as `assets.ut2004.dev` serves only the page at `ut2004.dev`. Since 27 Dec 2026, in place of `UT_ROOM_RELAY` and `UT_ROOM_RELAY_WT`, which had the relay in the WASM.
- **Relay of a build:** `UT_ROOM_RELAY_UDP` in CMake, for players with none in their ini. The ini of a player who has the game already keeps its empty lines, so a default in `Default.ini` would not have reached them.
- **For the menus:** console commands `ROOM AVAILABLE`, `ROOM CODE` and `ROOM DIRECT [0|1]`. A server's script gets no answer from them and cannot change the setting.

**Known limits**

- A host who reloads the page has ended the game, and the link in the address then answers "There is no room with this code".
- The host page's boxes also show for a dedicated server in the web version, whose code is in the log on the page.

**Tested**

- The real menus on Linux x64: hosting, a wrong code, joining by a pasted link, and no room entries without a relay.
- **The full web build** (emsdk 7.0.0) in Chromium 158 with a local relay: hosting from the menu, a second tab joining by the link, both direct (the relay's packet count stood still while they played), the box for direct connections, a relay that came back while the host waited, an invalid code and one that no room has. A desktop client joined the same browser's game.
- `Room.MenuCommands` and the additions to `Room.HostsAGame` in `RoomTest.cpp`.

**Not tested:** Firefox and Safari; WebTransport; a dedicated server in a browser tab with a room; two machines or a real network; a room with a game password from the menus. The other platforms are step 4.

### Outcome of step 4

`.github/workflows/rooms.yml` builds every platform with rooms. It runs for code pushed to the development branch only.

| Platform | Builds with rooms | Tests | Played in a room |
|---|---|---|---|
| Linux x64 | yes | all, with a real relay too | yes, step 2 and 3 |
| Linux arm64 | yes | all but the one with a real relay | no |
| Windows x64 (MSVC) | yes | all but the one with a real relay | no |
| Web | yes, by hand in step 3 | none exist | yes, step 3 |
| Xbox (UWP, MSVC) | yes | none exist | no |
| Android | yes | none exist | no |
| Switch | yes | none exist | no |
| macOS | **not known yet** | not run | no |

- **One change was needed:** vnet compiles as strict C11, for which the Switch's libnx hides its IPv6 types, so the game sets `_DEFAULT_SOURCE` for it there. vnet itself is unchanged.
- Windows also passes its tests in the default build without rooms.
- **macOS:** GitHub had no Apple Silicon machine for any of the tries on 27 Dec 2026, each job gave up after 15 minutes. vnet's own CI passes on macOS. The job is in `rooms.yml` and can be run again.

**Before a release can have rooms**

1. A relay for players. Without one the menus do not show rooms. The user's own is private: its address belongs in the deployed `config.js` and the players' ini, **never in this repository**, its CI or a public build.
2. A game in a room on a real Android device, Switch and Xbox. What a build cannot show is how each one's network and its sleep mode behave.
3. `-DUT_VNET=ON` in the configure steps of `ci.yml`, without a relay. `rooms.yml` is then not needed any more.

### Outcome of step 5

- **Host:** a "List on Relay" box beside "Private Room", off by default and only active for a room. It is `RoomListed` in the ini and `ROOM LISTED [0|1]` on the console, and counts at once, also in a running game.
- **The page** gets the game's name, the map with the game type, the limit of players, whether the host is a dedicated server, and from a web host the link `#room={code}` of its own page. The engine renews it once a second (`ListRoom` in `Room.cpp`), vnet only sends changes.
- **On screen** the code has "(public)" behind it while the relay confirms the listing. The log says when a relay does not, or leaves the link out.
- **Not done:** the line of text that the host types. The map and game type stand there.
- **Tested:** in `RoomTest.cpp` that nothing is sent without the setting, what is sent with it, and that it goes away again; in `RoomSmoke.py` the page of the real relay, which therefore has to be 0.7.0; by hand in Chromium the box, the page, and a second player who came by its Join link; a relay of vnet 0.5.0, where the game goes on without the page.

## Out of scope

- Removing or changing the UDP or WebRTC paths.
- Showing rooms in the server browser.
- Retail clients in rooms.
- Moving the host role to another player.

## Changes in vnet

**Needed for this brief**

- ~~A tagged vnet.~~ Done 27 Dec 2026, after its WebRTC paths had worked in another game: the game was built on `v0.6.0`, `6f89282`.
- The tag `v0.7.0`. Until then the game builds the release candidate on vnet's `claude` branch by its commit, `5e57c8e`.
- An MSVC build in vnet's CI, as the Windows release of the game uses MSVC. vnet at `6f89282` compiles there without changes or warnings, see [Outcome of step 4](#outcome-of-step-4).

**Useful, each its own vnet brief**

- A higher rate limit for the room's creator only.
- A host that can take its room back after a drop, by a secret.
- Join and leave notices.

### Before vnet could replace WebRTC

Option B becomes reasonable only when vnet has all of these:

1. WebRTC in native builds. That brings back a library such as libdatachannel, so the dependency saving shrinks.
2. A listening mode that browsers can reach without signalling.
3. The real address of each member, told to the host. That changes what players reveal to each other and needs its own decision.
4. A way to look up and query rooms.

That is roughly what `WebRtc.cpp` already does, so there is no strong case for it at the moment.

## Tests

- **Unit** (`Tests/Src`): room names (case, length, alphabet, `.room` never reaching DNS or the domain rules), URL parsing, stand-in addresses, bans by id for room players.
- **The host in one process with a small relay in the test:** a map change that keeps the code, a player from a new address, the rate cap. Login with 5% loss and 80 ms delay is in the check with a real relay.
- **Packing:** a compile-time or start-up check that the game and vnet agree on `sizeof(vnet_config)`.
- **Against a real relay:** native host with a native client; a game thread stalled for 20 s keeps its room.
- **Existing tests** pass unchanged, with `UT_VNET` on and off.
- **By hand** (needs the game content): web host with web and native clients, native host with a web client, a one-hour game over several maps, one player on a mobile network.

## Acceptance criteria

- With `UT_VNET=OFF` the build has no trace of vnet. With it on and no relay set, the game behaves as before.
- A native and a web player join a web-hosted game by code, with the web master unreachable.
- The code still works after three map changes and after 45 minutes with nobody in the room.
- An 8-player game shows no frames dropped by the relay's rate limit (`rate_limited` in its `/stats`).
- UDP, retail and WebRTC joins work as before.

## Risks

- **Slower than today for native hosts.** Every packet takes the detour through the relay. Put the relay near the players.
- **WebSocket fallback.** Where neither WebTransport nor a direct path works, packets travel over TCP and one loss delays everything behind it. Playable at low loss, poor on bad Wi-Fi.
- **Another transport to maintain,** in code that changes upstream. Keeping it in its own files limits conflicts.
- **Safari is untested** in vnet; the game's web page does not list it as supported either.

## Decisions

Settled by the user on 24 Dec 2026. Do not reopen them while implementing; if one turns out to be wrong, stop and ask.

1. **Rooms are added as a third transport** (option C). UDP and WebRTC stay as they are.
2. **Room size:** 33 members, for 32 players and the host. It is one cap for the whole relay.
3. **Direct paths between browsers are on by default,** with a menu setting to turn them off.
4. **A link or code cannot name a relay.** Otherwise anyone could make a page that connects players to a server of their choosing.
5. **This fork first.** Nothing goes upstream from this work as it is: upstream wants an issue before any new feature, wants AI use disclosed, and accepts neither AI co-author trailers nor AI-written pull request text (`CONTRIBUTING.md`).

6. **The relay is private** (27 Dec 2026). The user runs one for friends, and there is no public one. So public releases have no rooms, and the address is set where the game is deployed.
