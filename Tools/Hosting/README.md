# Private alpha economy

The operator laptop uses mutual TLS on 443. SSH is for maintenance only. Keep port 17881 on the VPS loopback interface. This adapter gives its enrolled operator gameplay authority and must never be distributed to players. A public deployment needs a player identity and permissions service.

## Operator

Start SSW Economy Admin before the launcher and leave the window open while playing. The desktop shortcut requests the local game link after the first verified heartbeat. Refresh checks the remote process directly. Pausing monitoring does not stop the service. Closing the window disconnects the laptop only. The launcher checks the remote status separately when the local service endpoint is http://127.0.0.1:18981 and a monitor.url profile is present. A healthy remote response alone cannot authorize game launch.

The private profile lives under LocalAppData in Fractal Dev Games/SSW/NL. Keep client.key, client.crt, server.crt, monitor.url and base.json out of installers and version control. The operator uses Python 3.13 with Tk and zstandard 0.26.0 under packages. Renew both private test certificates before expiry. Never disable certificate checks.

## Host

Use stage-sg1.sh only on a fresh host. The NL2 executable uses the frozen SG1 catalog. Build with C++20, -O3, -DNDEBUG, -pthread and the four economy library translation units. Run the native, bridge and service tests. For a live upgrade, stop the link first, drain the current writer and confirm a successful shutdown. Back up the checkpoint, .bak and .live marker and verify their hashes. Install the validated executable under /opt/ssw/nl2 and nl2.conf as the systemd drop-in for ssw-economy. Reload systemd and start one writer. Verify the original world ID, nondecreasing revision, active NPC authority and /readyz before starting ssw-link. Do not boot the old laptop checkpoint once the remote world has advanced.

Install economy_link.py in /opt/ssw and configure SSW_HOST in /etc/ssw-link to match the server certificate. The ssw-link unit uses Python 3.14, zstd and /var/lib/ssw-economy/tls with server.key, server.crt, client.crt and base.json. Keys remain on their respective machines. Only public certificates are exchanged.

For bandwidth reduction compile projection_base.cpp with the NL2 library and invoke it with GameData, the offline handoff economy.json and an output path. Generate the same immutable base.json at both ends and compare SHA-256. The link sends a patch only when the base hashes match. The client checks the reconstructed SHA-256 before delivering JSON to the game. If rotating the base, coordinate both ends outside a play session. Do not use an active save as a dictionary.

Check systemctl status ssw-economy ssw-link and their journals after changes. Compare remote status and game-link status before investigating client timeouts. Cached status includes worldBusy and snapshotAgeSeconds. A stale response must not start a replacement world.
