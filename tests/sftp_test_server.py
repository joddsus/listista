#!/usr/bin/env python3
"""A small local SFTP server for the host-key verification test.

It listens on 127.0.0.1 only, accepts password authentication with any user
name and serves the local filesystem through paramiko. The test passes a host
key file; a fresh RSA key is made when the file does not exist, so the same
test can start a second server with a different key on the same port.
"""

import argparse
import os
import signal
import socket
import stat
import sys
import threading
import time

import paramiko


class LocalSftp(paramiko.SFTPServerInterface):
    def _attr(self, path, follow):
        try:
            info = os.stat(path) if follow else os.lstat(path)
        except OSError:
            return paramiko.SFTP_NO_SUCH_FILE if not os.path.exists(path) else paramiko.SFTP_FAILURE
        return paramiko.SFTPAttributes.from_stat(info)

    def list_folder(self, path):
        try:
            names = os.listdir(path)
        except FileNotFoundError:
            return paramiko.SFTP_NO_SUCH_FILE
        except OSError:
            return paramiko.SFTP_FAILURE
        listing = []
        for name in sorted(names):
            full = os.path.join(path, name)
            try:
                info = os.lstat(full)
            except OSError:
                continue
            attr = paramiko.SFTPAttributes.from_stat(info)
            attr.filename = name
            listing.append(attr)
        return listing

    def stat(self, path):
        return self._attr(path, True)

    def lstat(self, path):
        return self._attr(path, False)

    def canonicalize(self, path):
        return os.path.realpath(path)

    def open(self, path, flags, attr):
        try:
            descriptor = os.open(path, flags, 0o644)
        except FileNotFoundError:
            return paramiko.SFTP_NO_SUCH_FILE
        except OSError:
            return paramiko.SFTP_PERMISSION_DENIED
        access = flags & (os.O_RDONLY | os.O_WRONLY | os.O_RDWR)
        if access == os.O_WRONLY:
            mode = "wb"
        elif access == os.O_RDWR:
            mode = "r+b"
        else:
            mode = "rb"
        try:
            stream = os.fdopen(descriptor, mode)
        except OSError:
            os.close(descriptor)
            return paramiko.SFTP_FAILURE
        handle = paramiko.SFTPHandle(flags)
        handle.filename = path
        handle.readfile = stream
        handle.writefile = stream
        return handle

    def remove(self, path):
        try:
            os.remove(path)
        except OSError:
            return paramiko.SFTP_FAILURE
        return paramiko.SFTP_OK

    def rename(self, oldpath, newpath):
        try:
            os.rename(oldpath, newpath)
        except OSError:
            return paramiko.SFTP_FAILURE
        return paramiko.SFTP_OK

    def posix_rename(self, oldpath, newpath):
        return self.rename(oldpath, newpath)

    def mkdir(self, path, attr):
        try:
            os.mkdir(path, stat.S_IMODE(attr.st_mode) if attr is not None else 0o755)
        except OSError:
            return paramiko.SFTP_FAILURE
        return paramiko.SFTP_OK

    def rmdir(self, path):
        try:
            os.rmdir(path)
        except OSError:
            return paramiko.SFTP_FAILURE
        return paramiko.SFTP_OK


class StubServer(paramiko.ServerInterface):
    def check_auth_password(self, username, password):
        return paramiko.AUTH_SUCCESSFUL

    def get_allowed_auths(self, username):
        return "password"

    def check_channel_request(self, kind, chanid):
        if kind == "session":
            return paramiko.OPEN_SUCCEEDED
        return paramiko.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED


def load_host_key(path):
    if os.path.exists(path):
        return paramiko.RSAKey(filename=path)
    key = paramiko.RSAKey.generate(2048)
    key.write_private_key_file(path)
    return key


def handle_client(connection, host_key):
    transport = None
    try:
        transport = paramiko.Transport(connection)
        transport.add_server_key(host_key)
        transport.set_subsystem_handler("sftp", paramiko.SFTPServer, sftp_si=LocalSftp)
        transport.start_server(server=StubServer())
        channel = transport.accept(20)
        if channel is None:
            return
        channel.settimeout(1.0)
        while transport.is_active() and not channel.closed:
            try:
                if channel.recv_ready():
                    channel.recv(4096)
                else:
                    time.sleep(0.05)
            except socket.timeout:
                continue
            except (EOFError, OSError):
                break
    except Exception:
        pass
    finally:
        if transport is not None:
            try:
                transport.close()
            except Exception:
                pass
        try:
            connection.close()
        except OSError:
            pass


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--host-key", required=True)
    args = parser.parse_args()

    host_key = load_host_key(args.host_key)

    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", args.port))
    listener.listen(5)
    listener.settimeout(0.3)

    port = listener.getsockname()[1]
    print("PORT %d" % port, flush=True)

    stopping = {"value": False}

    def stop(signum, frame):
        stopping["value"] = True
        try:
            listener.close()
        except OSError:
            pass

    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)

    while not stopping["value"]:
        try:
            connection, _ = listener.accept()
        except socket.timeout:
            continue
        except OSError:
            break
        threading.Thread(target=handle_client, args=(connection, host_key), daemon=True).start()

    try:
        listener.close()
    except OSError:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
