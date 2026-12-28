#!/usr/bin/env python3
"""lag_proxy.py SECONDS [DELAY_MS JITTER_MS LOSS_PERCENT [PORT]] -- a bad line between the two
peers of the determinism probe (src/probe_peer.inc, docs/AMIGA_NETPLAY.md). Peer 1 is PORT, peer 2
PORT+1; each sends to the other's double, 100 up, and hears from it. Delay is one way."""
import heapq, random, select, socket, sys, time

secs = float(sys.argv[1])
delay, jitter, loss = (float(a) for a in (sys.argv[2:5] or (0, 0, 0)))
port = int(sys.argv[5]) if len(sys.argv) > 5 else 19790
rnd = random.Random(1)
double = []
for i in (0, 1):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", port + 100 + i))
    s.setblocking(False)
    double.append(s)
held, n, sent, lost = [], 0, 0, 0
end = time.monotonic() + secs
while time.monotonic() < end:
    wait = max(0.0, held[0][0] - time.monotonic()) if held else 0.5
    for s in select.select(double, [], [], wait)[0]:
        to = double.index(s)                    # sent to peer `to`'s double: his, from the other's
        try:
            data = s.recvfrom(4096)[0]
        except OSError:
            continue
        if rnd.random() * 100 < loss:
            lost += 1
            continue
        n += 1
        heapq.heappush(held, (time.monotonic() + (delay + rnd.random() * jitter) / 1000, n, to, data))
    while held and held[0][0] <= time.monotonic():
        _, _, to, data = heapq.heappop(held)
        try:
            double[1 - to].sendto(data, ("127.0.0.1", port + to))
            sent += 1
        except OSError:
            pass
print("proxy: %d passed on, %d lost" % (sent, lost))
