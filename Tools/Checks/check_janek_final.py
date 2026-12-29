"""Check one JanekApronProbe launcher circuit. Pass the directory containing client.log."""
import json
import math
from pathlib import Path
import re
import sys


def check(directory):
    text = (directory / "client.log").read_text(encoding="utf-8", errors="replace")
    for marker in ("SurfaceCircuit autoland accepted=1", "Local runway circuit",
                   "recovery released after parking", "[AirfieldATIS] Janek Station"):
        if marker not in text:
            raise ValueError(f"Missing {marker}")
    parked = re.findall(r"verified parked design=([^\r\n]+)", text)
    if len(parked) != 1 or ": Error:" in text or "Belly landing" in text:
        raise ValueError("Expected one clean recovery and parking confirmation")

    if parked[0] in {"Eagle", "Thunderbolt", "Stormhawk", "Falcon"}:
        pattern = re.findall(r"\[PatternSpeed\] limit=(\S+) actual=(\S+) hud=(\S+)", text)
        if not pattern:
            raise ValueError("Missing restricted approach samples")
        settled = 0
        for row in pattern:
            cap, actual, hud = map(float, row)
            if not all(map(math.isfinite, (cap, actual, hud))) or max(actual, hud) > cap + .001:
                raise ValueError(f"Approach overspeed {row}")
            if cap <= 130.001:
                settled += 1
        if settled < 20:
            raise ValueError("Approach did not settle below the traffic limit")

    speeds = []
    times = []
    elapsed = error = 0.0
    for line in text.splitlines():
        if "[RunwaySpeed]" not in line:
            continue
        data = dict(pair.split("=") for pair in line.split("[RunwaySpeed] ")[1].split())
        dt, travel, hud, contact = (float(data[key]) for key in ("dt", "travel", "hud", "contact"))
        if dt < 1e-6 or not all(math.isfinite(x) for x in (dt, travel, hud, contact)):
            raise ValueError(f"Invalid sample {line}")
        actual = travel / dt
        error = max(error, abs(actual - hud), abs(actual - contact))
        speeds.append(actual)
        times.append(elapsed + dt / 2)
        elapsed += dt

    if len(speeds) < 20 or error > 0.01 or max(speeds) > 310:
        raise ValueError(f"Check samples={len(speeds)}, error={error}, peak={max(speeds, default=0)}")
    # Each sample spans its own airborne interval, including partial touchdown.
    entry = float(re.findall(r"Runway final entry=([0-9.]+)", text)[-1])
    if abs(speeds[0] - entry) > .02 or abs(speeds[-1] - min(entry, 50.0)) > .02:
        raise ValueError(f"Entry or touchdown mismatch {entry} -> {speeds[0]} ... {speeds[-1]}")
    rates = [(b-a)/(v-u) for a,b,u,v in zip(speeds,speeds[1:],times,times[1:])]
    jerk = [2*(b-a)/(v-u) for a,b,u,v in zip(rates,rates[1:],times,times[2:])]
    if max(rates) > .01 or min(rates) < -6 or max(map(abs, jerk)) > 2:
        raise ValueError(f"Check acceleration {min(rates)} ... {max(rates)}, jerk {max(map(abs, jerk))}")
    return dict(ship=parked[0], frames=len(speeds), seconds=elapsed,
                peak=max(speeds), touchdown=speeds[-1], max_error=error,
                peak_deceleration=-min(rates), peak_abs_jerk=max(map(abs, jerk)))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    try:
        print(json.dumps(check(Path(sys.argv[1])), indent=2))
    except (KeyError, ValueError, OSError) as exc:
        sys.exit(str(exc))
