#!/usr/bin/env python3
"""Deterministic local HTTP fixture server for prepare_archive_deps regression tests."""

import argparse
import http.server
import pathlib
import sys
import threading


def make_html_12189() -> bytes:
    prefix = b"<!DOCTYPE html><html><head><title>503 Mirror Error</title></head><body><h1>Temporary Mirror Interstitial</h1>"
    suffix = b"</body></html>"
    fill_len = 12189 - len(prefix) - len(suffix)
    return prefix + (b"x" * fill_len) + suffix


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--port-file", required=True)
    parser.add_argument("--req-log", required=True)
    parser.add_argument("--good-zlib", required=True)
    parser.add_argument("--wrong-hash-xz", required=True)
    args = parser.parse_args()

    good_bytes = pathlib.Path(args.good_zlib).read_bytes()
    partial_12k_bytes = good_bytes[:12189]
    corrupt_xz_body_bytes = b"\xfd7zXZ\x00" + (b"CORRUPT_XZ_PAYLOAD_" * 16) + b"YZ"
    wrong_bytes = pathlib.Path(args.wrong_hash_xz).read_bytes()
    html_12k_bytes = make_html_12189()
    req_log = pathlib.Path(args.req_log)

    lock = threading.Lock()
    state = {"seq": 0, "counts": {}}

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, format, *a):
            return

        def do_GET(self):
            if self.path == "/__healthz":
                self._send(200, "text/plain", b"OK\n")
                return

            with lock:
                state["seq"] += 1
                seq = state["seq"]
                cnt = state["counts"].get(self.path, 0) + 1
                state["counts"][self.path] = cnt
                with req_log.open("a", encoding="utf-8") as fh:
                    fh.write(f"{seq} {self.path}\n")

            if self.path == "/good/zlib-1.4.tar.xz":
                self._send(200, "application/x-xz", good_bytes)
            elif self.path == "/html200/zlib-1.4.tar.xz":
                self._send(200, "text/html; charset=utf-8", html_12k_bytes)
            elif self.path == "/partial12k/zlib-1.4.tar.xz":
                self._send(200, "application/x-xz", partial_12k_bytes)
            elif self.path == "/corrupt_xz_body/zlib-1.4.tar.xz":
                self._send(200, "application/x-xz", corrupt_xz_body_bytes)
            elif self.path == "/wronghash/zlib-1.4.tar.xz":
                self._send(200, "application/x-xz", wrong_bytes)
            elif self.path == "/http500/zlib-1.4.tar.xz":
                self._send(500, "text/plain", b"Internal Server Error\n")
            elif self.path == "/flaky_html_then_good/zlib-1.4.tar.xz":
                if cnt == 1:
                    self._send(200, "text/html; charset=utf-8", html_12k_bytes)
                else:
                    self._send(200, "application/x-xz", good_bytes)
            elif self.path == "/flaky_500_then_good/zlib-1.4.tar.xz":
                if cnt == 1:
                    self._send(500, "text/plain", b"Transient 500\n")
                else:
                    self._send(200, "application/x-xz", good_bytes)
            else:
                self._send(404, "text/plain", b"Not Found\n")

        def _send(self, code: int, ctype: str, body: bytes):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port_file = pathlib.Path(args.port_file)
    tmp_port = port_file.with_suffix(".tmp")
    tmp_port.write_text(str(server.server_address[1]), encoding="utf-8")
    tmp_port.replace(port_file)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
