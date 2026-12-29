"""Offline test fixture. No game or external service is contacted."""
import gzip
import http.server
import os
import pathlib
import subprocess
import sys
import threading
import time
import urllib.parse


class Server(http.server.ThreadingHTTPServer):
    request_queue_size = 64
    active = peak = 0
    lock = threading.Lock()
    clients = set()
    requests = 0
    starts = []
    attempts = []


class File(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def handle(self):
        try:
            super().handle()
        except (ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
            pass

    def log_message(self, *args):
        pass

    def do_GET(self):
        path = urllib.parse.urlsplit(self.path)
        args = urllib.parse.parse_qs(path.query)
        if self.headers.get('User-Agent') != 'SAMP/0.3' or self.headers.get('Cookie'):
            self.send_error(403)
            return
        if path.path in ('/429', '/302'):
            self.send_response(int(path.path[1:]))
            self.send_header('Location', '/unexpected')
            self.send_header('Retry-After', '2')
            self.send_header('Content-Length', '0')
            self.end_headers()
            return

        test = path.path == '/asset'
        reject = False
        if test:
            with Server.lock:
                Server.clients.add(self.client_address)
                Server.requests += 1
                Server.starts.append(time.monotonic())
                if 'FASTDL_TEST_RATE' in os.environ and args['byte'] == ['6'] and args['size'] == ['8302']:
                    reject = not Server.attempts or os.getenv('FASTDL_TEST_RATE') == 'fail'
                    Server.attempts.append(time.monotonic())
                Server.active += 1
                Server.peak = max(Server.active, Server.peak)
        try:
            if test:
                time.sleep(.65)
            if reject:
                self.send_response(503 if os.getenv('FASTDL_TEST_RATE') == 'fail' else 429)
                self.send_header('Retry-After', '2')
                self.send_header('Content-Length', '0')
                self.end_headers()
                return
            body = bytes([int(args.get('byte', [123])[0])]) * int(args.get('size', [31])[0])
            self.send_response(200)
            if path.path == '/gzip':
                body = gzip.compress(body)
                self.send_header('Content-Encoding', 'gzip')
            self.send_header('Set-Cookie', 'notneeded=1')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except (ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
            pass
        finally:
            if test:
                with Server.lock:
                    Server.active -= 1


if __name__ == '__main__':
    with Server(('127.0.0.1', 0), File) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        cmd = [str(pathlib.Path(sys.argv[1]).resolve()), str(server.server_port), *sys.argv[2:]]
        try:
            rc = subprocess.run(cmd, timeout=50).returncode
        finally:
            server.shutdown()
        print(f'HTTP jobs={Server.requests} connections={len(Server.clients)} peak={Server.peak}')
        if rc:
            sys.exit(1)
        long_queue = 'FASTDL_TEST_LONG' in os.environ
        extra = int('FASTDL_TEST_RATE' in os.environ)
        assert Server.requests == (600 if long_queue else 200) + extra, 'Incorrect download count'
        assert (32 if long_queue else 6) < Server.peak <= 64, 'Incorrect concurrency'
        assert len(Server.clients) < Server.requests // 2, 'No connection reuse'
        if 'FASTDL_TEST_RATE' in os.environ:
            gap = max(b - a for a, b in zip(Server.starts, Server.starts[1:]))
            assert len(Server.attempts) == 2, 'Expected one retry'
            assert gap >= 1.9 and Server.attempts[1] - Server.attempts[0] >= 2.55, 'Ignored Retry-After'
            print(f'PASS: one retry, HTTP start gap {gap:.2f} s with Retry-After=2')
