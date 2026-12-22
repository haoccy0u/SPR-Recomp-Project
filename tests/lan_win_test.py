"""Run isolated Windows LDN and guest socket tests on this PC, without game files.

python tests/lan_win_test.py --cc path/to/clang.exe
Add --uu-local to bind the active UU adapter's own address instead of loopback.
"""
import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import queue
import secrets
import shutil
import socket
import subprocess
import threading

ROOT = Path(__file__).resolve().parents[1]


class Player:
    def __init__(self, stack, exe, port, key, name, host=False):
        self.name = name
        self.proc = subprocess.Popen(
            [exe, "host" if host else "guest", str(port), name],
            env=dict(os.environ, LAN_TEST_INVITE=key),
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        stack.callback(self.stop)
        self.replies = queue.Queue()
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()
        self.check("startup")

    def read(self):
        for line in self.proc.stdout:
            self.replies.put(line.strip())
        self.replies.put("exit")

    def check(self, cmd):
        try:
            reply = self.replies.get(timeout=14)
        except queue.Empty as e:
            raise TimeoutError(f"{self.name} hung on {cmd}") from e
        if reply != "ok":
            raise RuntimeError(f"{self.name} failed on {cmd} ({reply})")

    def __call__(self, *commands):
        for cmd in commands:
            self.proc.stdin.write(cmd + "\n")
            self.proc.stdin.flush()
            self.check(cmd)

    def stop(self):
        if self.proc.poll() is None:
            try:
                self.proc.stdin.write("exit\n")
                self.proc.stdin.close()
                self.proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
                raise
            if self.proc.returncode:
                raise RuntimeError(f"{self.name} failed during shutdown")
        self.reader.join(timeout=1)
        self.proc.stdout.close()
        self.proc.stdin.close()


def run(exe):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    key = secrets.token_hex(16)
    with ExitStack() as stack:
        def player(name, invitation=key):
            return Player(stack, exe, port, invitation, name, host=name == "host")

        host = player("host")
        a = player("a")
        a("check 0")
        host("create", "members 1 0")
        outsider = player("outsider", secrets.token_hex(16))
        outsider("scan 0", "check -1")
        a("check 1")
        b, c, extra = (player(n) for n in ("b", "c", "extra"))
        a("scan 3", "scan 4", "scan 1", "join 1", "join 2", "join 3")
        host("policy 1")
        a("join 5")
        host("policy 0")
        a("join", "members 2 1")
        b("scan 1", "join")
        c("scan 1", "join")
        extra("check 4", "scan 1", "join 4")
        print("PASS authenticated host checks before recruitment, in room, at capacity and with a wrong key")
        for i, p in enumerate([host, a, b, c]):
            p(f"members 4 {i}", "send -1 1")
        print("PASS invitation, room filters, admission policy, versions and four-player limit")
        for src, sender in enumerate([host, a, b, c]):
            for dst, receiver in enumerate([host, a, b, c]):
                if sender is receiver:
                    continue
                tag = 10 * src + dst
                sender(f"send {dst} {tag}")
                receiver(f"receive {src} {tag}")
        b("send 255 88", "receive -1")
        for p in (host, a, c):
            p("receive 2 88")
        host("send 255 91", "receive -1")
        for p in (a, b, c):
            p("receive 0 91")
        for i in range(64):
            a(f"send 3 {i}")
        for i in range(64):
            c(f"receive 1 {i}")
        print("PASS 12 directed routes, broadcast, queue order, eventfd, select, poll and recvfrom")
        host("kick 2")
        b("reason 5")
        a("members 3 1")
        extra("join", "members 4 2", "leave")
        b("scan 1", "join", "members 4 2")
        host("close")
        for p in (a, b, c):
            p("reason 3", "reset")
        host("reset", "create 1")
        a("scan 0", "scan 2", "join 6", "members 2 1")
        host("send 1 53")
        a("receive 0 53")
        print("PASS disconnect, slot reuse, teardown, reinitialization and private rooms")
        host.proc.kill()  # Only this fixture's own process. Simulate loss with no leave packet.
        host.proc.wait(timeout=2)
        a("reason 6")
        print("PASS abrupt host loss and heartbeat timeout")


def run_menu(exe, menu):
    with ExitStack() as stack:
        key = secrets.token_hex(16)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        Player(stack, exe, port, key, "host", host=True)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
            probe.bind(("127.0.0.1", 0))
            other = probe.getsockname()[1]
        subprocess.run([menu, str(other), str(port)], env=dict(os.environ, LAN_TEST_INVITE=key),
                       check=True, timeout=25)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--uu-local", action="store_true", help="test locally on the active UU cloud LAN address")
    parser.add_argument("--cc", default=os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc"))
    args = parser.parse_args()
    if os.name != "nt" or not args.cc:
        parser.error("use a Windows C compiler, for example the bundled LLVM-MinGW clang.exe")
    out = ROOT / "build/tests/lan"
    out.mkdir(parents=True, exist_ok=True)
    exe = out / ("probe-uu.exe" if args.uu_local else "probe.exe")
    if args.uu_local:
        os.environ["LAN_FIXTURE_UU"] = "1"
    else:
        os.environ.pop("LAN_FIXTURE_UU", None)
    sources = [f"runtime/lan_{n}_win.c" for n in ("wire", "room", "socket", "adapter", "invite")]

    def compile_test(src, target):
        subprocess.run([args.cc, "-std=gnu11", "-D_WIN32_WINNT=0x0A00", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-Iruntime", src, *sources, "-lws2_32", "-liphlpapi", "-lbcrypt", "-o", target],
                       cwd=ROOT, check=True)

    compile_test("tests/lan_win.c", exe)
    if not args.uu_local:
        menu = out / "menu.exe"
        compile_test("tests/lan_menu_win.c", menu)
        run_menu(exe, menu)
    run(exe)


if __name__ == "__main__":
    main()
