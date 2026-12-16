#pragma once
#include "GameStructs.h"

namespace DriveGlow
{
    inline bool Powered(SYSTEM_STATUS Status, bool bPower)
    {
        return bPower && Status == SYSTEM_STATUS::NOMINAL;
    }

    inline float Step(float Current, bool bPowered, float Power, float Seconds)
    {
        const float Target = bPowered ? FMath::Lerp(1.2f, 6.f, FMath::Clamp(Power, 0.f, 1.f)) : 0.f;
        return FMath::FInterpConstantTo(Current, Target, FMath::Max(0.f, Seconds), 9.f);
    }
}
