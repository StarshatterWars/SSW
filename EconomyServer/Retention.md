# Universe retention and reporting

The live authority sweeps its checkpoint at load, as freight leaves the working list and on the first active tick after 00:00 UTC. A restart resets the displayed daily count. Only empty, unreserved, unreferenced numeric Traffic/Freight holds with the original seven fields qualify. A 2,000-row working list for each of jobs and journeys retains unresolved work even beyond the limit. Preserve the live marker and player receipts. Never roll back wallets to an older checkpoint without receipt reconciliation.

Build the native CheckpointAudit target. On an isolated copy run CheckpointAudit GameData before.json after.json followed by python3 tests/reconcile.py before.json after.json. Repeat on the final shutdown checkpoint with its original data catalog before changing the live executable. Test sweep guards with a populated copy using CheckpointAudit GameData before.json unused sweep. Run python3 -B tests/retention_test.py for archive policy tests.

Linux production uses Environment=SSW_NPC_REPORTING=1 in the ssw-economy service. The separate ssw-retention.timer runs retention.py with the live state directory as its argument every five minutes as ssw-economy, UMask 0077. Both units use LogNamespace=ssw-universe with MaxRetentionSec=7day, MaxFileSec=1day and SystemMaxUse=128M. Other host logs are unaffected. Keep these settings when moving hosts.

Only evicted NPC Job/ and Freight/ rows are archived. Times are UTC archive times. The checkpoint contains the last committed batch for replay. The consumer stops at a sequence gap. Investigate queued files rather than removing them. Keep the SQLite cursor and reports with the same world. Detail expires at seven days, daily totals at 90 days and monthly totals persist. Market series retain up to 288 samples over 24 simulation hours. Seven daily and four weekly gzip snapshots cover economy.json only. Preserve authority keys, campaign files and the reporting database separately. Backups are local to the host.

Run Tools/FractalVerse/Get-UniverseReport.ps1 with the authorized laptop SSH key. Open Website/offline-ops/index.html and choose the exported JSON in Downloads. The static viewer has no data endpoint, uploads or secrets. Never publish a private checkpoint. The launcher reads aggregate status through its existing connection.

## Live dashboard

The public /ops/ URL temporarily redirects to https://5.175.221.5:8443/ops/.
GoDaddy has not created the ops record. For this deployment, generate
ssw-ops-ip-http.conf and ssw-ops-ip-https.conf from the two ops templates
by replacing the hostname with 5.175.221.5. Remove default_server from
the IP HTTP listener only. Keep the hostname HTTP listener for future ACME.
Only the IP HTTPS listener is enabled. Use the isolated Certbot 5.12.1
in /opt/ssw/ops-certbot/bin with --preferred-profile shortlived and
--ip-address 5.175.221.5 and webroot /var/www/ssw-acme. The certbot.service
drop-in points to this executable for renewals. The deploy hook runs
nginx -t and reloads nginx. Verify the new hostname and certificate
before changing Website/public/_redirects back to the hostname.
The game retains port 443. Only ACME validation and a redirect use port 80.
Deploy Website/ops-private separately from Netlify. Use Tools/Hosting/ops
for nginx, tmpfiles and systemd. Keep the bcrypt password file outside
the site root and all repositories. The Windows credential is stored in
the operator's local profile using Windows account encryption.

The timer publishes an atomic aggregate snapshot every 15 seconds into
/run/ssw-dashboard. Check ssw-ops-refresh.service if data becomes stale.
Verify anonymous GETs to both the dashboard and status.json return 401
and that authenticated snapshots advance. Check certbot.timer and the
nginx deploy hook after certificate changes.

The private Ops viewer needs the matching universe binary, Agents/agents.json,
admin_report.py and all four Website/ops-private files including roster.js.
The service reads the authored catalog at startup. The dashboard exporter
uses both local credentials on loopback and publishes only projected fields.
Agents are catalog assignments. Formation and hull rows describe live
Freeverse state. No player reward or assignment journal is published.
To check a disposable roster and the table logic, use a new sample path.

    python3 -B EconomyServer/tests/ops_roster.py /path/to/FractalEconomy /tmp/roster-sample.json
    node Website/test_roster.cjs /tmp/roster-sample.json

For Skills, include the four Skills files listed in stage-linux.sh.
The private table lists prerequisites, minimum rank, maximum level,
standard and advanced base prices and standard availability. Selecting
a skill opens its base level times. The mining screen uses the Surveying
level to limit report distance. Levels 0, 2, 4, 6, 8 and 10 respectively
show the current region, current system, and up to 1, 2, 3 and 4 jumps.
This is a UI filter over existing mine reports. It does not authorize
clients to query the private administrative rock or ship rosters.
