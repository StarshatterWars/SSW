import numpy as np, json
from pathlib import Path

root = Path(__file__).resolve().parents[2] / "Saved/OrionQA"
data = json.loads((root / "kitPose.json").read_text())


def qmul(a, b):
    x, y, z, w = a
    u, v, t, s = b
    return np.array(
        [
            w * u + x * s + y * t - z * v,
            w * v + y * s + z * u - x * t,
            w * t + z * s + x * v - y * u,
            w * s - x * u - y * v - z * t,
        ]
    )


def inv(a):
    return a * [-1, -1, -1, 1]


def rot(a, p):
    return qmul(qmul(a, np.r_[p, 0]), inv(a))[:3]


def axis(a, t):
    return np.r_[a * np.sin(t * 0.5), np.cos(t * 0.5)]


def fk(row, side):
    pos = np.zeros(3)
    q = np.array([0, 0, 0, 1.0])
    j = {}
    for bone in (
        ["root", "pelvis"]
        + [f"spine_0{i}" for i in range(1, 6)]
        + [b + "_" + side for b in ("clavicle", "upperarm", "lowerarm", "hand")]
    ):
        r = np.array(row[bone])
        pos = pos + rot(q, r[:3])
        q = qmul(q, r[3:])
        j[bone.split("_")[0]] = (pos, q)
    return j


patch = {}
for name, rows in data.items():
    changes = {}
    for s in "lr":
        elbows = []
        after = []
        angles = []
        frames = []
        for row in rows:
            joints = fk(row, s)
            h = joints["hand"][0]
            e = joints["lowerarm"][0]
            a = joints["upperarm"][0]
            along = (h - a) / np.linalg.norm(h - a)
            pivot = a + along * np.dot(e - a, along)
            arc = e - pivot
            # Swivel the elbow around the shoulder-to-wrist line. Penalize wide and
            # elevated elbows, then smooth the correction over nearby animation keys.
            samples = np.linspace(-0.68, 0.68, 101)
            points = (
                pivot
                + np.cos(samples[:, None]) * arc
                + np.sin(samples[:, None]) * np.cross(along, arc)
            )
            center = joints["pelvis"][0]
            width = abs(points[:, 0] - center[0])
            cost = (
                np.maximum(0, width - 22) ** 2
                + 0.6 * np.maximum(0, points[:, 2] - e[2]) ** 2
                + samples**2 * 12
            )
            angle = samples[cost.argmin()]
            angles.append(angle)
            elbows.append(abs(e[0] - center[0]))
            frames.append((joints, along))
        smooth = np.convolve(
            np.pad(angles, 3, mode="edge"),
            [0.04, 0.1, 0.21, 0.3, 0.21, 0.1, 0.04],
            "valid",
        )
        for b in ["upperarm_" + s, "hand_" + s]:
            changes[b] = []
        for row, (j, along), t in zip(rows, frames, smooth):
            swivel = axis(along, t)
            for b, newq in [
                (
                    "upperarm",
                    qmul(inv(j["clavicle"][1]), qmul(swivel, j["upperarm"][1])),
                ),
                ("hand", qmul(inv(qmul(swivel, j["lowerarm"][1])), j["hand"][1])),
            ]:
                bone = b + "_" + s
                value = row[bone][:3] + (newq / np.linalg.norm(newq)).tolist()
                changes[bone].append(value)
                row[bone] = value
            check = fk(row, s)
            assert np.linalg.norm(check["hand"][0] - j["hand"][0]) < 0.01
            after.append(abs(check["lowerarm"][0][0] - check["pelvis"][0][0]))
        print(
            name,
            s,
            round(max(elbows), 1),
            round(max(after), 1),
            round(np.max(abs(np.diff(smooth))) * 57, 1),
        )
    # Character placement already uses the authored rise and reach curves.
    changes["pelvis"] = [
        [max(-3, min(3, row["pelvis"][0])), 0.0, 97.0] + row["pelvis"][3:]
        for row in rows
    ]
    patch[name] = changes
(root / "kitAdjust.json").write_text(json.dumps(patch))
