"""Owner-only alpha economy adapter. No SSH and no public raw economy API."""
import ssl
import time
import gzip
import hashlib
import subprocess
import sys
from functools import lru_cache
import argparse
import hmac
import http.client
import json
import os
from pathlib import Path
import queue
import re
import secrets
import socket
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

READS = ("/campaign-starts", "/status", "/livez", "/readyz")
COMMAND = "/v1/commands"
MAX_BODY = 16 << 20
MAX_REPLY = 128 << 20


def universe_read(path):
    return bool(re.fullmatch(r"/v1/universe(?:[?]catalogVersion=fv1-[0-9]{1,20}|/catalog(?:/index|/[0-9a-f]{16}(?:,[0-9a-f]{16}){0,11})?|/systems/[A-Za-z0-9_-]{1,96})?", path))



@lru_cache(maxsize=1)
def base_hash(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def restore_patch(folder, body, digest):
    # The optional Windows dependency is installed only in the operator profile.
    packages = str(folder / "packages")
    if packages not in sys.path:
        sys.path.append(packages)
    import zstandard as zstd
    size = zstd.frame_content_size(body)
    if size < 1 or size > MAX_REPLY:
        raise ValueError("Invalid patch size")
    dictionary = zstd.ZstdCompressionDict((folder/"base.json").read_bytes(), dict_type=zstd.DICT_TYPE_RAWCONTENT)
    raw = zstd.ZstdDecompressor(dict_data=dictionary, max_window_size=1 << 19).decompress(body, max_output_size=MAX_REPLY)
    if hashlib.sha256(raw).hexdigest() != digest:
        raise ValueError("Projection integrity check failed")
    return raw


def context(folder, server):
    own, peer = ("server", "client") if server else ("client", "server")
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER if server else ssl.PROTOCOL_TLS_CLIENT)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.load_cert_chain(folder / (own + ".crt"), folder / (own + ".key"))
    ctx.load_verify_locations(cafile=str(folder / (peer + ".crt")))
    ctx.verify_flags |= ssl.VERIFY_X509_PARTIAL_CHAIN
    ctx.verify_mode = ssl.CERT_REQUIRED
    ctx.directory = folder
    return ctx


class Link:
    def __init__(self, remote, expected, tls):
        self.remote, self.expected, self.tls = remote, expected, tls
        self.pool = queue.LifoQueue(4)
        for _ in range(4):
            self.pool.put(None)

    def request(self, path, data=b""):
        conn = self.pool.get(timeout=1)
        try:
            headers = {"Content-Type": "application/json"}
            if self.remote:
                if conn is not None and time.monotonic() - conn.last_used > 60:
                    conn.close()
                    conn = None
                if conn is None:
                    conn = http.client.HTTPSConnection(self.remote, 443, context=self.tls, timeout=8)
                headers["Accept-Encoding"] = "gzip"
                base = self.tls.directory / "base.json"
                if path == COMMAND and base.exists():
                    headers["X-SSW-Base"] = base_hash(base)
            else:
                conn = http.client.HTTPConnection("127.0.0.1", 17881, timeout=72)
                if path == COMMAND or universe_read(path):
                    key = Path("/var/lib/ssw-economy/live/authority.key").read_text().strip()
                    headers["Authorization"] = "Bearer " + key
            # No automatic retries. In particular a trade may already have settled.
            conn.request("POST" if path == COMMAND else "GET", path, data or None, headers)
            conn.sock.settimeout(75 if path == COMMAND else 7)
            r = conn.getresponse()
            body = r.read(MAX_REPLY + 1)
            if len(body) > MAX_REPLY:
                raise ValueError("Reply too large")
            if r.getheader("Content-Encoding") == "ssw-zstd":
                body = restore_patch(self.tls.directory, body, r.getheader("X-SSW-SHA256"))
            elif r.getheader("Content-Encoding") == "gzip":
                body = gzip.decompress(body)
            if universe_read(path) and r.status == 200:
                if json.loads(body).get("worldId") != self.expected:
                    raise ValueError("Universe world mismatch")
            if path == "/status":
                status = json.loads(body)
                if status["worldId"] != self.expected or status["protocol"] != 1 or status["server"] != "FractalEconomy":
                    raise ValueError("World mismatch")
            conn.last_used = time.monotonic()
            if not self.remote or r.will_close:
                conn.close()
                conn = None
            return r.status, body
        except Exception:
            if conn:
                conn.close()
            conn = None
            raise
        finally:
            self.pool.put(conn)


