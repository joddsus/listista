#!/usr/bin/env python3
"""A small local WebDAV server for tests. Nothing outside 127.0.0.1 is used.

Implements just the methods Listista's WebDAV backend needs: PROPFIND (Depth
0 or 1), GET, HEAD, PUT, MKCOL, DELETE and MOVE. Basic authentication is
checked when --user is given.
"""

import argparse
import base64
import os
import shutil
import sys
from email.utils import formatdate
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import quote, unquote, urlsplit
from xml.sax.saxutils import escape


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    root = ""
    user = ""
    password = ""

    def log_message(self, fmt, *args):
        pass

    def authorized(self):
        if not self.user:
            return True
        header = self.headers.get("Authorization", "")
        if not header.startswith("Basic "):
            self.close_connection = True
            self.send_response(401)
            self.send_header("WWW-Authenticate", 'Basic realm="listista-test"')
            self.send_header("Connection", "close")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return False
        try:
            decoded = base64.b64decode(header[6:]).decode("utf-8")
        except Exception:
            decoded = ""
        if decoded != self.user + ":" + self.password:
            self.close_connection = True
            self.send_response(401)
            self.send_header("WWW-Authenticate", 'Basic realm="listista-test"')
            self.send_header("Connection", "close")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return False
        return True

    def path_to_file(self):
        path = unquote(urlsplit(self.path).path)
        parts = [part for part in path.split("/") if part not in ("", ".", "..")]
        target = os.path.join(self.root, *parts)
        root = os.path.realpath(self.root)
        real = os.path.realpath(target)
        if real != root and not real.startswith(root + os.sep):
            return None
        return target

    def path_of(self, target):
        relative = os.path.relpath(target, self.root)
        if relative == ".":
            path = "/"
        else:
            path = "/" + relative.replace(os.sep, "/")
        directory = os.path.isdir(target)
        quoted = quote(path)
        if directory and not quoted.endswith("/"):
            quoted += "/"
        return quoted

    def send_body(self, status, body=b"", content_type=None):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(status)
        if content_type:
            self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if body and self.command != "HEAD":
            try:
                self.wfile.write(body)
            except BrokenPipeError:
                pass

    def read_body(self):
        length = int(self.headers.get("Content-Length", "0") or "0")
        return self.rfile.read(length) if length > 0 else b""

    def propfind(self, target):
        entries = [target]
        depth = self.headers.get("Depth", "1")
        if os.path.isdir(target) and depth != "0":
            try:
                names = sorted(os.listdir(target))
            except OSError:
                names = []
            entries = [target] + [os.path.join(target, name) for name in names]

        responses = []
        for entry in entries:
            href = escape(self.path_of(entry))
            if os.path.isdir(entry):
                props = "<D:resourcetype><D:collection/></D:resourcetype>"
            else:
                try:
                    size = os.path.getsize(entry)
                    modified = formatdate(os.path.getmtime(entry), usegmt=True)
                except OSError:
                    continue
                props = (
                    f"<D:resourcetype/><D:getcontentlength>{size}</D:getcontentlength>"
                    f"<D:getlastmodified>{escape(modified)}</D:getlastmodified>"
                )
            responses.append(
                "<D:response>"
                f"<D:href>{href}</D:href>"
                f"<D:propstat><D:prop>{props}</D:prop>"
                "<D:status>HTTP/1.1 200 OK</D:status></D:propstat>"
                "</D:response>"
            )
        body = (
            '<?xml version="1.0" encoding="utf-8"?>'
            '<D:multistatus xmlns:D="DAV:">' + "".join(responses) + "</D:multistatus>"
        )
        self.send_body(207, body, "application/xml; charset=utf-8")

    def do_PROPFIND(self):
        if not self.authorized():
            return
        self.read_body()
        target = self.path_to_file()
        if target is None or not os.path.exists(target):
            self.send_body(404)
            return
        self.propfind(target)

    def do_GET(self):
        if not self.authorized():
            return
        target = self.path_to_file()
        if target is None or not os.path.isfile(target):
            self.send_body(404)
            return
        try:
            with open(target, "rb") as handle:
                data = handle.read()
        except OSError:
            self.send_body(403)
            return
        self.send_body(200, data, "application/octet-stream")

    def do_HEAD(self):
        if not self.authorized():
            return
        target = self.path_to_file()
        if target is None or not os.path.isfile(target):
            self.send_body(404)
            return
        try:
            size = os.path.getsize(target)
        except OSError:
            self.send_body(403)
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(size))
        self.end_headers()

    def do_PUT(self):
        if not self.authorized():
            return
        data = self.read_body()
        target = self.path_to_file()
        if target is None:
            self.send_body(403)
            return
        existed = os.path.exists(target)
        if self.headers.get("If-None-Match") == "*" and existed:
            self.send_body(412)
            return
        parent = os.path.dirname(target)
        if not os.path.isdir(parent):
            self.send_body(409)
            return
        try:
            with open(target, "wb") as handle:
                handle.write(data)
        except OSError:
            self.send_body(403)
            return
        self.send_body(204 if existed else 201)

    def do_MKCOL(self):
        if not self.authorized():
            return
        self.read_body()
        target = self.path_to_file()
        if target is None:
            self.send_body(403)
            return
        if os.path.exists(target):
            self.send_body(405)
            return
        parent = os.path.dirname(target)
        if not os.path.isdir(parent):
            self.send_body(409)
            return
        try:
            os.mkdir(target)
        except OSError:
            self.send_body(403)
            return
        self.send_body(201)

    def do_DELETE(self):
        if not self.authorized():
            return
        self.read_body()
        target = self.path_to_file()
        if target is None or not os.path.exists(target):
            self.send_body(404)
            return
        try:
            if os.path.isdir(target) and not os.path.islink(target):
                os.rmdir(target)
            else:
                os.remove(target)
        except OSError:
            self.send_body(409)
            return
        self.send_body(204)

    def do_MOVE(self):
        if not self.authorized():
            return
        self.read_body()
        source = self.path_to_file()
        if source is None or not os.path.exists(source):
            self.send_body(404)
            return
        destination = self.headers.get("Destination", "")
        if not destination:
            self.send_body(400)
            return
        path = unquote(urlsplit(destination).path)
        parts = [part for part in path.split("/") if part not in ("", ".", "..")]
        target = os.path.join(self.root, *parts)
        root = os.path.realpath(self.root)
        real = os.path.realpath(target)
        if real != root and not real.startswith(root + os.sep):
            self.send_body(403)
            return
        if os.path.exists(target) and self.headers.get("Overwrite", "T") != "T":
            self.send_body(412)
            return
        if not os.path.isdir(os.path.dirname(target)):
            self.send_body(409)
            return
        try:
            os.rename(source, target)
        except OSError:
            self.send_body(409)
            return
        self.send_body(201)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", required=True)
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--user", default="")
    parser.add_argument("--password", default="")
    args = parser.parse_args()

    Handler.root = os.path.abspath(args.root)
    Handler.user = args.user
    Handler.password = args.password
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"PORT {server.server_address[1]}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
