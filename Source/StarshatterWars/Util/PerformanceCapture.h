#pragma once
namespace SSWPerformanceCapture
{
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
    // Game-thread wall time, including waits for native sim workers.
    inline double DeckSimSeconds = 0.;
    inline bool bMeasureDeckSim = false;
#endif
    struct FFrameTimings
    {
        double FrameMs;
        double GameMs;
        double RenderMs;
        double GpuMs;
    };

    FFrameTimings ReadFrameTimings();
    void Initialize();
    void Shutdown();
    void RecordEconomy(double Seconds);
    void RecordSimulation(double Seconds);
}
