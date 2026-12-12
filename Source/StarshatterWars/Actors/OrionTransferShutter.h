#pragma once

#include "Math/UnrealMathUtility.h"

namespace OrionTransferShutter
{
    inline constexpr float TravelSeconds = 1.35f;
    inline constexpr double TravelCm = 1680.0;

    inline double OffsetCm(float Opening)
    {
        return -TravelCm * FMath::SmoothStep(0.f, 1.f, Opening);
    }
}
