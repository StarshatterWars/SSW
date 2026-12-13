#pragma once

#include "CoreMinimal.h"

class AActor;
class USceneComponent;
struct FOrionPilotFaceHair;

namespace OrionPilotAppearance
{
    bool IsScalpHair(const USceneComponent& Component);
    void ApplyFaceHair(AActor& Actor, const FOrionPilotFaceHair& Style, bool bHelmetWorn = false);
    TConstArrayView<FName> BodyPresets(bool bFemale);

    inline FString BaseBodyName(FName Preset)
    {
        return Preset.IsNone() ? TEXT("MH_OrionPilot_BaseBody")
            : FString::Printf(TEXT("MH_OrionPilot_%s_BaseBody"), *Preset.ToString());
    }

    inline FSoftClassPath BaseBodyClass(FName Preset)
    {
        const FString Name = BaseBodyName(Preset);
        return FSoftClassPath(FString::Printf(
            TEXT("/Game/OrionWardrobe/BaseBodies/Assembled/%s/BP_%s.BP_%s_C"),
            *Name, *Name, *Name));
    }

    inline FVector Scale(float Height, float Build)
    {
        const float Width = FMath::Clamp(Build, .96f, 1.04f);
        return FVector(Width, Width, FMath::Clamp(Height, .96f, 1.04f));
    }
}
