"""Disposable WSL Ops mirror for campaign exercises. Loopback only."""
import json, os, secrets, shutil, sys, tempfile, time
from pathlib import Path
from urllib.parse import urlsplit
from http.server import BaseHTTPRequestHandler, HTTPServer
import urllib.request as http
import urllib.error
import packaged_fleet as pkg
from timeline_audit import running
sys.path.insert(0,str(pkg.ROOT/"EconomyServer"))
from admin_report import collect

site=pkg.ROOT/"Website/ops-private"
assets={"index.html":"text/html; charset=utf-8","ops.css":"text/css","ops.js":"text/javascript","roster.js":"text/javascript"}
assets.update({f"campaign{i}.png":"image/png" for i in (2,3,4,5)})
hosts={"localhost:18872","127.0.0.1:18872"}
class Mirror(BaseHTTPRequestHandler):
    def send(self,body,mime):
        self.send_response(200)
        self.send_header("Content-Type",mime)
        self.send_header("Cache-Control","no-store")
        self.send_header("Content-Length",str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def do_GET(self):
        if self.headers.get("Host") not in hosts:return self.send_error(403)
        if urlsplit(self.path).path in ("/","/ops"):
            self.send_response(302)
            self.send_header("Location","/ops/#campaigns")
            return self.end_headers()
        path=urlsplit(self.path).path.removeprefix("/ops/") or "index.html"
        if path=="combat.json":
            report=root/"combat-display.json"
            return self.send(report.read_bytes() if report.exists() else b'{"status":"Preparing headless simulation"}',"application/json")
        if path in assets:return self.send((site/path).read_bytes(),assets[path])
        if path=="status.json":return self.send(json.dumps(collect(state,port)).encode(),"application/json")
        self.send_error(404)
    def do_POST(self):
        if (self.path!="/ops/moderate" or self.headers.get("Origin")!="http://"+self.headers.get("Host","") or
            self.headers.get("Host") not in hosts or self.headers.get("X-SSW-Ops")!="pilot-status"):
            return self.send_error(403)
        size=int(self.headers.get("Content-Length",0))
        if not 0<size<=256:return self.send_error(400)
        body=self.rfile.read(size)
        if set(json.loads(body))!={"campaignAction","reference","revision"}:return self.send_error(403)
        req=http.Request(call.endpoint+"/v1/ops/moderate",body,{"Content-Type":"application/json",
            "X-SSW-Moderation":os.environ["SSW_MODERATION_KEY"],"X-SSW-Ops":"pilot-status"})
        try:
            with http.build_opener(http.ProxyHandler({})).open(req,timeout=10) as response:self.send(response.read(),"application/json")
        except urllib.error.HTTPError as err:self.send_error(err.code)

if __name__=="__main__":
    os.environ["SSW_MODERATION_KEY"]=secrets.token_hex(32)
    with tempfile.TemporaryDirectory(prefix="campaign-lab-") as tmp:
        root=Path(tmp)
        state=root/"adapter"
        state.mkdir()
        data=root/"data"
        for item in (pkg.ROOT/"EconomyServer/universe-catalog.txt").read_text().splitlines():
            if not item or item.startswith("#"):continue
            (data/item).parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(pkg.DATA/item,data/item)
        shutil.copytree(pkg.DATA/"Campaigns/OOB",data/"Campaigns/OOB",dirs_exist_ok=True)
        file=data/"Agents/mission_titles.json"
        titles=json.loads(file.read_bytes())
        for c in "2345":
            times=titles["missionStartSeconds"][c]
            gaps=sorted(set(times.values()))
            for key in times:times[key]=gaps.index(times[key])
        file.write_text(json.dumps(titles))
        with running(Path(sys.argv[1]),data,state) as call,HTTPServer(("127.0.0.1",18872),Mirror) as server:
            pkg.bootstrap(call,state)
            port=urlsplit(call.endpoint).port
            print(root,port,flush=True)
            server.timeout=1
            until=time.monotonic()+28800
            while time.monotonic()<until and not (root/"stop").exists():server.handle_request()
