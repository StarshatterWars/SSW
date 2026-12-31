"""Read-only campaign checks for the flight schools and emergency reserve."""
import json
from pathlib import Path

data = Path(__file__).resolve().parents[2] / "Content/GameData"
base = data / "Campaigns"


def load(path):
    return json.loads(path.read_bytes())


lore = load(data / "Lore/BlueDrift.json")["Entries"]
ships = {row["ShipName"] for row in load(data / "Ships/ships.json")}
campaigns = [(2, 510, "Dantari", "Marak"), (3, 250, "Terellian", "Jarnell"), (5, 680, "Marakan", "Marak")]
for campaign, event, side, world in campaigns:
    folder = base / f"{campaign:02}"
    [action] = [a for a in load(folder / "actions.json")["actions"]
                if a["id"] == event and a["type"] == "event"]
    [mission] = [load(path) for path in (folder / "Story").glob("*Reserve.json")]
    assert mission["storyUnlockScene"] == action["scene"] and action["scene"]
    assert mission["requiredEmpire"] == side and mission["storyCampaignId"] == campaign
    assert mission["id"] == campaign * 1000 + 291 and mission["once"]
    assert mission["missionRegion"] == mission["missionSystem"] == world
    assert mission["displayType"] == "PlayerMission" and not mission["scene"]
    pilot, yard, attacker = mission["element"]
    assert pilot["player"] and pilot["iFFCode"] == yard["iFFCode"] != attacker["iFFCode"]
    assert all(e["design"] in ships for e in mission["element"])
    assert [(x["action"], x["objectiveName"]) for x in pilot["instruction"]] == [
        ("Defend", yard["name"]), ("Intercept", attacker["name"])]
    assert attacker["instruction"][0]["objectiveName"] == yard["name"]
    print(mission["missionName"], "unlocks at", action["scene"], "for", side)

for n, navy in enumerate(["Alliance", "Hegemony"]):
    roster = load(base / "OOB" / (navy + ".json"))
    [reserve] = [g for g in roster if g["Type"] == "FLEET" and g["Id"] == 91 + n]
    [yard] = [g for g in roster if g["Type"] == "STATION" and g["Id"] == (8903 if n else 8900)]
    assert reserve["Intel"] == "RESERVE" and reserve["Region"] == yard["Region"]
    assert len({tuple(u["UnitLoc"].values()) for u in reserve["Unit"]}) == 16
    for role, count in [("Carrier", 10), ("Destroyer", 2), ("Frigate", 4)]:
        assert sum(u["UnitClass"] == role for u in reserve["Unit"]) == count
    for g in roster:
        if (g["Type"], g["Id"]) in [("FLEET", 91+n), ("STATION", 901+n), ("CARRIER_GROUP", 81+n)]:
            for u in g["Unit"]:
                assert u["UnitDesign"] in ships and u["UnitCount"] == 1
                assert "-" + u["UnitRegnum"] + " " + u["UnitName"] in lore[n+1]["Body"]
    print(navy, "reserve, operational group and school match tactical reference")

for directory, carrier, squadron in [("01", "Mentor", "Kestrels"), ("Training/Marakan", "Varkesh", "Ash Talons"),
                                     ("Training/Dantari", "Varkesh", "Ember Drakes")]:
    folder = base / directory
    rows = [m for m in load(folder / "missions.json")["rows"] if m["id"] != 100]
    assert [m["id"] for m in rows] == [101, 900003, 102, 103, 104, 105, 106, 107]
    assert [m["script"] for m in rows] == ["T1", "T2", "T3", "T4", "T5", "AT1", "AT2", "AT3"]
    for i, row in enumerate(rows):
        lesson = load(folder / "Scenes" / (row["script"] + ".json"))
        assert lesson["id"] == row["id"] and lesson["scene"] == row["script"]
        if i < 3:
            [pilot] = [e for e in lesson["element"] if e["player"]]
            assert pilot["squadron"] == squadron
            assert any(e["name"] == squadron and e["carrier"] == carrier for e in lesson["element"])
            assert carrier in lesson["briefingVoiceOver"]
    print(directory, "all eight lessons and carrier postings verified")
