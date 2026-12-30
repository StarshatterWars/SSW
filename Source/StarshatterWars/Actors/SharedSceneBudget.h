#pragma once
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

// Shared game-thread ownership prevents an Orion-to-airfield handoff from
// unsetting a budget still used by another active scene.
namespace SSWRendering
{
inline void SetSharedSceneBudget(bool bActive)
{
    static int32 Users = 0;
    static const FName Tag(TEXT("SSWOccupiedScene"));
    static IConsoleVariable* Budget = IConsoleManager::Get().FindConsoleVariable(
        TEXT("r.LumenScene.SurfaceCache.CardCapturesPerFrame"));
    // Keep Lumen active in open compartments. Reduce tracing density only
    // in occupied environments, without increasing cost on lower scalability tiers.
    static IConsoleVariable* Reflections = IConsoleManager::Get().FindConsoleVariable(
        TEXT("r.Lumen.Reflections.Allow"));
    static IConsoleVariable* Integration = IConsoleManager::Get().FindConsoleVariable(
        TEXT("r.Lumen.ScreenProbeGather.IntegrateDownsampleFactor"));
    static IConsoleVariable* ProbeBudget = IConsoleManager::Get().FindConsoleVariable(
        TEXT("r.Lumen.ScreenProbeGather.RadianceCache.NumProbesToTraceBudget"));
    static IConsoleVariable* ProbeStep = IConsoleManager::Get().FindConsoleVariable(
        TEXT("r.Lumen.ScreenProbeGather.DownsampleFactor"));
    static IConsoleVariable* AA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
    static IConsoleVariable* Resolution = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"));
    static IConsoleVariable* Dynamic = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicRes.OperationMode"));
    static IConsoleVariable* FogGrid = IConsoleManager::Get().FindConsoleVariable(
        TEXT("r.VolumetricFog.GridPixelSize"));
    if (bActive ? ++Users != 1 : --Users != 0) return;
    const auto Apply = [bActive](IConsoleVariable* Setting, int32 Value, bool bLimitMaximum)
    {
        if (!Setting) return;
        if (!bActive)
        {
            Setting->Unset(ECVF_SetByGameOverride, Tag);
            return;
        }
        if ((Setting->GetFlags() & ECVF_SetByMask) >= ECVF_SetByGameOverride) return;
        const int32 Current = Setting->GetInt();
        if (bLimitMaximum ? Current > Value : Current < Value)
            Setting->Set(Value, ECVF_SetByGameOverride, Tag);
    };
    Apply(Budget, 32, true);
    // Retain diffuse Lumen in open rooms. Use the engine fallback for
    // specular reflections while the local lighting budget is active.
    Apply(Reflections, 0, true);
    Apply(ProbeBudget, 64, true);
    Apply(Integration, 2, false);
    Apply(ProbeStep, 32, false);
    // Native TAA avoids running the TSR upscaler at fixed 1:1 resolution.
    // Keep TSR when scaling, and leave other user-selected AA methods alone.
    if (!bActive || (AA && AA->GetInt() == 4 && Resolution && Resolution->GetFloat() == 100.f &&
        Dynamic && Dynamic->GetInt() == 0))
        Apply(AA, 2, true);
    Apply(FogGrid, 16, false);
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")))
        UE_LOG(LogTemp,Display,TEXT("SceneBudget active=%d probes=%d reflections=%d aa=%d fogGrid=%d"),
            bActive,ProbeStep ? ProbeStep->GetInt() : -1,Reflections ? Reflections->GetInt() : -1,
            AA ? AA->GetInt() : -1,FogGrid ? FogGrid->GetInt() : -1);
#endif
}
}
