#!/usr/bin/env python3
import base64
import http.server
import ssl
import struct
import sys
import urllib.parse

CERT = sys.argv[1]
KEY = sys.argv[2]
PORT = int(sys.argv[3])


def build_response(query):
    if len(query) < 12:
        return None
    tid = query[0:2]
    off = 12
    while off < len(query) and query[off] != 0:
        off += 1 + query[off]
    off += 1
    qend = off + 4
    if qend > len(query):
        return None
    question = query[12:qend]
    qtype = struct.unpack("!H", query[off:off + 2])[0]
    if qtype == 1:
        header = tid + struct.pack("!HHHHH", 0x8180, 1, 1, 0, 0)
        answer = b"\xc0\x0c" + struct.pack("!HHIH", 1, 1, 60, 4) + bytes([127, 0, 0, 1])
        return header + question + answer
    header = tid + struct.pack("!HHHHH", 0x8180, 1, 0, 0, 0)
    return header + question


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def send_dns(self, body, chunked=False):
        resp = build_response(body)
        if resp is None:
            self.send_error(400)
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/dns-message")
        if chunked:
            self.send_header("Transfer-Encoding", "chunked")
        else:
            self.send_header("Content-Length", str(len(resp)))
        self.send_header("Connection", "close")
        self.end_headers()
        if chunked:
            mid = len(resp) // 2
            for part in (resp[:mid], resp[mid:]):
                if part:
                    self.wfile.write(f"{len(part):x}\r\n".encode() + part + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
        else:
            self.wfile.write(resp)
        self.close_connection = True

    def do_POST(self):
        if self.path not in ("/dns-query", "/dns-query-chunked"):
            self.send_error(404)
            return
        n = int(self.headers.get("Content-Length", "0"))
        self.send_dns(self.rfile.read(n), self.path.endswith("-chunked"))

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path not in ("/dns-query", "/dns-query-chunked"):
            self.send_error(404)
            return
        q = urllib.parse.parse_qs(parsed.query).get("dns", [""])[0]
        try:
            body = base64.urlsafe_b64decode(q + "=" * (-len(q) % 4))
        except Exception:
            self.send_error(400)
            return
        self.send_dns(body, parsed.path.endswith("-chunked"))


ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(CERT, KEY)
httpd = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
httpd.socket = ctx.wrap_socket(httpd.socket, server_side=True)
httpd.serve_forever()
