"""Repeatable, read-only check of terrain-related labels in an authorized local build.

Run with the path to StarCitizen.exe. Prints JSON offsets only. No executable
code is loaded, no process is started and no game data is written.
"""
import hashlib
import json
import mmap
from pathlib import Path
import sys

LABELS = (
    "w_PlanetGeneration_WaitForInputs",
    "w_BiomeBuilder_Client_MinUpdateDistance",
    "w_BiomeBuilder_Client_MinUpdateDistanceCulling",
    "w_BiomeBuilderCellRespawnOnInvalidation",
    "w_TerrainSafeDistanceThreshold",
    "g_DontInvalidatePhysOnConcurrentJob",
    "w_PlanetTerrain_GroundCellBudget",
    "w_GroundCover_UsePersistentInstanceBuffers",
    "CBiomeBuilder::UpdateBubblePositions",
    "CBiomeBuilder::CleanupLooseEntities",
    "biomebuilder_PooledPEntCount",
    "biomebuilder_invalidations",
    "r.PlanetTerrain.VirtualTexture.Height.PhysicalPageWidth",
    "r.PlanetTerrain.VirtualTexture.ScatterCache.PhysicalPageWidth",
    "r.PlanetTerrain.VirtualTexture.PackedSurface.PhysicalPageWidth",
)

def inspect(exe):
    manifest = exe.parents[1] / "build_manifest.id"
    build = json.loads(manifest.read_text(encoding="utf-8-sig"))["Data"]
    with exe.open("rb") as source, mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ) as data:
        result = {}
        for label in LABELS:
            off = data.find(label.encode("ascii") + bytes(1))
            result[label] = hex(off) if off >= 0 else None
        return dict(version=build["Version"], sha256=hashlib.sha256(data).hexdigest(),
                    ascii_file_offsets=result)

if __name__ == "__main__":
    print(json.dumps(inspect(Path(sys.argv[1]).resolve()), indent=2))
