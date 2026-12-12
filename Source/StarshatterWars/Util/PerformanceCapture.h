#pragma once
namespace SSWPerformanceCapture
{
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
