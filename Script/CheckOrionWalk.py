"""Check native 1080p OrionDeckProbe walks, one log per run."""
import argparse
import re
from pathlib import Path


def check(log, *, verify_vsm=False):
    def require(condition, reason):
        if not condition:
            raise ValueError(reason)

    if verify_vsm:
        require('GPU crash detected' not in log and 'DXGI_ERROR_DEVICE_' not in log
                and 'Log file closed,' in log, 'GPU fault or incomplete capture')
        for key, expected in [('r.Shadow.Virtual.Enable', '1'),
                              ('r.Shadow.Virtual.NonNanite.Batch', '0')]:
            values = re.findall(r'Set CVar \[\[' + re.escape(key) + r':(\d+)\]\]', log)
            live = re.findall(r'OrionWalkSetting ' + re.escape(key) + r'=(\d+)', log)
            require(values and values[-1] == expected and all(x == expected for x in live),
                    f'expected {key}={expected}')

    decks = set(re.findall(r'-OrionWalkDeck=(\d+)\b', log))
    require(len(decks) == 1 and '-OrionDeckProbe' in log, 'expected one deck probe')
    deck = int(decks.pop())
    require(1 <= deck <= 14, 'unsupported probe')
    require(re.findall(r'OrionResolution X=([.\d]+) Y=([.\d]+)', log) ==
            [('1920.000', '1080.000')], 'expected one 1920x1080 run')
    for key, expected in [('r.ScreenPercentage', 100), ('r.DynamicRes.OperationMode', 0)]:
        values = re.findall(re.escape(key) + r' = "([.\d]+)"', log)
        require(values and all(float(v) == expected for v in values), key)

    # End second, timed duration, forward axis, sign in ship-local coordinates.
    if deck == 2:
        legs = [(69, 6, 0, 1)]
        if '-OrionWindowsOnly' not in log:
            legs = [(23, 12, 1, -1), (44, 12, 1, 1)] + legs
    elif deck == 3:
        # Four static inspection stops precede the port and starboard walks.
        legs = [(67, 4, 0, 1), (80, 4, 0, 1)]
    elif deck == 11:
        legs = [(15, 4, 0, 1), (28, 4, 1, 1), (41, 4, 0, -1)]
    elif deck < 12:
        legs = [(15, 4, 0, 1), (28, 4, 0, -1 if deck in (1, 10) else 1)]
    else:
        signs = {12: [-1, 1], 13: [1, -1], 14: [-1, -1]}[deck]
        if deck == 13 and '-OrionBaysOnly' not in log:
            signs = [-1]*3 + [1]*3
        legs = [(15 + 13*i, 4, 1, sign) for i, sign in enumerate(signs)]

    selection = set(re.findall(r'-OrionSingleLeg=(\d+)\b', log))
    require(len(selection) <= 1, 'multiple leg selectors')
    if selection:
        index = int(selection.pop()) - (4 if deck == 3 else 0)
        require(0 <= index < len(legs) and '-OrionWindowsOnly' not in log, 'invalid leg')
        legs = [legs[index]]
        final_sample = legs[0][0] + (2 if deck == 2 and index == 2 else 4)
    else:
        final_sample = 71 if deck == 2 else legs[-1][0]+5

    samples = {}
    for t, x, y, z, floor, focus in re.findall(
            r'OrionProbe t=(\d+) p=X=([-.\d]+) Y=([-.\d]+) Z=([-.\d]+) floor=(\d) focus=(\d)', log):
        require(int(t) not in samples, 'duplicate probe second')
        samples[int(t)] = (float(x), float(y), float(z), floor == focus == '1')
    require(final_sample in samples, 'route ended early')
    budgets = re.findall(r'OrionBudget t=(\d+) frames=(\d+) fps=[.\d]+ p95=([.\d]+) max=[.\d]+ good=(\d+) unfocused=(\d+)', log)
    require([int(b[0]) for b in budgets] == [leg[0] for leg in legs], 'unexpected or missing measured leg')
    summary = []
    for (end, duration, axis, sign), (_, count, p95, good, missed) in zip(legs, budgets):
        points = [samples.get(t) for t in range(end-duration, end+1)]
        require(int(missed) == 0 and all(p and p[3] for p in points),
                f't={end} missing sample, lost floor or lost focus')
        steps = [sign * (b[axis]-a[axis]) for a,b in zip(points, points[1:])]
        # Walking is about 155 cm/s. Allow slack for input ramp and sample timing.
        require(all(50 <= step <= 250 for step in steps), f't={end} stalled, reversed or jumped')
        n, ok = int(count), int(good)
        require(0 < n and 0 <= ok <= n, 'invalid frame counts')
        summary.append(f'D{deck:02} t={end} {sum(steps)/100:.2f} m {ok}/{n} {100*ok/n:.2f}% p95 {p95} ms')
        require(ok*100 >= n*95, summary[-1] + ' below 95%')
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    failed = False
    parser.add_argument('--verify-vsm', action='store_true',
                        help='require a completed Windows run with virtual shadows and per-light culling')
    args = parser.parse_args()
    for path in args.logs:
        try:
            print(path.parent.name, *check(path.read_text(encoding='utf8', errors='replace'), verify_vsm=args.verify_vsm), sep='\n  ')
        except (ValueError, OSError) as exc:
            print(f'FAIL {path}: {exc}')
            failed = True
    raise SystemExit(int(failed))
