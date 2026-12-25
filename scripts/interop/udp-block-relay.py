#!/usr/bin/env python3
"""UDP relay for the failover acceptance test.

Forwards datagrams from 127.0.0.1:<listen_port> to 127.0.0.1:<upstream_port> and relays replies
back to the last client. While <block_file> exists, client->upstream datagrams are dropped,
simulating a blocked Hysteria2 path without touching the sing-box fixture.
"""
import os
import select
import socket
import sys

listen_port = int(sys.argv[1])
upstream_port = int(sys.argv[2])
block_file = sys.argv[3]
if len(sys.argv) > 4:
    with open(sys.argv[4], "w") as f:
        f.write(str(os.getpid()))

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.bind(("127.0.0.1", listen_port))
sock.setblocking(False)
upstream = ("127.0.0.1", upstream_port)
client = None

while True:
    ready, _, _ = select.select([sock], [], [], 0.2)
    if not ready:
        continue
    try:
        data, addr = sock.recvfrom(65535)
    except BlockingIOError:
        continue
    if addr == upstream:
        if client is not None:
            sock.sendto(data, client)
    else:
        client = addr
        if not os.path.exists(block_file):
            sock.sendto(data, upstream)
