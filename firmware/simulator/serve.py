"""Serves the web interface against a simulated Furby, to try it out or to work on it.

pio run --project-dir firmware -e simulator && python firmware/simulator/serve.py [port]
"""

import http.server
import json
import sys

from furby_sim import FIRMWARE, FurbySim


class Handler(http.server.BaseHTTPRequestHandler):
    """The page from disk, everything else from the simulator."""

    sim: FurbySim

    def answer(self):
        """Handle a request of any method."""
        if self.command == "GET" and self.path == "/":
            status, kind = 200, "text/html; charset=utf-8"
            content = (FIRMWARE / "web/index.html").read_bytes()
        else:
            size = int(self.headers.get("Content-Length", 0))
            body = self.rfile.read(size).decode()
            status, result = self.sim.web(self.command, self.path, body)
            kind, content = "application/json", json.dumps(result).encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(content)))
        self.end_headers()
        self.wfile.write(content)

    do_GET = do_POST = do_PUT = do_DELETE = answer

    def log_message(self, *_):
        """Stay quiet."""


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    Handler.sim = FurbySim()
    print(f"http://localhost:{port}/, Wyoming on port {Handler.sim.port}")
    http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
