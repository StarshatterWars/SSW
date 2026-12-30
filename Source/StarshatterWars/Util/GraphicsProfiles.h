#pragma once
#include "CoreMinimal.h"
#include <array>
namespace SSWGraphicsProfiles
{
    inline constexpr int32 Classic=5;
    inline constexpr int32 Count=Classic+1;
    void SetSurfaceActive(bool Active);
    struct FProfile
    {
        const TCHAR* Label;
        std::array<int32,9> Quality;
        float RenderPercent, FrameLimit, ParticleScale;
        bool ClassicLighting=false;
    };
    const FProfile& Get(int32 Index);
    FIntPoint OutputSize(FIntPoint Requested);
    void ApplyVisualBudget(int32 Index);
    void ApplyToRuntime(int32 Index);
    void ApplyVisualBudget(const FProfile& Profile);
}
