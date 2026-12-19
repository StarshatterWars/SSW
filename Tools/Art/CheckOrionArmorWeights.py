"""Read-only Unreal Python check of the flight armor source LOD."""

import math
import unreal as u


def check_armor_weights():
    armor = u.load_asset("/Game/OrionWardrobe/Equipment/SKM_OrionFlightArmorBody")
    modifier = u.SkinWeightModifier()
    if not armor or not modifier.set_skeletal_mesh(armor):
        raise RuntimeError("Cannot inspect the Orion armor mesh")
    count = modifier.get_num_vertices()
    if count == 0:
        raise ValueError("No armor vertices")
    worst_error = 0.0
    maximum = 0
    for index in range(count):
        weights = modifier.get_vertex_weights(index)
        values = list(weights.values())
        error = abs(math.fsum(values) - 1.0)
        if (
            not values
            or len(values) > 12
            or any(not math.isfinite(w) or w < 0 or w > 1 for w in values)
            or error > 1.0 / 65535
        ):
            raise ValueError(f"Invalid skin weights at vertex {index} {weights}")
        worst_error = max(worst_error, error)
        maximum = max(maximum, len(values))
    u.log(f"Armor vertices {count}, max influences {maximum}, max sum error {worst_error:.9g}")


check_armor_weights()
