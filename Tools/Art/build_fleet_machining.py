"""Generate high-resolution tileable machining normals for the fleet hull finish."""
from pathlib import Path
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "ArtSource/Generated/ShipPBR/Fleet/T_FleetMachining_N.png"
RESOLUTION = 4096

def main():
    t = np.arange(RESOLUTION, dtype=np.float32) / RESOLUTION
    x, y = t[None, :], t[:, None]
    path = .006 * np.sin(2 * np.pi * (x * 3 + y * 7))
    grain = .015 * np.sin(2 * np.pi * (y * 576 + path * 50))
    grain += .008 * np.sin(2 * np.pi * (y * 911 - x * 2))
    # Gradients of the tileable grain, with tangent-space Z reconstructed.
    dx = np.roll(grain, -1, axis=1) - np.roll(grain, 1, axis=1)
    dy = np.roll(grain, 1, axis=0) - np.roll(grain, -1, axis=0)
    nz = np.sqrt(np.clip(1 - dx * dx - dy * dy, 0, 1))
    normals = np.clip((np.stack((dx, dy, nz), axis=-1) * .5 + .5) * 255, 0, 255)
    TARGET.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(normals.astype(np.uint8)).save(TARGET)

if __name__ == "__main__":
    main()
