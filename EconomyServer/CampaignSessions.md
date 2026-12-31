# Campaign sessions on the native universe service

## Trust boundary

Use loopback only. All operations require the existing local gameplay authority key. Only the trusted adapter may attest a pilot ID at create or join, or report a completed sortie. Never distribute the authority key to players. This service does not verify an Epic identity, validate mission objectives or transfer career rewards. The adapter must retain the returned world ID in its save index and associate only the correct session with each connection.

The existing v1 API remains Freeverse. A campaign session on a v1 request is rejected, as is a command naming a different world, including cached projection requests. The v2 campaign API does not forward arbitrary economy commands. Arena sessions cannot create a campaign.

## Adapter contract

POST JSON to /v2/campaigns/ followed by an operation below. The service issues opaque world IDs. All calls except browse and create require worldId in the JSON body. All calls except browse, create and join additionally require the X-SSW-Session header returned by join. Keep tokens in memory and out of logs. Requests are limited to 16 KiB.

| Operation | Additional fields | Behaviour |
|---|---|---|
| browse | pilotId | Return public runs and the caller’s memberships and invitations, including seats, online count and progress. No session keys or full rosters. |
| create | campaignId, pilotId, mode (solo or coop), optional public | Create a fresh run with one leader. Returns worldId and campaign metadata. Each call creates a separate run, even for the same campaign. |
| join | pilotId | A graduate may resume their membership or accept an invitation or open public seat. The capacity check and roster write run under the same lock. Returns session and leaseSeconds. Rejoining replaces the previous session for this pilot in this run. |
| state | optional system | Read the shared campaign, mission log, economy time, orbital sample and system-specific depletion. Also renews the lease. |
| grant / revoke | memberId | Co-op leader only. Eight pilots including the leader. Grant invites a pilot. A seat is taken only on acceptance. Removing a public member blocks re-entry until reinvited. Revocation closes an active session immediately. The leader cannot remove themselves. |
| complete | missionId, attemptId, expectedStep | Leader only. expectedStep is the number of completed missions before this one. Retries of the same attempt and mission do not append again. A reused attempt with another mission or a stale step fails with 409. No credits or equipment are issued. |
| extract | id, catalogVersion, asteroidDay, fieldId, rock, expectedRemaining, fraction | Use the selected campaign clock and world. Receipt IDs are scoped by pilot within the run. |
| leave | none | End this session and checkpoint the run. Membership survives. |

Use a state request at least once per minute while connected. Sessions expire after 120 seconds without a request. A 403 requires fresh authorization or a new join. A 409 indicates a state conflict. A 503 indicates an unavailable run. Do not fall back to Freeverse.

## Local Campaign Operations

With a local service configured at `http://127.0.0.1:17881` and a matching local authority directory, choose Play after loading a pilot. My campaigns resumes a saved roster. New campaign offers solo, public and invitation-only runs. Server browser lists public campaigns on this authority. Invitations lists pending offers. Copy the pilot ID shown at the top of the screen when inviting another pilot. Leaving a session keeps the roster slot. A leader may revoke membership. The lobby renews a lease every 40 seconds.

Only the trusted loopback adapter can send `X-SSW-Graduate` equal to the pilot ID on browse, create or join. The adapter reads the active career's flight-school flag or completed training mission 103. Rank alone does not establish qualification. An untrained pilot can browse, train or fly Freeverse. A JSON graduation claim is ignored. The local authority key is equivalent to server access. Before public hosting, move this adapter behind authenticated gameplay sessions and use verified account progress. The local lobby does not start a network sortie or import campaign progress into a personal career.

## Ownership and saves

- Freeverse retains its original economy.json. Each campaign starts from the native catalog before Freeverse recovery. The current implementation does not seed campaign-specific ships, mission graphs or inherited NPC traffic.
- Campaign saves are campaigns/<worldId>/economy.json beneath the service state directory. Membership, story attempts and simulation state share one checksummed payload. Session tokens never persist. A corrupt primary fails closed, even if a backup contains an earlier roster.
- Each active campaign has a simulation lock. Shared galaxy data is read-only. World state is advanced on access and every 30 seconds, charging elapsed time only up to the last active lease. A run with no sessions pauses and is evicted on maintenance. Server downtime is excluded. The initial campaign epoch is creation time, pending authored story epochs.
- A connected wingman can continue to view the run after the leader leaves. Only the leader can advance story progress. Leadership transfer and authentication of game clients are separate work.
- Mission, membership and mining changes checkpoint before acknowledgement. Shutdown checkpoints active runs. Independent campaign and economy revisions are returned. A stale catalog requires migration.

## Flight roster and support

The trusted adapter sends `sortie` with the leader session, worldId, missionId, attemptId, expectedStep, the ordered `aircraft` IDs for the authored flight and optional `ready` IDs from the same squadron. The adapter must verify mission size, serviceability and inventory. The registry checks uniqueness and locks this snapshot. Never pass an untrusted client's list through.

Online pilots from the previous queue take priority, then online members in membership order. AI fills empty seats at launch. Excess pilots stay in `waiting`. While `inFlight`, joins and reconnects are refused. Leaving, revocation or session expiry marks that seat lost. Losing all human seats closes the attempt without advancing the story. Service restarts invalidate sessions and therefore count as disconnects.

An active pilot sends `reserves` with worldId and attemptId. The response contains a separate AI flight in `campaign.sortie.support`, using up to two remaining aircraft. Repeating the call returns the same flight. No reserves yields 409. The game adapter must spawn that flight only once per attempt. The leader or a surviving pilot when the leader is offline can submit the matching `complete` receipt. The saved `sortieHistory` retains the original slots, losses and support dispatch. This does not yet spawn actors in Unreal.

## Offline regression

From the project root with an existing UE wire fixture and compiled native service, run one service at a time:

~~~sh
python3 -B EconomyServer/tests/campaign_sorties.py /path/to/FractalEconomy Content/GameData Saved/Automation/EconomyWireFixture.json
python3 -B EconomyServer/tests/campaign_browser.py /path/to/FractalEconomy Content/GameData Saved/Automation/EconomyWireFixture.json
python3 -B EconomyServer/tests/campaign_sessions.py /path/to/FractalEconomy Content/GameData Saved/Automation/EconomyWireFixture.json --expiry
~~~

The optional expiry check takes a real 125 seconds and keeps a second branch alive. The shorter case also registers with Linux CTest when the fixture exists at configure time. All state directories are temporary. Tests use loopback and no renderer.
