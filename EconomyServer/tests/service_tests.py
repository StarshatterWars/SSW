"""Isolated loopback service lifecycle tests; never uses a pilot save."""
import json
import pathlib
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

exe, data = map(str, map(pathlib.Path, sys.argv[1:3]))
checks = 0

def check(value, message):
    global checks
    if not value:
        raise AssertionError(message)
    checks += 1

def request(port, path, key=None, body=None):
    headers = {"Content-Type": "application/json"}
    if key:
        headers["X-SSW-Authority"] = key
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}",
                                 data=None if body is None else json.dumps(body).encode(), headers=headers)
    with urllib.request.urlopen(req, timeout=5) as response:
        return json.load(response)

def ready(process, port):
    until = time.monotonic() + 20
    while time.monotonic() < until:
        if process.poll() is not None:
            raise AssertionError(f"Service exited: {process.returncode}")
        try:
            return request(port, "/status")
        except (OSError, urllib.error.URLError):
            time.sleep(.05)
    raise AssertionError("Service did not become ready")

def send_without_reply(port, key, command):
    body = json.dumps(command).encode()
    headers = (
        f"POST /v1/commands HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n"
        f"X-SSW-Authority: {key}\r\nContent-Type: application/json\r\n"
        f"Content-Length: {len(body)}\r\nConnection: close\r\n\r\n"
    ).encode()
    with socket.create_connection(("127.0.0.1", port), timeout=5) as link:
        link.sendall(headers + body)
        link.shutdown(socket.SHUT_WR)

def wait_for_receipt(port, key, receipt):
    until = time.monotonic() + 10
    while time.monotonic() < until:
        snapshot = request(port, "/v1/snapshot", key)
        if receipt in snapshot["receipts"]:
            return snapshot
        time.sleep(.05)
    raise AssertionError(f"Service did not commit {receipt}")

