#pragma once
#include "CoreMinimal.h"
class SimRegion;
class FJsonObject;

namespace RegionalBelt
{
    // Only call on the simulation owner thread with an authenticated system response.
    bool Apply(SimRegion& Region, const FJsonObject& Frame, const FString& World, const FString& Version);
}
