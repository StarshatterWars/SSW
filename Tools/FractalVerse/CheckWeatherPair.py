"""Compare two launcher clients with their WSL server at matching universe stamps."""
from pathlib import Path
from decimal import Decimal
import re
import sys

def read(path, role):
    result = {}
    for line in path.read_text(errors="replace").splitlines():
        if "[RegionalWeather] " + role + " " not in line:
            continue
        data = line.split("[RegionalWeather] " + role + " ", 1)[1]
        if not data.startswith("Janus/Janek Janek "):
            raise ValueError(f"wrong region {data}")
        fields = dict(re.findall(r"(\w+)=([^ ]+)", data))
        stamp = float(fields["tick"])
        if stamp % 5 or fields != result.setdefault(stamp, fields):
            raise ValueError(f"invalid or conflicting weather tick {data}")
    return result

def check(root):
    server = read(root/"server.log", "server")
    first, second = [read(root/"clients"/str(i)/"client.log","client") for i in (1,2)]
    shared = sorted(first.keys() & second.keys() & server.keys())
    print("samples server / clients / shared",len(server),len(first),len(second),len(shared))
    if len(shared)<6 or shared[-1]-shared[0]<25:
        raise ValueError("Too few shared updates")
    if any(first[t]!=second[t] for t in shared):
        raise ValueError("Client observations disagree")
    # The Linux and Windows math libraries can round a reconstructed wind
    # component to adjacent last-place digits. Require identical clients and
    # exact timestamps, seed, pressure, solar hour and cloud on every host.
    peak = Decimal(0)
    for client in (first,second):
        for stamp, fields in client.items():
            observed = fields.copy()
            expected = server[stamp].copy()
            a,b = [list(map(Decimal, values.pop("wind").split(","))) for values in (observed,expected)]
            if len(a)!=3 or len(b)!=3:
                raise ValueError("missing wind components")
            peak=max(peak,*(abs(x-y) for x,y in zip(a,b)))
            if observed!=expected or peak>Decimal("0.00001"):
                raise ValueError(f"mismatched observation {stamp} {fields} {server.get(stamp)}")
    samples=[server[t] for t in shared]
    for name in ("time","wind","pressure","solar"):
        if len({s[name] for s in samples})<2:
            raise ValueError(f"frozen {name}")
    offsets=[float(s["time"])-float(s["tick"]) for s in samples]
    if max(offsets)-min(offsets)>.003:
        raise ValueError("weather drifted off the universe clock")
    print("First",samples[0],"Last",samples[-1])
    print("Peak cross-platform wind component difference (m/s)",peak)
    print("PASS")

if __name__=="__main__":
    check(Path(sys.argv[1]))
