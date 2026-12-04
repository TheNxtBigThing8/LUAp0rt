#!/usr/bin/env python3
"""Start LUAp0rt 1.0 on a PS5 that is running the Lua loader.

    python start_luaport.py <PS5-IP>

What it does, in this order:
  1. Checks that the three files next to it are exactly the LUAp0rt 1.0 files
     (size and SHA-256). If one differs, it stops. Nothing is sent.
  2. Asks you to type SEND.
  3. Runs send.py once:  send.py <PS5-IP> <launcher .lua> <bundle .bin>

It never retries by itself. If the send fails, read the message, check the
console, and decide yourself whether to try again (see 'If something goes wrong' in README.md).

send.py is LUAp0rt's sender, unchanged. This file only adds the checks in
front of it.
"""
import hashlib
import ipaddress
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
VERSION = "1.0"
BUILD = "LUAP0RT_FDX"
# name, size in bytes, SHA-256
FILES = (
    ("luaport.LUAP0RT_FDX.lua", 49298,
     "bc5b211e14a86003e8a3286fbc6cd096f53a930f3f757026acfc98e6d987c2d2"),
    ("luaport.LUAP0RT_FDX.bundle.bin", 2383952,
     "8c9cc2e3b7ac46f0a49f055abf6bbc474e7f6d93bc03b250255f4ada688b4070"),
    ("send.py", 2920,
     "910c22feb3966c3f96fc3e46e6ab8157699dac22eccea3d182d4547106d22cfc"),
)


def check_files(folder=HERE, out=print):
    """Return True when every file is present with the expected size and hash."""
    ok = True
    for name, size, want in FILES:
        path = os.path.join(folder, name)
        if not os.path.isfile(path):
            out("  MISSING   %s" % name)
            ok = False
            continue
        data = open(path, "rb").read()
        got = hashlib.sha256(data).hexdigest()
        if len(data) != size or got != want:
            out("  DIFFERENT %s  (%d bytes, sha256 %s)" % (name, len(data), got))
            out("            expected %d bytes, sha256 %s" % (size, want))
            ok = False
        else:
            out("  ok        %s  (%d bytes)" % (name, size))
    return ok


def parse_host(text):
    """An IPv4 address, or None. Names and IPv6 are refused: the loader is reached by its LAN address."""
    try:
        ip = ipaddress.ip_address(text.strip())
    except ValueError:
        return None
    return str(ip) if ip.version == 4 else None


def main(argv=None, ask=input, out=print, run=subprocess.call):
    argv = sys.argv[1:] if argv is None else argv
    yes = "--yes" in argv
    args = [a for a in argv if a != "--yes"]
    if len(args) != 1:
        out(__doc__)
        return 2
    host = parse_host(args[0])
    if host is None:
        out("'%s' is not an IPv4 address such as 192.168.1.50. Nothing was sent." % args[0])
        return 2
    out("LUAp0rt %s (%s)" % (VERSION, BUILD))
    out("Checking the files in %s" % HERE)
    if not check_files(HERE, out):
        out("STOP: a file is missing or is not the %s file. Nothing was sent." % VERSION)
        out("Copy the payload folder again from the release package.")
        return 3
    out("All three files match. Target console: %s" % host)
    if not yes:
        try:
            answer = ask("Type SEND (capitals) to start LUAp0rt once, anything else cancels: ")
        except EOFError:                      # no keyboard (closed input): the same as not confirming
            answer = ""
        if answer.strip() != "SEND":
            out("Cancelled. Nothing was sent.")
            return 1
    lua, bundle, sender = (os.path.join(HERE, f[0]) for f in FILES)
    rc = run([sys.executable, sender, host, lua, bundle])
    if rc == 0:
        out("Sent. LUAp0rt should appear on the TV within a few seconds.")
    else:
        out("The sender stopped with code %s. Nothing is retried automatically." % rc)
        out("See 'If something goes wrong' in README.md.")
    return 0 if rc == 0 else 4


if __name__ == "__main__":
    sys.exit(main())
