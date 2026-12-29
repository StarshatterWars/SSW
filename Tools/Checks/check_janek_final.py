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

    speeds = []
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
        elapsed += dt

    if len(speeds) < 20 or error > 0.01 or max(speeds) > 310:
        raise ValueError(f"Check samples={len(speeds)}, error={error}, peak={max(speeds, default=0)}")
    # Docking can shorten the last step. It may slow down but must never spike up.
    jumps = [abs(b - a) for a, b in zip(speeds[:-2], speeds[1:-1])]
    jumps.append(max(0.0, speeds[-1] - speeds[-2]))
    if max(jumps) > 5:
        raise ValueError(f"Final speed discontinuity of {max(jumps):.3f} m/s")
    return dict(ship=parked[0], frames=len(speeds), seconds=elapsed,
                peak=max(speeds), max_error=error, max_jump=max(jumps))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    try:
        print(json.dumps(check(Path(sys.argv[1])), indent=2))
    except (KeyError, ValueError, OSError) as exc:
        sys.exit(str(exc))