with tempfile.TemporaryDirectory(prefix="SSW native service ") as folder:
    root = pathlib.Path(folder)
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    command = [exe, "--data", data, "--state", str(root / "world Unicode \u00e9\u0394"), "--port", str(port)]
    with open(root / "service.log", "wb") as log:
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
        try:
            status = ready(process, port)
            check(status["protocol"] == 1 and status["checkpointReady"], "Ready after checkpoint creation")
            key = (root / "world Unicode \u00e9\u0394" / "authority.key").read_text()
            try:
                request(port, "/v1/snapshot", "invalid")
                raise AssertionError("Unauthorized snapshot accepted")
            except urllib.error.HTTPError as error:
                check(error.code == 403, "Snapshot requires local authority key")
            duplicate = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=20)
            check(duplicate.returncode != 0, "Duplicate authority rejected")
            check((root / "world Unicode \u00e9\u0394" / "authority.key").read_text() == key, "Duplicate cannot replace authority key")
            if sys.platform in ("win32","linux"):
                other = command.copy()
                other[other.index("--state") + 1] = str(root / "other")
                other[other.index("--port") + 1] = str(port + 1 if port < 65535 else port - 1)
                duplicate = subprocess.run(other, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=20)
                check(duplicate.returncode != 0, "Alternate port cannot start a second session authority")
                check(not (root / "other" / "economy.json").exists(), "Rejected authority cannot seed another world")
            facility = json.loads((pathlib.Path(data) / "Production" / "facilities.json").read_text(encoding="utf-8-sig"))[0]["Name"]
            cmd = {"id": "service-facility", "action": "set_facility_operational", "facility": facility, "operational": False}
            first = request(port, "/v1/commands", key, cmd)
            retry = request(port, "/v1/commands", key, cmd)
            check(first == retry, "HTTP command retry returns same receipt")
            check(not any(owner.startswith("Pilot/") for owner in request(port, "/v1/snapshot", key)["wallets"]), "Service creates no player wallet or starter balance")
            try:
                request(port, "/v1/commands", key, {"id": "forbidden-wallet", "action": "create_account", "actor": "Pilot/Fixture", "system": "Janus"})
                raise AssertionError("NPC service accepted a player account")
            except urllib.error.HTTPError as error:
                check(error.code == 400, "Legacy player-account command rejected at the service boundary")
            snapshot = request(port, "/v1/snapshot", key)
            market = "Janus/NPC Market/Stock"
            goods = json.loads((pathlib.Path(data) / "Cargo" / "cargo.json").read_text(encoding="utf-8-sig"))
            good = next(row for row in goods if "".join(row["Name"].lower().split()) == "industrialconcentrate")
            item = good["Name"]
            stock = snapshot["inventories"][market]["stock"][item]
            native_quote = request(port, "/v1/commands", key, {"action": "quote_external_trade", "market": market, "item": item, "side": "Buy", "quantity": 1})
            price = native_quote["totalCredits"]
            check(native_quote["baseCredits"] + native_quote["taxCredits"] == price, "Server quote includes the exact GST breakdown")
            check(request(port, "/v1/snapshot", key)["revision"] == snapshot["revision"], "Quoting is read-only and does not reserve or save stock")
            prepare = {"id": "http-prepare", "action": "prepare_external_trade", "tradeId": "http-trade", "actor": "Pilot/ExternalLifecycle", "market": market, "item": item, "quantity": 1, "side": "Buy", "expectedTotal": price}
            check(request(port, "/v1/commands", key, prepare)["state"] == "Prepared", "HTTP trade preparation checkpoints its reservation")
            check("Pilot/ExternalLifecycle" not in request(port, "/v1/snapshot", key)["wallets"], "External player wallet is not duplicated on the NPC server")
            check(request(port, "/shutdown", key, {})["ok"], "Authenticated graceful shutdown")
            check(process.wait(timeout=20) == 0, "Shutdown waits for checkpoint and exits cleanly")
            process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
            ready(process, port)
            new_key = (root / "world Unicode \u00e9\u0394" / "authority.key").read_text()
            check(new_key != key, "Restart rotates process authority key")
            check(not any(owner.startswith("Pilot/") for owner in request(port, "/v1/snapshot", new_key)["wallets"]), "Restart does not create player accounts")
            status_command = {"id": "http-status", "action": "external_trade_status", "tradeId": "http-trade", "actor": "Pilot/ExternalLifecycle"}
            check(request(port, "/v1/commands", new_key, status_command)["state"] == "Prepared", "Trade remains recoverable across service restart")
            settle = {"id": "http-settle", "action": "settle_external_trade", "tradeId": "http-trade", "actor": "Pilot/ExternalLifecycle", "playerEscrowId": "http-trade"}
            result = request(port, "/v1/commands", new_key, settle)
            check(result["state"] == "Committed", "Restarted service settles prepared trade")
            check(request(port, "/v1/commands", new_key, settle) == result, "Lost settlement replies can be retried safely")
            check(request(port, "/v1/snapshot", new_key)["inventories"][market]["stock"][item] == stock - 1, "HTTP retries remove NPC stock exactly once")
            request(port, "/shutdown", new_key, {})
            check(process.wait(timeout=20) == 0, "Restarted service checkpoints cleanly")
            standby_command = command + ["--await-bootstrap"]
            standby_command[standby_command.index("--state") + 1] = str(root / "standby")
            process = subprocess.Popen(standby_command, stdout=log, stderr=subprocess.STDOUT)
            pending = ready(process, port)
            pending_key = (root / "standby" / "authority.key").read_text()
            check(request(port, "/livez")["live"], "Standby process is live")
            try:
                request(port, "/readyz")
                raise AssertionError("Standby accepted readiness")
            except urllib.error.HTTPError as error:
                check(error.code == 503 and not json.load(error)["ready"], "No readiness before handoff")
            check(not pending["npcAuthorityActive"], "Launcher standby does not claim live NPC authority")
            time.sleep(.2)
            check(request(port, "/status")["economySeconds"] == 0, "Standby cannot advance a second universe")
            seed = request(port, "/v1/snapshot", pending_key)
            fleet_id = "a" * 32
            depot = f"Fleet Repair/{fleet_id}/1/Janus"
            source_id = "Janus/Repair Fixture Factory/Output"
            repair_item = "military spare parts"
            repair_count = 2
            guild_owner = "NPC/TF37Logistics"
            guild_manager = "NPC/TF37Quartermaster"
            guild = "Guild/TF37Logistics"
            seed["wallets"][guild_owner] = 1000
            seed["inventories"][source_id] = dict(seed["inventories"][market],
                stock={repair_item: repair_count}, reservedPickup={}, reservedOutput=0)
            seed["inventories"][depot] = dict(seed["inventories"][market],
                stock={"structural alloy": 1, "repair kit": 1}, reservedPickup={}, reservedOutput=0)
            activate = {"action": "bootstrap_npc", "format": "SSW-NPC-1", "sourceId": "isolated-test-world", "handoffId": "durable-handoff", "snapshot": seed}
            bad = dict(activate, snapshot=dict(seed, wallets={"Pilot/Forbidden": 5000}))
            try:
                request(port, "/v1/commands", pending_key, bad)
                raise AssertionError("Player wallet entered NPC authority")
            except urllib.error.HTTPError as error:
                check(error.code == 400 and not request(port, "/status")["npcAuthorityActive"], "Failed handoff remains standby")
            activated = request(port, "/v1/commands", pending_key, activate)
            check(request(port, "/readyz")["ready"], "Active checkpointed world ready")
            check(activated["worldId"] == pending["worldId"], "Handoff pins the advertised persistent world")
            check(request(port, "/v1/commands", pending_key, activate) == activated, "Activation response can be recovered after a lost reply")
            check(request(port, "/status")["npcAuthorityActive"], "Checkpointed activation is advertised")
            demand = {"id": "repair-shortage", "action": "publish_repair_demand", "worldId": activated["worldId"],
                      "actor": "Pilot/RepairFixture", "fleet": fleet_id, "faction": 1,
                      "depots": {"Janus": {repair_item: repair_count}}}
            send_without_reply(port, pending_key, demand)
            accepted_demand = wait_for_receipt(port, pending_key, demand["id"])
            check(accepted_demand["inventories"][depot]["desired"][repair_item] == repair_count,
                  "A new shortage sets the depot stock target")
            repair = "b" * 32
            debit = {"action": "debit_fleet_repair", "id": "fleet-repair-debit/" + repair,
                     "worldId": activated["worldId"], "actor": demand["actor"], "repair": repair,
                     "depot": depot, "materials": {repair_item: repair_count, "structural alloy": 1, "repair kit": 1}}
            check(request(port, "/v1/commands", pending_key, debit)["state"] == "Blocked",
                  "A missing material blocks the full debit and leaves the request retryable")
            check(request(port, "/v1/snapshot", pending_key)["inventories"][depot]["stock"]["repair kit"] == 1,
                  "Blocked debit consumes no other repair materials")
            check(request(port, "/v1/commands", pending_key, demand) == accepted_demand["receipts"][demand["id"]],
                  "Retrying a disconnected demand update recovers the same receipt")
            pickup = None
            until = time.monotonic() + 10
            while time.monotonic() < until and pickup is None:
                projected = request(port, "/v1/commands", pending_key, {"action": "npc_projection", "worldId": activated["worldId"]})
                pickup = next((row for row in projected["traffic"]["journeys"]
                               if row["destinationInventory"] == depot and row["sourceInventory"] == source_id), None)
                if pickup is None:
                    time.sleep(.05)
            check(pickup is not None and pickup["quantity"] * pickup["unitTonnes"] == repair_count,
                  "Dispatcher projects a claimable booking with its real cargo mass")
            check(request(port, "/v1/commands", pending_key, dict(demand, id="repair-shortage-after-restart"))["state"] == "Accepted",
                  "A fresh client can publish the same target without adding demand")
            check(request(port, "/v1/snapshot", pending_key)["inventories"][depot]["reservedOutput"] == repair_count,
                  "Existing bookings cover the target without a second reservation")
            shipment = pickup["nativeId"]
            repair_hold = "Traffic/" + shipment
            guild_command = {"worldId": activated["worldId"], "guild": guild, "actor": guild_owner}
            created = dict(guild_command, id="tf37-guild", action="create_npc_guild", name="Task Force 3.7 Logistics")
            check(request(port, "/v1/commands", pending_key, created)["state"] == "Created",
                  "NPC sponsor creates a persistent guild")
            role = dict(guild_command, id="tf37-role", action="set_guild_member",
                        member=guild_manager, role="ProjectManager")
            try:
                request(port, "/v1/commands", pending_key, dict(role, actor=guild_manager))
                raise AssertionError("A nonmember granted themselves a role")
            except urllib.error.HTTPError as error:
                check(error.code == 400, "Only the guild leader may assign roles")
            check(request(port, "/v1/commands", pending_key, role)["state"] == "Updated",
                  "Leader delegates project authority to the NPC quartermaster")
            fund = dict(guild_command, id="tf37-fund", action="fund_guild_repair_project",
                        actor=guild_manager, journey=shipment)
            funding = request(port, "/v1/commands", pending_key, fund)
            check(funding["state"] == "Funded" and request(port, "/v1/commands", pending_key, fund) == funding,
                  "Quartermaster reserves funds once on the original repair booking")
            funded = request(port, "/v1/snapshot", pending_key)
            check(funded["wallets"][guild_owner] == 750 and funded["guildRepairProjects"][shipment]["escrow"] == 250,
                  "Funds are set aside before pickup without a second booking")
            claim = {"id": "repair-haul-pickup", "action": "claim_repair_haul", "worldId": activated["worldId"],
                     "actor": "Pilot/RepairFixture", "journey": shipment, "mass": repair_count}
            send_without_reply(port, pending_key, claim)
            picked_up = wait_for_receipt(port, pending_key, claim["id"])
            check(picked_up["inventories"][source_id]["stock"].get(repair_item, 0) == 0,
                  "A disconnected pickup removes booked stock once")
            check(picked_up["inventories"][repair_hold]["stock"][repair_item] == repair_count,
                  "The original booking holds the sealed freight")
            projected = request(port, "/v1/commands", pending_key, {"action": "npc_projection", "worldId": activated["worldId"]})
            check(not any(row["nativeId"] == shipment for row in projected["traffic"]["journeys"]),
                  "A player-owned booking no longer spawns an NPC freighter")
            if sys.platform == "linux":
                process.terminate()
                check(process.wait(timeout=20) == 0, "SIGTERM drains and saves cleanly")
            else:
                request(port, "/shutdown", pending_key, {})
            check(process.wait(timeout=20) == 0, "Activated service stops with a complete checkpoint")
            process = subprocess.Popen(standby_command, stdout=log, stderr=subprocess.STDOUT)
            recovered = ready(process, port)
            check(recovered["npcAuthorityActive"] and recovered["worldId"] == activated["worldId"], "Launcher restart recovers the same authority instead of seeding another")
            recovered_key = (root / "standby" / "authority.key").read_text()
            repeated_activation = request(port, "/v1/commands", recovered_key, activate)
            check(repeated_activation["worldId"] == activated["worldId"] and
                  repeated_activation["handoffId"] == activated["handoffId"],
                  "Reconnect retains the activation identity after freight changes the revision")
            check(request(port, "/v1/commands", recovered_key, claim) == picked_up["receipts"][claim["id"]],
                  "Pickup retry after restart returns the exact durable receipt")
            competing = dict(claim, id="repair-haul-competing-pickup", actor="Pilot/Other")
            check(request(port, "/v1/commands", recovered_key, competing)["state"] == "Rejected",
                  "A second pilot cannot claim the shipment")
            delivery = {"id": "repair-haul-delivery", "action": "deliver_repair_haul", "worldId": activated["worldId"],
                        "actor": claim["actor"], "journey": shipment, "claim": claim["id"]}
            send_without_reply(port, recovered_key, delivery)
            dropped_off = wait_for_receipt(port, recovered_key, delivery["id"])
            check(dropped_off["inventories"][depot]["stock"][repair_item] == repair_count,
                  "Disconnected delivery unloads the original shipment once")
            check(dropped_off["receipts"][delivery["id"]]["reward"] == 250,
                  "The committed delivery issues a single fixed reward receipt")
            request(port, "/shutdown", recovered_key, {})
            check(process.wait(timeout=20) == 0, "Delivered repair shipment checkpoints")
            process = subprocess.Popen(standby_command, stdout=log, stderr=subprocess.STDOUT)
            ready(process, port)
            recovered_key = (root / "standby" / "authority.key").read_text()
            check(request(port, "/v1/commands", recovered_key, delivery) == dropped_off["receipts"][delivery["id"]],
                  "Delivery retry after restart replays the same reward receipt")
            check(request(port, "/v1/commands", recovered_key, dict(delivery, id="duplicate-delivery"))["state"] == "Rejected",
                  "A different request cannot issue a second payout")
            final = request(port, "/v1/snapshot", recovered_key)
            check(final["inventories"][depot]["stock"][repair_item] == repair_count and
                  final["inventories"][repair_hold]["stock"].get(repair_item, 0) == 0,
                  "Delivery retries preserve depot stock and an empty freight hold")
            project = final["guildRepairProjects"][shipment]
            check(project["state"] == "Completed" and project["hauler"] == claim["actor"] and
                  project["deliveredQuantity"] == repair_count and project["escrow"] == 0 and
                  project["payoutReceipt"] == delivery["id"] and final["wallets"][guild_owner] == 750,
                  "Restart and retries preserve one guild credit and consume one reserved payout")
            check(final["guilds"][guild]["members"][guild_manager] == "ProjectManager",
                  "Server-side membership and roles survive restart")
            send_without_reply(port, recovered_key, debit)
            debited = wait_for_receipt(port, recovered_key, debit["id"])
            check(debited["receipts"][debit["id"]]["state"] == "Debited" and
                  all(count == 0 for count in debited["inventories"][depot]["stock"].values()),
                  "Delivered parts and the other materials fund one repair atomically")
            request(port, "/shutdown", recovered_key, {})
            check(process.wait(timeout=20) == 0, "Repair debit survives a service restart")
            process = subprocess.Popen(standby_command, stdout=log, stderr=subprocess.STDOUT)
            ready(process, port)
            recovered_key = (root / "standby" / "authority.key").read_text()
            check(request(port, "/v1/commands", recovered_key, debit) == debited["receipts"][debit["id"]],
                  "Retry after a lost debit reply and restart returns the committed receipt")
            cancelled_repair = "c" * 32
            cancellation = {key: value for key, value in debit.items() if key != "materials"}
            cancellation.update(action="cancel_fleet_repair_debit", repair=cancelled_repair,
                                id="fleet-repair-cancel/" + cancelled_repair)
            check(request(port, "/v1/commands", recovered_key, cancellation)["state"] == "Cancelled",
                  "Cancellation fences a repair before any supply debit")
            check(request(port, "/v1/commands", recovered_key,
                          dict(debit, id="fleet-repair-debit/" + cancelled_repair, repair=cancelled_repair))["state"] == "Cancelled",
                  "A delayed debit cannot consume parts for a cancelled repair")
            replacement = dict(activate, handoffId="other")
            try:
                request(port, "/v1/commands", recovered_key, replacement)
                raise AssertionError("Existing world was overwritten")
            except urllib.error.HTTPError as error:
                check(error.code == 400, "Another handoff cannot overwrite a running economy")
            request(port, "/shutdown", recovered_key, {})
            check(process.wait(timeout=20) == 0, "Recovered authority exits cleanly")
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=20)
print(f"{checks} native service checks passed")
