#!/usr/bin/env python3
"""Host-side HTTP relay for ttlOS Browser (YouTube/video frames + chatroom).

Usage:
  python tools/youtube_relay.py                 # animated test stream + chat
  python tools/youtube_relay.py <youtube_url>   # stream YouTube via yt-dlp + ffmpeg
"""

import glob
import http.server
import math
import os
import shutil
import socket
import subprocess
import sys
import threading
import time
import urllib.parse

WIDTH = 80
HEIGHT = 60
FRAME_BYTES = WIDTH * HEIGHT * 4

latest_frame = bytearray(FRAME_BYTES)
frame_lock = threading.Lock()
chat_messages = [
    "[relay] Connected to host relay (10.0.2.2:18080)",
    "[relay] Send messages from ttlOS or curl!",
]


def generate_test_frames():
    t = 0
    while True:
        buf = bytearray(FRAME_BYTES)
        for y in range(HEIGHT):
            for x in range(WIDTH):
                r = int(127 + 127 * math.sin((x + t * 2) * 0.06)) & 0xFF
                g = int(127 + 127 * math.sin((y + t) * 0.07)) & 0xFF
                b = int(127 + 127 * math.cos((x + y - t * 2) * 0.05)) & 0xFF
                off = (y * WIDTH + x) * 4
                buf[off] = b
                buf[off + 1] = g
                buf[off + 2] = r
                buf[off + 3] = 0xFF
        with frame_lock:
            latest_frame[:] = buf
        t += 1
        time.sleep(1.0 / 20.0)


def find_tool(name: str):
    found = shutil.which(name)
    if found:
        return found
    local = os.environ.get("LOCALAPPDATA", "")
    if local:
        for pattern in (
            os.path.join(local, "Microsoft", "WinGet", "Links", f"{name}.exe"),
            os.path.join(local, "Microsoft", "WinGet", "Packages", "**", f"{name}.exe"),
        ):
            matches = glob.glob(pattern, recursive=True)
            if matches:
                return matches[0]
    return None


def stream_youtube(url: str):
    yt_dlp = find_tool("yt-dlp")
    ffmpeg = find_tool("ffmpeg")
    if not yt_dlp or not ffmpeg:
        print("yt-dlp or ffmpeg not found; falling back to generated stream.")
        generate_test_frames()
        return

    print(f"Using yt-dlp: {yt_dlp}")
    print(f"Using ffmpeg: {ffmpeg}")
    try:
        stream_url = subprocess.check_output(
            [
                yt_dlp,
                "--extractor-args",
                "youtube:player_client=android",
                "-f",
                "18/b/best",
                "-g",
                url,
            ],
            text=True,
        ).strip().splitlines()[0]
    except Exception as exc:
        print(f"yt-dlp failed ({exc}); falling back to generated stream.")
        generate_test_frames()
        return

    proc = subprocess.Popen(
        [
            ffmpeg,
            "-re",
            "-i",
            stream_url,
            "-vf",
            f"scale={WIDTH}:{HEIGHT}",
            "-pix_fmt",
            "bgra",
            "-f",
            "rawvideo",
            "-",
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
    )
    announced = False
    while True:
        buf = bytearray()
        while len(buf) < FRAME_BYTES:
            part = proc.stdout.read(FRAME_BYTES - len(buf))
            if not part:
                break
            buf.extend(part)
        if len(buf) < FRAME_BYTES:
            break
        with frame_lock:
            latest_frame[:] = buf
        if not announced and any(buf[i] != 0 for i in range(0, FRAME_BYTES, 4)):
            print("YouTube video stream active!")
            announced = True


class RelayHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path == "/frame.raw":
            with frame_lock:
                data = bytes(latest_frame)
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(data)
        elif parsed.path == "/chat":
            qs = urllib.parse.parse_qs(parsed.query)
            if "msg" in qs and qs["msg"]:
                chat_messages.append(qs["msg"][0][:75])
                if len(chat_messages) > 8:
                    del chat_messages[0]
            body = "\n".join(chat_messages).encode("utf-8", errors="replace")
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)
        else:
            body = (
                "<h1>ttlOS Host Relay</h1>"
                "<p>Endpoints: /frame.raw (160x120 BGRA) and /chat</p>"
            ).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

    def log_message(self, format, *args):
        return


class RelayServer(http.server.ThreadingHTTPServer):
    allow_reuse_address = os.name != "nt"


def free_port_windows(port: int):
    if os.name != "nt":
        return
    try:
        out = subprocess.check_output(["netstat", "-ano"], text=True, stderr=subprocess.DEVNULL)
        for line in out.splitlines():
            if f"127.0.0.1:{port}" in line and "LISTENING" in line:
                pid = line.strip().split()[-1]
                if pid.isdigit() and int(pid) != os.getpid():
                    subprocess.run(["taskkill", "/F", "/PID", pid], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except Exception:
        pass


def main():
    target = sys.argv[1] if len(sys.argv) > 1 else None
    free_port_windows(18080)
    worker = threading.Thread(
        target=stream_youtube if target else generate_test_frames,
        args=(target,) if target else (),
        daemon=True,
    )
    worker.start()
    for _ in range(10):
        try:
            server = RelayServer(("127.0.0.1", 18080), RelayHandler)
            break
        except OSError:
            time.sleep(0.5)
    else:
        server = RelayServer(("127.0.0.1", 18080), RelayHandler)
    print("ttlOS relay listening on http://127.0.0.1:18080 (QEMU: 10.0.2.2:18080)")
    server.serve_forever()


if __name__ == "__main__":
    main()
