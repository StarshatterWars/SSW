"""Render editable campaign quotations in the battle video's black-card style."""
from __future__ import annotations

import json
import shutil
from pathlib import Path

from render_cutscenes import ROOT

SECONDS = 4.1
TITLE_SECONDS = 5.4
SERPENTINE = Path.home() / "Downloads/serpentinedbol/SERPNTB.TTF"
SEGOE_BOLD = Path("C:/Windows/Fonts/segoeuib.ttf")


def load_quote(campaign: int, scene: str) -> dict:
    path = ROOT / f"Content/GameData/Campaigns/{campaign:02d}/cinematic_quotes.json"
    return json.loads(path.read_text(encoding="utf-8"))[scene]


def campaign_title(campaign: int) -> str:
    path = ROOT / f"Content/GameData/Campaigns/{campaign:02d}/campaign.json"
    return json.loads(path.read_text(encoding="utf-8-sig"))["name"]


def card_duration(quote: dict, title: str | None = None) -> float:
    if quote.get("follow_up"):
        return 6.5
    return TITLE_SECONDS if title else SECONDS


def card(work: Path, name: str, quote: dict, fps: int, title: str | None = None) -> str:
    (work / f"{name}.txt").write_text(f'“{quote["quote"]}”', encoding="utf-8")
    (work / f"{name}-credit.txt").write_text(quote["attribution"], encoding="utf-8")
    duration = card_duration(quote, title)
    heading = ""
    quote_center, credit_center, size = 462, 643, 57
    if title:
        (work / f"{name}-title.txt").write_text(title.upper(), encoding="utf-8")
        shutil.copyfile(SERPENTINE if SERPENTINE.is_file() else SEGOE_BOLD, work / "campaign-heading.ttf")
        heading = (
            "drawtext=fontfile=campaign-heading.ttf:expansion=none:"
            f"textfile={name}-title.txt:fontsize=80:fontcolor=0xe8f0f6:"
            "x=(w-tw)/2:y=295-th/2,"
        )
        quote_center, credit_center, size = 558, 718, 49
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
        f"color=c=black:s=1920x1080:r={fps}:d={duration},{heading}"
        "drawtext=fontfile='C\\:/Windows/Fonts/segoeui.ttf':expansion=none:"
        f"textfile={name}.txt:fontsize={size}:fontcolor=0xe8f0f6:line_spacing=17:"
        f"text_align=C:x=(w-tw)/2:y={quote_center}-th/2,"
        "drawtext=fontfile='C\\:/Windows/Fonts/segoeui.ttf':expansion=none:"
        f"textfile={name}-credit.txt:fontsize=29:fontcolor=0x96b0c2:"
        f"x=(w-tw)/2:y={credit_center}-th/2,"
        f"{follow_up_filter}fade=t=in:d=0.4,fade=t=out:st={duration - 0.55}:d=0.55[{name}];"
    )
