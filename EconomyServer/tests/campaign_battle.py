"""Packaged headless fleet checkpoint on a disposable campaign timeline."""
from campaign_play import *
import os
pkg.STAGE=Path(os.environ["SSW_REGION_STAGE"])
pkg.BINARY=pkg.ROOT/"Binaries/Linux/FractalVerse"
out=root/("worker-"+uuid.uuid4().hex)
out.mkdir()
binary=pkg.setup(out)
team=join("3",uuid.uuid4().hex[:5],2)
link=team[0]
for key in ["3001","3002"]:link.debrief(start(link,key,["A","B"]),primary)
a=start(link,"FS_Defend_Titan.json",["A","B"])
def titan():
    rows=link.request("regional",action="fleet_view",region="Borova")["near"]
    return next(f for f in rows if "Alliance/3" in f["hulls"])
before=titan()
print("Titan",before["id"],before["region"],before["owner"],before["hulls"]["Alliance/3"]["damage"],out)
w=Worker(binary,adapter,out/"tactical","Borova",18951,("-SSWManagedFleet",))
try:
    pkg.wait_for(w.heartbeat,w.proc,80)
    # Exercise the packaged ship simulation and the actual handoff loop.
    # Only the mission objective event is supplied by the test driver.
    from concurrent.futures import ThreadPoolExecutor
    from region_pool import publish
    with ThreadPoolExecutor(max_workers=1) as pool:
        result=pool.submit(link.run,w,[before["id"]],a,60)
        def checked():
            if result.done():result.result()
            row=titan()
            return row["owner"]=="regional" and row["worker"]==w.instance and row["version"]>=before["version"]+3
        pkg.wait_for(checked,w.proc,35)
        order=json.loads((w.world/"sortie-order.json").read_bytes())
        assert order["attemptId"]==a and order["campaign"]==3
        publish(w.world/"sortie-result.json",dict(order,events=primary))
        assert result.result(timeout=40)["operationResult"]==dict(success=True,titanAlive=True)
    after=titan()
    assert after["owner"]=="universe" and after["version"]>before["version"]
    assert after["hulls"]["Alliance/3"]["damage"]<1
    assert link.request("state")["campaign"]["operations"]["titan"]=="saved"
    print("PASS Titan after packaged fleet return",after["version"],after["hulls"]["Alliance/3"]["damage"])
finally:
    w.stop()
    for member in team:member.request("leave")
