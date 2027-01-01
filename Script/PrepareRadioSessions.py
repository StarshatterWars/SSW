"""Prepare spoken-only Audiate batches without touching recorded masters."""
import csv
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "ArtSource/Audio/Vox"
SHEETS = ROOT / "RecordingBatch"
DIGITS = "zero one two three four five six seven eight nine".split()


def read(name):
    with (SHEETS / name).open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream))


def spoken(text):
    text = re.sub(r"[0-9]+", lambda m: " ".join(DIGITS[int(d)] for d in m[0]), text.strip())
    if text == "This is":
        return text + ","
    return text if text.endswith((".", "?", "!")) else text + "."


def prepare(cast):
    number = int(cast["Bank"])
    name = cast["MetaHuman"]
    voice = cast["Audiate voice"]
    rows = read(f"Radio-{number:02}.csv")
    commands = [r["Take"] for r in read("RadioCommands.csv")]
    lookup = {r["Take"]: r for r in rows}
    assert len({name.casefold() for name in lookup}) == len(rows)
    assert len(set(commands)) == len(commands) and "acknowledged" in commands
    assert all(r["Bank"] == str(number) and r["MetaHuman"] == name and r["Audiate"] == voice for r in rows)
    out = ROOT / "Audiate" / str(number) / "Session"
    out.mkdir(parents=True, exist_ok=True)
    groups = [
        ("Reference", [lookup["acknowledged"]]),
        ("Commands", [lookup[k] for k in commands if k != "acknowledged"]),
        ("Radio", [r for r in rows if r["Take"] not in commands]),
    ]
    index = []
    scripts = []
    for label, group in groups:
        for start in range(0, len(group), 32):
            batch = group[start:start+32]
            filename = f"{len(scripts):03d}-{label}.txt"
            lines = []
            for i, row in enumerate(batch, 1):
                text = spoken(row["Spoken"])
                assert text.strip(" .!?") and len(text.splitlines()) == 1
                lines.append(text)
                index.append({"Script": filename, "Line": i, "Say": text,
                              "WAV": row["Take"] + ".wav", **row})
            scripts.append(filename)
            (out / filename).write_text("\n\n".join(lines) + "\n", encoding="utf-8")
    assert len(index) == len(rows)
    with (out / "Takes.csv").open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=index[0].keys())
        writer.writeheader()
        writer.writerows(index)
    for item in index:
        lines = (out / item["Script"]).read_text(encoding="utf-8").strip().split("\n\n")
        assert lines[item["Line"] - 1] == item["Say"]
    (out / "README.md").write_text(f"""# {name} / Bank {number} / {voice}

{len(index):,} takes. Use 000 for the acknowledged.wav reference if it has not been recorded yet.
Start with 001 and 002 for the other {len(commands)-1} commands. Continue in numerical order through {scripts[-1]}.
Each text file has up to 32 takes. Only the spoken lines go into Audiate. Leave a pause between paragraphs.
Use the same voice settings throughout. Export dry mono WAV at 44.1 kHz, 16 bit.
Save batch audio separately from the numbered legacy banks. Check the boundaries by ear before splitting.
Takes.csv maps each paragraph to its WAV filename, original text and Unreal asset. Keep repeated readings with separate destinations.
Read digits individually, including leading zeroes. Give “This is” a rising lead-in. Check unusual names before accepting takes.
Keep the original masters and wait for review before importing.
""", encoding="utf-8")
    print(number, name, len(index), "verified takes", len(scripts)-1, "recording batches plus one reference")


if __name__ == "__main__":
    for cast in read("Casting.csv"):
        prepare(cast)
