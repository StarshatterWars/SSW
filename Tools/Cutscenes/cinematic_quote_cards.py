"""Render editable campaign quotations in the battle video's black-card style."""
from __future__ import annotations

import json
from pathlib import Path

from render_cutscenes import ROOT

SECONDS = 4.1


def load_quote(campaign: int, scene: str) -> dict:
    path = ROOT / f"Content/GameData/Campaigns/{campaign:02d}/cinematic_quotes.json"
    return json.loads(path.read_text(encoding="utf-8"))[scene]


def card_duration(quote: dict) -> float:
    return 6.5 if quote.get("follow_up") else SECONDS


def card(work: Path, name: str, quote: dict, fps: int) -> str:
    (work / f"{name}.txt").write_text(f'“{quote["quote"]}”', encoding="utf-8")
    (work / f"{name}-credit.txt").write_text(quote["attribution"], encoding="utf-8")
    duration = card_duration(quote)
    follow_up_filter = ""
    if follow_up := quote.get("follow_up"):
        (work / f"{name}-follow-up.txt").write_text(follow_up, encoding="utf-8")
        delay = float(quote.get("follow_up_delay", 2.2))
        fade = float(quote.get("follow_up_fade", 0.5))
        if delay < 0 or fade <= 0 or delay + fade >= duration - 0.55:
            raise ValueError("The follow-up fade must finish before the card fades out.")
        follow_up_filter = (
            "drawtext=fontfile='C\\:/Windows/Fonts/segoeui.ttf':expansion=none:"
            f"textfile={name}-follow-up.txt:fontsize=32:fontcolor=0xe8f0f6:"
            f"x=(w-tw)/2:y=755:alpha='clip((t-{delay})/{fade},0,1)',"
        )
    return (
        f"color=c=black:s=1920x1080:r={fps}:d={duration},"
        "drawtext=fontfile='C\\:/Windows/Fonts/segoeui.ttf':expansion=none:"
        f"textfile={name}.txt:fontsize=57:fontcolor=0xe8f0f6:line_spacing=17:"
        "text_align=C:x=(w-tw)/2:y=462-th/2,"
        "drawtext=fontfile='C\\:/Windows/Fonts/segoeui.ttf':expansion=none:"
        f"textfile={name}-credit.txt:fontsize=29:fontcolor=0x96b0c2:"
        "x=(w-tw)/2:y=643-th/2,"
        f"{follow_up_filter}fade=t=in:d=0.4,fade=t=out:st={duration - 0.55}:d=0.55[{name}];"
    )
