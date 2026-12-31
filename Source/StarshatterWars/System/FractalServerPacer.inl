#pragma once
#include "Performance/MaxTickRateHandlerModule.h"

// Anchor to real elapsed time, not to the previous completion of Sleep.
// Don't catch up a loading stall with multiple short simulation frames.
namespace
{
class FFractalServerPacer final : public IMaxTickRateHandlerModule
{
    double Deadline=0.,LastWake=0.;
    bool Enabled=false;
    uint32 Flags=0;
#if UE_BUILD_DEVELOPMENT
    bool Trace=false;
    double Last=0.;
    int32 Count=0;
    int32 Intervals[30]{};
#endif
public:
    void Initialize() override
    {
        SetEnabled(true);
#if UE_BUILD_DEVELOPMENT
        Trace=FParse::Param(FCommandLine::Get(),TEXT("SSWOfflinePair"));
#endif
    }
    void SetEnabled(bool Value) override
    {
        Enabled=Value;
        Deadline=0.;
#if UE_BUILD_DEVELOPMENT
        Last=0.;
        Count=0;
#endif
    }
    bool GetEnabled() override { return Enabled; }
    bool GetAvailable() override { return true; }
    void SetFlags(uint32 Value) override { Flags=Value; }
    uint32 GetFlags() override { return Flags; }

    bool HandleMaxTickRate(float Rate) override
    {
        if (!Enabled || !FMath::IsNearlyEqual(Rate,30.f) || FApp::UseFixedTimeStep())
        {
            Deadline=0.;
            return false;
        }
        constexpr double Period=1./30.;
        const double Start=FPlatformTime::Seconds();
        if (Deadline==0. || Start-Deadline>3.*Period)
        {
            LastWake=Start;
            Deadline=Start+Period;
            return false;
        }
        // Repay transient scheduler debt over several ticks. Preserve the
        // original phase while guaranteeing at least 30 ms between wakes.
        const double Target=FMath::Max(Deadline,LastWake+Period*.9);
        double Now=Start;
        while (Target-Now>0.000001)
        {
            FPlatformProcess::SleepNoStats(float(Target-Now));
            Now=FPlatformTime::Seconds();
        }
        LastWake=Now;
        Deadline+=Period;
#if UE_BUILD_DEVELOPMENT
        if (Trace)
        {
            if (Last>0.)
            {
                Intervals[Count++]=FMath::RoundToInt((Now-Last)*1.e6);
                if (Count==30)
                {
                    FString Batch;
                    for (int32 Value:Intervals) Batch.Appendf(TEXT(" %d"),Value);
                    UE_LOG(LogTemp,Display,TEXT("[FlightTicksUs]%s"),*Batch);
                    Count=0;
                }
            }
            Last=Now;
        }
#endif
        return true;
    }
};
FFractalServerPacer FractalPacer;
}
