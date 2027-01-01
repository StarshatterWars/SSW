"""Moderate only the disposable WSL fixture, never an external endpoint."""
import json
import os
from pathlib import Path
import secrets
import sys
import tempfile
import urllib.request
import urllib.error
from pilot_registry import running,pkg,route


def change(call,ref,flag,status=200,authorized=True):
    assert call.endpoint.startswith("http://127.0.0.1:")
    body=dict(reference=ref,**(flag if isinstance(flag,dict) else {"logout":flag} if isinstance(flag,str) else {"banned":flag}))
    request=urllib.request.Request(call.endpoint+"/v1/ops/moderate",
        json.dumps(body).encode(),
        {"X-SSW-Moderation":os.environ["SSW_MODERATION_KEY"] if authorized else "denied",
         "X-SSW-Ops":"pilot-status","Content-Type":"application/json"})
    try:
        result=urllib.request.build_opener(urllib.request.ProxyHandler({})).open(request,timeout=5)
    except urllib.error.HTTPError as error:
        result=error
    with result:
        assert result.status==status,(result.status,status)
        if status==200:
            assert json.load(result)==(dict(ok=True,reference=ref,deleted=True) if "delete" in body else dict(ok=True,**body))


if __name__=="__main__":
    os.environ["SSW_MODERATION_KEY"]=secrets.token_hex(32)
    exe=Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as tmp:
        state=Path(tmp)
        with running(exe,pkg.DATA,state) as call:
            world=pkg.bootstrap(call,state)
            pilot=dict(principal="EOS:"+"d"*32,authorityId="b"*32,worldId=world)
            call(route,dict(pilot,action="register"),regional=True)
            session=dict(pilot,sessionId="c"*32,action="acquire")
            call(route,session,regional=True)
            ref=call("/v1/ops/roster",regional=True)["Pilots"][0][1]
            change(call,ref,True,403,False)
            change(call,"a"*16,True,400)
            call(route,session,regional=True)
            change(call,ref,True)
            change(call,ref,True)
            assert call("/v1/ops/roster",regional=True)["Pilots"][0][10]=="Yes"
            call(route,session,409,regional=True)
            update=dict(session,action="sync",version="0",payload="R1ZBUw=="*4)
            call(route,update,409,regional=True)
        with running(exe,pkg.DATA,state) as call:
            call(route,session,409,regional=True)
            assert call("/v1/ops/roster",regional=True)["Pilots"][0][10]=="Yes"
            change(call,ref,False)
            call(route,update,409,regional=True)
            call(route,dict(session,sessionId="f"*32),regional=True)
            assert call("/v1/ops/roster",regional=True)["Pilots"][0][10]=="No"
            handle=call("/v1/ops/roster",regional=True)["Pilots"][0][11]
            assert len(handle)==16
        with running(exe,pkg.DATA,state) as call:
            assert call("/v1/ops/roster",regional=True)["Pilots"][0][11]==handle
            change(call,ref,handle,403,False)
            change(call,ref,handle)
            call(route,dict(session,sessionId="f"*32),409,regional=True)
            call(route,dict(update,sessionId="f"*32),409,regional=True)
            assert call("/v1/ops/roster",regional=True)["Pilots"][0][10:]==["No",""]
            fresh=dict(session,sessionId="a"*32)
            call(route,fresh,regional=True)
            change(call,ref,handle,400)
            call(route,fresh,regional=True)
            print("PASS force logout, immediate login and stale logout rejected")
            print("PASS moderation authorization, ban, restart, unban, old session revoked")

            delete={"delete":"Cadet"}
            change(call,ref,delete,403,False)
            change(call,ref,delete,409)
            call(route,dict(fresh,action="release",version="0",payload="R1ZBUwAA"*4),regional=True)
            change(call,ref,{"delete":"Wrong pilot"},400)
            change(call,ref,delete)
            assert not call("/v1/ops/roster",regional=True)["Pilots"]
            call(route,dict(pilot,action="migrate"),409,regional=True)
            call(route,dict(fresh,action="sync",version="0",payload="R1ZBUwAA"*4),400,regional=True)
        with running(exe,pkg.DATA,state) as call:
            assert call(route,fresh,regional=True)["missing"]
            assert call(route,dict(pilot,action="register"),regional=True)["created"]
            assert "payload" not in call(route,fresh,regional=True)
            assert call("/v1/ops/roster",regional=True)["Pilots"][0][1]!=ref
            change(call,ref,delete,400)
            print("PASS offline deletion, confirmation, stale writes, restart, new account and old reference rejection")
