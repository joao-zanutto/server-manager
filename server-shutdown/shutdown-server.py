#!/usr/bin/env python3
import http.server
import subprocess
import signal
import sys

PORT = 8007

class ShutdownHandler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        subprocess.run(["systemctl", "poweroff"], capture_output=True)
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b"Shutting down")
        sys.stdout.flush()

    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.end_headers()
        self.wfile.write(b"OK")
        sys.stdout.flush()

    def log_message(self, format, *args):
        print(f"[{self.log_date_time_string()}] {args[0]} {args[1]} {args[2]}")

if __name__ == "__main__":
    server = http.server.HTTPServer(("0.0.0.0", PORT), ShutdownHandler)
    print(f"Shutdown server listening on port {PORT}")
    signal.signal(signal.SIGINT, lambda s, f: sys.exit(0))
    server.serve_forever()
