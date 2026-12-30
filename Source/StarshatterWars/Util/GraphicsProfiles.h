#pragma once
#include "CoreMinimal.h"
#include <array>
namespace SSWGraphicsProfiles
{
    inline constexpr int32 Classic=5;
    inline constexpr int32 Count=Classic+1;
    // A missing key is distinct from a saved Custom selection (INDEX_NONE).
#if UE_BUILD_DEVELOPMENT
    inline constexpr int32 DefaultPreset=Classic;
#else
    inline constexpr int32 DefaultPreset=INDEX_NONE;
#endif
    int32 PreferredPreset();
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
