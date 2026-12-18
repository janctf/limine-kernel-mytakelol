#!/usr/bin/env python3
"""Host-side HTTP relay for ttlOS Browser (YouTube/video frames + chatroom).

Usage:
  python tools/youtube_relay.py                 # animated test stream + chat
  python tools/youtube_relay.py <youtube_url>   # stream YouTube via yt-dlp + ffmpeg
"""

import http.server
import math
import shutil
import subprocess
import sys
import threading
import time
import urllib.parse

WIDTH = 160
HEIGHT = 120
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


def stream_youtube(url: str):
    yt_dlp = shutil.which("yt-dlp")
    ffmpeg = shutil.which("ffmpeg")
    if not yt_dlp or not ffmpeg:
        print("yt-dlp or ffmpeg not found; falling back to generated stream.")
        generate_test_frames()
        return

    stream_url = subprocess.check_output(
        [yt_dlp, "-f", "best[height<=360]/best", "-g", url],
        text=True,
    ).strip().splitlines()[0]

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
    while True:
        chunk = proc.stdout.read(FRAME_BYTES)
        if not chunk or len(chunk) < FRAME_BYTES:
            break
        with frame_lock:
            latest_frame[:] = chunk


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


def main():
    target = sys.argv[1] if len(sys.argv) > 1 else None
    worker = threading.Thread(
        target=stream_youtube if target else generate_test_frames,
        args=(target,) if target else (),
        daemon=True,
    )
    worker.start()
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 18080), RelayHandler)
    print("ttlOS relay listening on http://127.0.0.1:18080 (QEMU: 10.0.2.2:18080)")
    server.serve_forever()


if __name__ == "__main__":
    main()
