# Private alpha economy

The operator laptop uses mutual TLS on 443. SSH is for maintenance only. Keep port 17881 on the VPS loopback interface. This adapter gives its enrolled operator gameplay authority and must never be distributed to players. A public deployment needs a player identity and permissions service.

## Operator

On an enrolled operator laptop, press Play in the launcher. When the private link is closed it verifies the remote checkpoint over HTTPS, starts the local adapter without a window and waits for the normal game heartbeat. A running link is reused. The adapter expires after 180 seconds without successful requests from the launcher or client. It never starts or stops the remote economy. SSW Economy Admin is optional for monitoring and manual connection. If a manual console owns the link, leave it running during play.

To enable this on an enrolled laptop, place the matching economy_link.py in the private profile and write the absolute Python 3.13 python.exe path to python.path. The launcher checks the adapter SHA-256 before starting it. Update the digest in EconomyMonitor.cs whenever the adapter changes. Keep the private profile out of the release. The launcher checks remote status separately when the local endpoint is http://127.0.0.1:18981 and monitor.url is present. A healthy remote response alone cannot authorize game launch.

The private profile lives under LocalAppData in Fractal Dev Games/SSW/NL. Keep client.key, client.crt, server.crt, monitor.url and base.json out of installers and version control. The operator uses Python 3.13 with Tk and zstandard 0.26.0 under packages. Renew both private test certificates before expiry. Never disable certificate checks.

## Host

Use stage-sg1.sh only on a fresh host. The NL2 executable uses the frozen SG1 catalog. Build with C++20, -O3, -DNDEBUG, -pthread and the four economy library translation units. Run the native, bridge and service tests. For a live upgrade, stop the link first, drain the current writer and confirm a successful shutdown. Back up the checkpoint, .bak and .live marker and verify their hashes. Install the validated executable under /opt/ssw/nl2 and nl2.conf as the systemd drop-in for ssw-economy. Reload systemd and start one writer. Verify the original world ID, nondecreasing revision, active NPC authority and /readyz before starting ssw-link. Do not boot the old laptop checkpoint once the remote world has advanced.

Install economy_link.py in /opt/ssw and configure SSW_HOST in /etc/ssw-link to match the server certificate. The ssw-link unit uses Python 3.14, zstd and /var/lib/ssw-economy/tls with server.key, server.crt, client.crt and base.json. Keys remain on their respective machines. Only public certificates are exchanged.

For bandwidth reduction compile projection_base.cpp with the NL2 library and invoke it with GameData, the offline handoff economy.json and an output path. Generate the same immutable base.json at both ends and compare SHA-256. The link sends a patch only when the base hashes match. The client checks the reconstructed SHA-256 before delivering JSON to the game. If rotating the base, coordinate both ends outside a play session. Do not use an active save as a dictionary.

Check systemctl status ssw-economy ssw-link and their journals after changes. Compare remote status and game-link status before investigating client timeouts. Cached status includes worldBusy and snapshotAgeSeconds. A stale response must not start a replacement world.

## Transaction retention on Linux

The offline utility runs as the economy owner during maintenance. It uses the native checkpoint codec and takes the same exclusive directory lock as the Linux service. Leave the active server running for normal play. For maintenance, stop the gateway and writer, confirm clean shutdown and make a verified backup of the checkpoint and fence first. Never use an older checkpoint as an authority.

Build from the repository root against the same revision of the server and its GameData. The example below previews a 30-day window. Supply the desired number of real UTC days explicitly. No cleanup is scheduled.

```bash
g++ -std=c++20 -O2 -pthread -IEconomyServer/include -isystem EconomyServer/third_party \
  Tools/Hosting/receipt_cleanup.cpp EconomyServer/src/{economy,external_trade,game_bridge,authority_handoff}.cpp -o receipt-cleanup
./receipt-cleanup /path/to/GameData /path/to/stopped-world 30
```

Build receipt_cleanup_test.cpp in place of receipt_cleanup.cpp to run the isolated regression with the GameData path as its sole argument.

Preview leaves the checkpoint unchanged. The explicit --apply option records the first verified observation of undated completed entries, then archives eligible entries on subsequent runs. No age is inferred from simulation time, revision or file dates. The utility writes a private transactions-* JSON file in the state directory, syncs and reads it back before replacing the checkpoint. Preserve those archives with the backup. The first run will normally archive nothing.

Eligible actions are completed direct purchases, repair-demand publications, and matching terminal external settlement or cancellation commands. The active checkpoint retains used IDs and rejects repeat submissions of archived commands. Original request and response details remain available in the archive. Current trade status, escrow, orders, site registration, jobs, account setup, balances, NPCs and player recovery records remain available. Check the world identity and revision on restart. Never expose the maintenance utility over the player API.
