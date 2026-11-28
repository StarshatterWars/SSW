#pragma once

#include "Math/Vector.h"

namespace SSWWorldPresentation
{
    inline constexpr double LegacyUnitsPerMeter = 1.0;
    inline constexpr double FullSizeUnitsPerMeter = 100.0;

    // Sim coordinates are X right, Y up and Z forward. Keep directions unitless.
    inline FVector ToUnrealAxes(const FVector& Vector)
    {
        return FVector(Vector.Z, Vector.X, Vector.Y);
    }

    inline FVector ProjectRegionPoint(
        const FVector& RegionOrigin, const FVector& SimPoint, double UnitsPerMeter)
    {
        return RegionOrigin + ToUnrealAxes(SimPoint) * UnitsPerMeter;
    }
}