class Local(BaseHTTPRequestHandler):
    disable_nagle_algorithm = True
    protocol_version = "HTTP/1.1"
    def handle(self):
        try:
            super().handle()
        except (ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
            self.close_connection = True

    def log_message(self, *_):
        pass

    def setup(self):
        super().setup()
        self.connection.settimeout(90)

    def reply(self, code, body):
        self.send_response(code)
        if self.close_connection:
            self.send_header("Connection", "close")
        self.send_header("Content-Type", "application/json")
        if (self.server.tls and len(body) > 1048576 and self.headers.get("X-SSW-Base")
                and (self.server.tls.directory / "base.json").is_file()
                and self.headers["X-SSW-Base"] == base_hash(self.server.tls.directory/"base.json")):
            base = self.server.tls.directory / "base.json"
            digest = hashlib.sha256(body).hexdigest()
            body = subprocess.run(["/usr/bin/zstd", "-q", "-5", "--long=28",
                                   "--patch-from=" + str(base), "--stream-size=" + str(len(body)), "-c"],
                                  input=body, stdout=subprocess.PIPE, check=True, timeout=35).stdout
            self.send_header("Content-Encoding", "ssw-zstd")
            self.send_header("X-SSW-SHA256", digest)
        elif self.server.tls and len(body) > 4096 and "gzip" in self.headers.get("Accept-Encoding", ""):
            body = gzip.compress(body, compresslevel=2)
            self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            self.close_connection = True

    def handle_request(self):
        if self.headers.get("Host") != self.server.host or "Origin" in self.headers:
            return self.deny(403)
        if "Transfer-Encoding" in self.headers or len(self.headers.get_all("Content-Length", [])) > 1:
            return self.deny(400)
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if not 0 <= size <= MAX_BODY:
                return self.deny(413)
            if self.command == "POST" and self.path == COMMAND:
                if not self.server.tls and not hmac.compare_digest(self.headers.get("Authorization", ""), self.server.bearer):
                    return self.deny(403)
                data = self.rfile.read(size)
                if len(data) != size:
                    return self.deny(400)
                message = json.loads(data)
                if not isinstance(message, dict) or message.get("action") == "bootstrap_npc":
                    return self.deny(403)
                if message.get("worldId", self.server.link.expected) != self.server.link.expected:
                    return self.deny(409)
            elif self.command == "GET" and not size and universe_read(self.path):
                if not self.server.tls and not hmac.compare_digest(self.headers.get("Authorization", ""), self.server.bearer):
                    return self.deny(403)
                data = b""
            elif self.command == "GET" and not size and self.path in READS:
                data = b""
            else:
                return self.deny(404)
            start = time.monotonic()
            code, result = self.server.link.request(self.path, data)
            self.server.last_activity = time.monotonic()
            if self.server.trace:
                label = "projection" if data and message.get("action") == "npc_projection" else self.path
                with self.server.trace.open("a", encoding="ascii") as log:
                    print(int(time.time()), label, code, len(result), round(1000*(time.monotonic()-start)), file=log)
        except (http.client.HTTPException, OSError, EOFError, ValueError, KeyError, TypeError, queue.Empty):
            return self.deny(503)
        self.reply(code, result)

    def deny(self, code):
        self.close_connection = True
        self.reply(code, b'{"ok":false,"error":"Private link unavailable or request rejected"}')

    do_GET = do_POST = handle_request



class Listener(ThreadingHTTPServer):
    # Linux can restart while closed TLS connections are still in TIME_WAIT.
    allow_reuse_address = os.name == "posix"
    trace = None
    slots = threading.BoundedSemaphore(16)

    def server_bind(self):
        if os.name == "nt":
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()

    def process_request(self, request, address):
        if not self.slots.acquire(blocking=False):
            request.close()
            return
        super().process_request(request, address)

    def process_request_thread(self, request, address):
        try:
            if self.tls:
                request.settimeout(5)
                request = self.tls.wrap_socket(request, server_side=True)
            super().process_request_thread(request, address)
        except OSError:
            request.close()
        finally:
            self.slots.release()


def client_config():
    base = Path(os.environ["LOCALAPPDATA"]) / "Fractal Dev Games"
    state = base / "FractalEconomy/LocalEconomy"
    folder = base / "SSW/NL"
    expected = json.loads((state / "client-world.json").read_text(encoding="utf-8-sig"))["worldId"]
    return state, folder, expected


def enable_local(server, state, trace=None):
    secret = secrets.token_hex(32)
    server.bearer = "Bearer " + secret
    tmp = state / "authority.key.link-pending"
    tmp.write_text(secret, encoding="ascii")
    tmp.replace(state / "authority.key")
    server.trace = trace


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", action="store_true")
    parser.add_argument("--host", required=True)
    parser.add_argument("--trace", type=Path)
    parser.add_argument("--duration", type=int)
    parser.add_argument("--idle-seconds", type=int)
    args = parser.parse_args()
    if args.server:
        state = Path("/var/lib/ssw-economy/live")
        expected = (state / "economy.json.live").read_text().strip()
        folder = state.parent / "tls"
        bind = ("0.0.0.0", 443)
    else:
        state, folder, expected = client_config()
        bind = ("127.0.0.1", 18981)
    if not re.fullmatch("[0-9a-f]{64}", expected):
        raise ValueError("Missing world binding")
    tls = context(folder, args.server)
    with Listener(bind, Local) as server:
        server.tls = tls if args.server else None
        server.host = args.host if args.server else "127.0.0.1:18981"
        server.link = Link(None if args.server else args.host, expected, tls)
        if not args.server:
            _, raw = server.link.request("/status")
            status = json.loads(raw)
            if not status["npcAuthorityActive"] or not status["checkpointReady"]:
                raise ValueError("Expected an active checkpointed world")
            enable_local(server, state, args.trace)
        if args.idle_seconds and not args.server:
            # Only the launcher/client link expires. Never stop the world.
            server.last_activity = time.monotonic()
            server.timeout = 1
            while time.monotonic() - server.last_activity < args.idle_seconds:
                server.handle_request()
            return
        if args.duration:
            threading.Timer(args.duration, server.shutdown).start()
        server.serve_forever()


if __name__ == "__main__":
    main()
