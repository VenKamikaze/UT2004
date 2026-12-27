#!/usr/bin/env python3
"""Plays a game in a room on a real vnet relay: a headless server, and the game client drawing offscreen.

The client joins by the room's code over a link with loss and delay, follows a map change, then freezes until the relay
has dropped it and has to come back to the same game. Run from the folder of the binaries after Tools/TestIni.cmake.
"""
import argparse
import json
import os
import re
import select
import signal
import socket
import subprocess
import sys
import threading
import time
import urllib.request

RUNNING = []
CLEANUP = []


def free_port(kind):
    with socket.socket(socket.AF_INET, kind) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Process:
    """A process whose output is kept, so that a step can wait for a line."""

    def __init__(self, name, command, env=None):
        self.name, self.lines, self.seen = name, [], 0
        self.process = subprocess.Popen(command, env=dict(os.environ, **(env or {})), stdin=subprocess.DEVNULL,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        RUNNING.append(self)
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.process.stdout:
            self.lines.append(line.rstrip())

    def wait_for(self, pattern, seconds):
        """The first match after the one the last call found."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            while self.seen < len(self.lines):
                self.seen += 1
                match = re.search(pattern, self.lines[self.seen - 1])
                if match:
                    print(f"{self.name}: {self.lines[self.seen - 1]}", flush=True)
                    return match
            if self.process.poll() is not None:
                fail(f"{self.name} exited with {self.process.returncode}")
            time.sleep(0.05)
        fail(f"{self.name} did not print '{pattern}' in {seconds} seconds")


def fail(text):
    for p in RUNNING:
        print(f"---- {p.name}\n" + "\n".join(p.lines[-60:]))
    print("FAILED:", text)
    stop()
    sys.exit(1)


def stop():
    for p in reversed(RUNNING):
        if p.process.poll() is None:
            p.process.send_signal(signal.SIGCONT)
            p.process.kill()
            p.process.wait()
    for name in CLEANUP:
        if os.path.exists(name):
            os.remove(name)


def wait_until(what, seconds, done):
    end = time.monotonic() + seconds
    while not done():
        if time.monotonic() > end:
            fail(f"waited {seconds} seconds for {what}")
        time.sleep(0.1)


def get(port, path):
    # Never through a proxy
    with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(f"http://127.0.0.1:{port}{path}", timeout=5) as f:
        return json.load(f)


def counters(port):
    return get(port, "/stats")


def host_packets(port):
    return counters(port)["data_forwarded"]


def keep_alive(s, frame):
    try:
        while True:
            s.send(frame)
            time.sleep(1)
    except OSError:
        pass


def join_room(udp, code):
    """Takes the lowest free place in the room, as vnet's doco/relay-protocol.md describes."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(5)
    s.connect(("127.0.0.1", udp))
    nonce, cookie = os.urandom(8), bytes(16)
    for _ in range(3):
        s.send((b"\x02\x01" + nonce + code.encode() + cookie).ljust(64, b"\0"))
        reply = s.recv(2048)
        if reply[0] == 0x81:
            threading.Thread(target=keep_alive, args=(s, b"\x04" + reply[14:30]), daemon=True).start()
            return s
        if reply[0] != 0x07:
            break
        cookie = reply[10:26]
    fail(f"could not join the room: {reply.hex()}")


class Link:
    """The client's way to the relay, which can be cut."""

    def __init__(self, udp):
        self.up, self.client = True, None
        self.near = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.near.bind(("127.0.0.1", 0))
        self.far = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.far.connect(("127.0.0.1", udp))
        self.port = self.near.getsockname()[1]
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        while True:
            for s in select.select([self.near, self.far], [], [])[0]:
                try:
                    data, sender = s.recvfrom(2048)
                    if s is self.near:
                        self.client = sender
                    if self.up and s is self.near:
                        self.far.send(data)
                    elif self.up:
                        self.near.sendto(data, self.client)
                except OSError:
                    pass


def write_ini(name, udp):
    with open("Smoke.ini", encoding="utf-8", errors="surrogateescape") as f:
        text = f.read()
    text = re.sub(r"(?m)^RoomRelayUdp=.*$", f"RoomRelayUdp=127.0.0.1:{udp}", text)
    text = text.replace("RoomListed=False", "RoomListed=True")
    # The lines the steps wait for
    text = re.sub(r"(?m)^Suppress=DevNet\s*$", "", text)
    with open(name, "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write(text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--relay", required=True, help="the vnet-relay binary")
    parser.add_argument("--ucc", default="./ucc-bin")
    parser.add_argument("--client", default="./ut2004-bin")
    parser.add_argument("--impair", default="lat=40,jit=5,loss=5", help="VNET_IMPAIR of the server and the client, for what each sends")
    parser.add_argument("--outage", type=int, default=0, help="cut the client's network for these seconds in place of freezing it")
    args = parser.parse_args()

    udp, stats, http = free_port(socket.SOCK_DGRAM), free_port(socket.SOCK_STREAM), free_port(socket.SOCK_STREAM)
    # Several can run at once
    host_ini, client_ini, client_log = f"RoomHost{udp}.ini", f"RoomClient{udp}.ini", f"RoomClient{udp}.log"
    CLEANUP.extend([host_ini, client_ini, client_log])
    write_ini(host_ini, udp)
    link = Link(udp)
    write_ini(client_ini, link.port)
    # A member is dropped sooner than after the usual 15 seconds, which the freeze below has to outlast
    Process("relay", [args.relay, "-v", "-udp", f"127.0.0.1:{udp}", "-http", f"127.0.0.1:{http}", "-rooms", "-stats", f"127.0.0.1:{stats}", "-max-members", "33",
                      "-client-pps", "4000", "-client-bps", "2500000", "-session-timeout", "4s", "-keepalive", "1s"])
    host = Process("host", [args.ucc, "server", "DM-Rankin?game=XGame.xDeathMatch?MinPlayers=4?GoalScore=1?QuickStart=true?Room",
                            "-INI=" + host_ini, "-USERINI=SmokeUser.ini", "-nohomedir", "-multihome=127.0.0.1", f"-PORT={free_port(socket.SOCK_DGRAM)}"],
                   {"VNET_IMPAIR": args.impair + ",seed=1"})
    code = host.wait_for(r"players join with open (\w{6}\.room)", 40)[1]
    client = Process("client", [args.client, code, "-INI=" + client_ini, "-USERINI=SmokeUser.ini", "-nohomedir", "-LOG=" + client_log, "-hidden"],
                     {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "ALSOFT_DRIVERS": "null", "VNET_IMPAIR": args.impair + ",seed=2"})

    host.wait_for(r"Room connection from 0\.", 40)
    host.wait_for(r"Join succeeded", 60)
    print("joined", flush=True)

    # The host asked to be on the relay's page, and is no player itself
    def listed():
        rooms = get(http, "/rooms.json")["rooms"]
        return rooms and rooms[0]["players"] == 1 and rooms[0].get("info")
    wait_until("the relay to list the room", 10, listed)
    room = get(http, "/rooms.json")["rooms"][0]
    if room["code"].lower() != code[:6] or room["game"] != "UT2004" or room["info"] != "DM-Rankin, DeathMatch" or not room["max_players"]:
        fail(f"the relay lists {room}")
    print("listed on the relay's page", flush=True)

    # One kill ends the match and the server goes to its next map. The bots take over a minute for it now and then.
    host.wait_for(r"Server switch level", 180)
    again = host.wait_for(r"players join with open (\w{6}\.room)", 40)[1]
    if again != code:
        fail(f"the map change made another room, {again} after {code}")
    host.wait_for(r"Join succeeded", 60)
    print("followed the map change", flush=True)

    # As a laptop that sleeps does. Someone else takes the player's place meanwhile, so it comes back with another address
    # and only its secret tells the server who it is.
    if args.outage:
        # The engine's timeout is far longer until the player has settled in
        time.sleep(12)
        link.up = False
    else:
        client.process.send_signal(signal.SIGSTOP)
    wait_until("the relay to drop the client", 15, lambda: counters(stats)["sessions"] == 1)
    other = join_room(udp, code[:6].upper())
    if args.outage:
        time.sleep(args.outage)
        link.up = True
    else:
        client.process.send_signal(signal.SIGCONT)
    # After more than half a minute the client has given its connection up and logs in again
    host.wait_for(r"Player 0\.\S+ is now member 3|Join succeeded", 60)
    received = host_packets(stats)
    wait_until("the game to go on", 10, lambda: host_packets(stats) > received + 100)
    other.close()
    print("came back after losing the room", flush=True)

    seen = counters(stats)
    print("relay:", {k: v for k, v in seen.items() if v and not isinstance(v, (dict, list))})
    if seen["rate_limited"]:
        fail("the relay dropped packets over its rate limit")
    for p in (host, client):
        if p.process.poll() is not None:
            fail(f"{p.name} exited with {p.process.returncode}")
    stop()
    print("PASSED")


if __name__ == "__main__":
    main()
