"""Serve just the browser build on loopback, with isolation for WebAssembly threads."""
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import os


class Handler(SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


if __name__ == "__main__":
    os.chdir(Path(__file__).resolve().parents[1] / "build-web" / "site")
    with ThreadingHTTPServer(("127.0.0.1", 8080), Handler) as server:
        print("PocketTracker: http://127.0.0.1:8080/", flush=True)
        server.serve_forever()
