from pathlib import Path
import subprocess as sp,time,json,sys,re
severe = '--severe' in sys.argv[3:]
delay_min, delay_max, loss = (150,350,15) if severe else (80,160,5)
baseline = 'dup' if severe else 'clean'
root=Path(__file__).resolve().parents[2]
run=root/'Saved/FlightWSL'/time.strftime('%H%M%S')
run.mkdir(parents=True)
print(run,flush=True)
cfg=run/'settings.json'
cfg.write_text(json.dumps(dict(schema=1,revision=1,economy=dict(endpoint='http://127.0.0.1:18981',autoStartLocal=False))))
procs=[]
def launch(n,args):
 a=['C:/UE/UnrealEngine-5.8.4/Engine/Binaries/Win64/UnrealEditor-Cmd.exe',str(root/'StarshatterWars.uproject'),*args,'-DisablePython','-unattended','-nop4','-nosound','-nosplash','-NoLiveCoding','-SSWSpectatorTrace','-SSWLogging','-stdout','-abslog='+str(run/(n+'.log')),'-UserDir='+str(run/n),'-SSWServicesConfig='+str(cfg),'-SSWEconomyStateDir='+str(run/'adapter')]
 p=sp.Popen(a,stdout=open(run/(n+'.out'),'wb'),stderr=sp.STDOUT,creationflags=sp.CREATE_NO_WINDOW)
 procs.append(p)
def read(n):
 f=run/(n+'.log')
 return f.read_text(errors='replace') if f.exists() else ''
service=sp.Popen(['wsl.exe','-d','Ubuntu','--exec','bash','Tools/FractalVerse/flight_service.sh',str(run.relative_to(root).as_posix()),Path(sys.argv[1]).resolve().relative_to(root).as_posix(),Path(sys.argv[2]).resolve().relative_to(root).as_posix()],cwd=root,stdout=open(run/"wsl.log","wb"),stderr=sp.STDOUT,creationflags=sp.CREATE_NO_WINDOW)
try:
 for _ in range(90):
  if (run/'heartbeats.log').exists():break
  if service.poll()!=None:raise RuntimeError('WSL service exited')
  time.sleep(1)
 else:raise RuntimeError('WSL startup timeout')
 launch('host',['/Game/Maps/Transition?game=/Script/StarshatterWars.FractalVerseGameMode','-server','-SSWFractalVerseServer','-MULTIHOME=127.0.0.1','-port=18983','-FractalVerseSaveDir='+str(run/'world'),'-FractalVerseTestSeconds=350','-NullRHI'])
 for _ in range(130):
  if 'listening on port 18983' in read('host').lower():break
  assert procs[0].poll()==None
  time.sleep(1)
 else: raise RuntimeError('no host')
 for n,args in [(baseline,['-PktDup=5','-PktLoss=5'] if severe else []),
                ('lag',[f'-PktIncomingLagMin={delay_min}',f'-PktIncomingLagMax={delay_max}',f'-PktIncomingLoss={loss}'])]:
  launch(n,['127.0.0.1:18983?FractalVerseProtocol=1','-game','-SSWFractalVerseClient','-RenderOffscreen','-windowed','-ResX=640','-ResY=360','-NoVSync','-ExecCmds=t.MaxFPS 60',*args])
  time.sleep(3)
 for i in range(175):
  if (run/'stop').exists():break
  assert all(p.poll() is None for p in procs),[p.poll() for p in procs]
  if i%5==0:
   counts=[read(n).count(tag) for n,tag in [('host','[TraceSource]'),(baseline,'[FlightTrace]'),('lag','[FlightTrace]')]]
   print(i,counts,flush=True)
   if min(counts[1:])>0:
    if 'begin' not in globals():begin=i
    if i-begin>=70:
     (run/'discovery.json').write_bytes((run/'world/status.json').read_bytes())
     break
  time.sleep(1)
 else:raise RuntimeError('No simultaneous flight telemetry')
finally:
 if (run/'world/status.json').exists():
  (run/'world/shutdown.request').write_text(json.loads((run/'world/status.json').read_text(encoding='utf-8-sig'))['instance'])
 for p in procs[1:]:
  if p.poll()==None:p.terminate()
 for p in procs:
  try:p.wait(timeout=20)
  except sp.TimeoutExpired:p.terminate()

 (run/'stop').touch()
 service.wait(timeout=30)
 assert service.returncode==0
assert json.loads((run/'discovery.json').read_text(encoding='utf-8-sig'))['connectedClients']==2
import sys,json,math,statistics as st
from pathlib import Path
d=run
results={}
for n in [baseline,'lag']:
 lines=(d/(n+'.log')).read_text(errors='replace').splitlines()
 a=[list(map(float,l.split('[FlightTrace] ')[1].split())) for l in lines if '[FlightTrace] ' in l]
 if n=='lag':
  for setting in [f'PktIncomingLagMin set to {delay_min}',f'PktIncomingLagMax set to {delay_max}',f'PktIncomingLoss set to {loss}']:
   assert any(setting in l for l in lines)
 elif severe:
  assert all(any(setting in line for line in lines) for setting in ['PktDup set to 5','PktLoss set to 5'])
 a=[r for r in a if r[0]-a[0][0]>5]
 def pct(x):return round(sorted(x)[int(len(x)*.95)],3)
 pairs=list(zip(a,a[1:]))
 out={'frames':len(a),'duration':round(a[-1][0]-a[0][0],2),'p95_ms':pct([(v[0]-u[0])*1000 for u,v in pairs]),'unique_samples':len(set(v[2] for v in a)),'snaps':sum(r[9]+r[10] for r in a)}
 for k,j in [('ship',3),('camera',5),('prediction',7)]:
  dx=[v[j]-u[j] for u,v in pairs]
  speed=[(v[j]-u[j])/(v[1]-u[1]) for u,v in pairs if v[1]>u[1]]
  out[k]=dict(backwards=sum(x<-.001 for x in dx),holds=sum(abs(x)<.001 for x in dx),min_speed=round(min(speed),2),max_speed=round(max(speed),2),p95_speed_error=pct([abs(x-100) for x in speed]))
 results[n]=out
print(json.dumps(results,indent=2))
(d/'results.json').write_text(json.dumps(results,indent=2))
for out in results.values():
 assert out['duration']>60 and out['snaps']==0 and not out['ship']['backwards'] and not out['camera']['backwards']
 assert out['ship']['p95_speed_error'] < 10., 'Sustained ship speed error above 10 m/s'
