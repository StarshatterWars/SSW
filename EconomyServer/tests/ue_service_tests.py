"""Actual Unreal snapshot through a separate native HTTP process; isolated state only."""
import json, pathlib, socket, subprocess, sys, tempfile, time, urllib.request
from concurrent.futures import ThreadPoolExecutor
exe, data, fixture = sys.argv[1:4]
payload = json.loads(pathlib.Path(fixture).read_text(encoding='utf-8-sig'))
checks = 0
def check(value, reason):
    global checks
    if not value: raise AssertionError(reason)
    checks += 1
def merge_patch(base, patch):
    if not isinstance(patch, dict):
        return patch
    merged = dict(base) if isinstance(base, dict) else {}
    for key, value in patch.items():
        if value is None:
            merged.pop(key, None)
        else:
            merged[key] = merge_patch(merged.get(key), value)
    return merged
with tempfile.TemporaryDirectory(prefix='SSW UE cross process ') as folder:
    root=pathlib.Path(folder)
    with socket.socket() as sock:
        sock.bind(('127.0.0.1',0)); port=sock.getsockname()[1]
    command=[exe,'--data',data,'--state',str(root/'state'),'--port',str(port),'--await-bootstrap']
    def call(path, body=None, key=None):
        req=urllib.request.Request(f'http://127.0.0.1:{port}{path}',data=None if body is None else json.dumps(body).encode(),headers={'Content-Type':'application/json','X-SSW-Authority':key or ''})
        with urllib.request.urlopen(req,timeout=10) as reply: return json.load(reply)
    clock_test = sys.argv[4] if len(sys.argv) > 4 else None
    samples = []
    def sample_clock(count, world):
        for index in range(count):
            if index:
                time.sleep(2)
            sent = time.monotonic()
            heartbeat = call('/status')
            now = time.monotonic()
            check(heartbeat['worldId'] == world and heartbeat['checkpointReady']
                  and heartbeat['npcAuthorityActive'], 'Clock tied to active persisted world')
            samples.append(f"{heartbeat['serverUtc']} {now} {now-sent}\n")
    def start(log):
        process=subprocess.Popen(command,stdout=log,stderr=subprocess.STDOUT)
        for _ in range(400):
            if process.poll() is not None: raise AssertionError('Native service exited')
            try: return process,call('/status')
            except OSError: time.sleep(.05)
        process.terminate(); process.wait(); raise AssertionError('Native service startup timed out')
    with open(root/'service.log','wb') as log:
        process,status=start(log)
        try:
            check(not status['npcAuthorityActive'],'Standby has no independent economy')
            key=(root/'state/authority.key').read_text()
            request={'action':'bootstrap_npc','format':'SSW-UE-NPC-1','sourceId':'actual-UE-test','handoffId':'cross-process-fixture','snapshot':payload}
            accepted=call('/v1/commands',request,key)
            check(accepted['ok'],'Actual Unreal snapshot accepted over HTTP')
            check(call('/v1/commands',request,key)==accepted,'Lost activation reply retry is idempotent')
            projection=call('/v1/commands',{'action':'npc_projection','worldId':status['worldId']},key)
            check('Pilot' not in projection['economy']['wallets'],'Pilot money remains outside server')
            check('Pilot/Cargo' not in projection['economy']['inventories'],'Pilot cargo remains outside server')
            check('9007199254740993' in projection['economy']['wallets'].values(),'Exact int64 budget survives HTTP')
            check(len(projection['traffic']['journeys'])==1,'Active loaded freight survives handoff')
            check(len(projection['economy']['jobs'])==1,'Active production survives handoff')
            if clock_test:
                sample_clock(3, status['worldId'])
            call('/shutdown',{},key); check(process.wait(timeout=20)==0,'Durable graceful shutdown')
            if clock_test:
                time.sleep(10)
            process,restarted=start(log); key=(root/'state/authority.key').read_text()
            check(restarted['npcAuthorityActive'] and restarted['worldId']==status['worldId'],'Restart resumes same world')
            if clock_test:
                sample_clock(2, status['worldId'])
                subprocess.run([clock_test, '--samples'], input=''.join(samples), text=True, check=True, timeout=10)
            check(call('/v1/commands',request,key)==accepted,'Restart recovers same activation receipt')
            projection=call('/v1/commands',{'action':'npc_projection','worldId':status['worldId']},key)
            check(len(projection['traffic']['journeys'])==1,'Restart retains shipment without duplicating it')
            query = {'action':'npc_projection','worldId':status['worldId']}
            unknown = call('/v1/commands', {**query, 'sinceRevision':-1}, key)
            check('economy' in unknown and 'projectionPatch' not in unknown,'Expired base returns a full display snapshot')
            projection = call('/v1/commands', query, key)
            facility_row = json.loads((pathlib.Path(data)/'Production'/'facilities.json').read_text(encoding='utf-8-sig'))[0]
            facility = facility_row['Name']
            with ThreadPoolExecutor(max_workers=1) as worker:
                waiting = worker.submit(call, '/v1/commands',
                    {**query, 'sinceRevision':projection['revision'], 'waitForDisplayChange':True}, key)
                time.sleep(.1)
                check(not waiting.done(),'Display request waits when the revision is unchanged')
                check(call('/status')['online'],'Heartbeat stays responsive during a display subscription')
                call('/v1/commands', {'action':'set_facility_operational','id':'delta-facility',
                    'facility':facility,'operational':False}, key)
                delta = waiting.result(timeout=5)
            complete = call('/v1/commands', query, key)
            check(delta['baseRevision']==projection['revision'] and delta['revision']==complete['revision'],
                'A mutation wakes the display subscription with the expected revision')
            check(merge_patch(projection,delta['projectionPatch'])==complete,
                'Display delta reconstructs the full authoritative view')
            check(facility in complete['economy']['offlineFacilities'],
                'The published display includes the changed facility status')
            delta_bytes, full_bytes = (len(json.dumps(value, separators=(',', ':'))) for value in (delta,complete))
            check(delta_bytes<full_bytes//2,
                'A facility status change sends substantially less than a full snapshot')
            print(f'Projection payload: {delta_bytes} delta bytes versus {full_bytes} full bytes')
            update = {**query, 'sinceRevision':projection['revision']}
            with ThreadPoolExecutor(max_workers=64) as clients:
                requests = [clients.submit(call, '/v1/commands', update, key) for _ in range(64)]
                check(call('/status')['online'], 'Heartbeat responds during 64 display requests')
                replies = [pending.result() for pending in requests]
            check(all(reply.get('baseRevision') == projection['revision'] for reply in replies),
                'All 64 clients receive deltas from a shared baseline')
            call('/shutdown',{},key); check(process.wait(timeout=20)==0,'Recovered service checkpoints cleanly')
        finally:
            if process.poll() is None: process.terminate(); process.wait(timeout=20)
print(f'{checks} actual UE HTTP cross-process checks passed')
