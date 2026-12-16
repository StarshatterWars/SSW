set -eu
base=$PWD
dir=$(mktemp -d)
trap 'rm -rf -- "$dir"' EXIT
cd "$dir"
tar xzf "$base/$2"
sha256sum --check --quiet SHA256SUMS
python3 - "$base/$1" "$base/$3" <<'PY'
import pathlib,sys,time,subprocess,json,urllib.request
folder=pathlib.Path(sys.argv[1])
def call(path,body=None):
 req=urllib.request.Request('http://127.0.0.1:18981/'+path,data=None if body is None else json.dumps(body).encode(),headers={'Content-Type':'application/json','X-SSW-Authority':key})
 return json.load(urllib.request.urlopen(req,timeout=10))
key=''
p=subprocess.Popen(['./FractalEconomy','--data','GameData','--state','state','--await-bootstrap','--port','18981'],stdout=open("service.log","w"))
try:
 for _ in range(200):
  if p.poll()!=None:raise RuntimeError('WSL service exited')
  try: s=call('status');break
  except OSError:time.sleep(.1)
 key=pathlib.Path('state/authority.key').read_text()
 data=json.loads(pathlib.Path(sys.argv[2]).read_text(encoding='utf-8-sig'))
 assert call('v1/commands',{'action':'bootstrap_npc','format':'SSW-UE-NPC-1','sourceId':'local-multiplayer','handoffId':'spectator-test','snapshot':data})['ok']
 s=call('status')
 assert s['npcAuthorityActive']
 print(s['worldId'],flush=True)
 for i in range(1200):
  if (folder/'stop').exists():break
  if i%2==0:
   s=call('status')
   with (folder/'heartbeats.log').open('a') as f:print(s['serverUtc'],s['worldId'],s['revision'],s['npcAuthorityActive'],file=f)
  time.sleep(1)
 assert call('shutdown',{})['ok']
 print('shutdown',p.wait(timeout=15))
finally:
 if p.poll() is None:p.terminate();p.wait()
PY
