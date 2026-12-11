"""Draw the Alliance emblem on two transparent Falcon UV tiles."""
import json
import math
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "ArtSource/Generated/ShipPBR/Fleet/Falcon"
PLACEMENTS = {
    "T_Falcon_InsigniaLarge": ((464, 3016, 1255, 3680), (496, 3072, 1200, 3628)),
    "T_Falcon_InsigniaSmall": ((3484, 923, 3808, 1250), (3510, 949, 3760, 1194)),
}
RING_COLOR = (231, 235, 240, 255)
WHITE = (246, 247, 249, 255)

def make_emblem(box, footprint):
    size = 4096
    image = Image.new("RGBA", (size, size))
    draw = ImageDraw.Draw(image)
    left, top, right, bottom = box
    x1, y1, x2, y2 = footprint
    def xy(x, y):
        return ((x1+(x-15)*(x2-x1)/170-left)*size/(right-left),
                (y1+(y-15)*(y2-y1)/170-top)*size/(bottom-top))
    def star(x,y,radius):
        points=[]
        for i in range(10):
            angle=-math.pi/2 + i*math.pi/5
            length=radius if i%2==0 else radius*.39
            points.append(xy(x+math.cos(angle)*length,y+math.sin(angle)*length))
        draw.polygon(points,fill=WHITE)
    draw.ellipse((*xy(26,17),*xy(174,167)),outline=RING_COLOR,width=round(size*.018))
    star(101,93,68)
    for x,y in ((61,36),(141,36),(163,112),(101,158),(39,112)):
        star(x,y,19.5)
    return image.resize((2048,2048),Image.Resampling.LANCZOS)

def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for name,(box,footprint) in PLACEMENTS.items():
        make_emblem(box,footprint).save(OUT/(name+".png"))
    (OUT/"InsigniaUV.json").write_text(json.dumps({name:spec[0] for name,spec in PLACEMENTS.items()},indent=2)+"\n",encoding="utf-8")
if __name__ == "__main__":
    main()
