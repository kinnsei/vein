#!/usr/bin/env python3
"""Forwards UDP datagrams from a contiguous local port range to one upstream port.

Used by the Hysteria2 port-hopping interop test: the client hops across the listen ports
while the forwarder relays every datagram to the single-port sing-box Hysteria2 server and
sends replies back from the port that received them.
"""
import select
import socket
import sys

lo = int(sys.argv[1]) if len(sys.argv) > 1 else 19000
hi = int(sys.argv[2]) if len(sys.argv) > 2 else 19002
upstream = ("127.0.0.1", int(sys.argv[3]) if len(sys.argv) > 3 else 18443)

socks = []
for port in range(lo, hi + 1):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", port))
    s.setblocking(False)
    socks.append(s)

clients = {}
while True:
    ready, _, _ = select.select(socks, [], [], 1.0)
    for s in ready:
        try:
            data, addr = s.recvfrom(65535)
        except BlockingIOError:
            continue
        if addr == upstream:
            client = clients.get(s)
            if client is not None:
                s.sendto(data, client)
        else:
            clients[s] = addr
            s.sendto(data, upstream)
