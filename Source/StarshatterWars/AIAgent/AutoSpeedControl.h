#pragma once

#include "Math/UnrealMathUtility.h"

struct FAutoSpeedControl
{
    double Throttle;
    double Brake;

    static FAutoSpeedControl Step(double Target, double Speed, double PreviousThrottle,
        double Seconds, double IdleThrottle, double MaxBrake)
    {
        constexpr double Deadband = 5.0;
        const double Error = Target - Speed;
        const double Drive = FMath::Max(0.0, Error - Deadband);
        const double Demand = FMath::Clamp(IdleThrottle + 2.0 * Drive, IdleThrottle, 100.0);
        const double Throttle = FMath::FInterpConstantTo(
            FMath::Clamp(PreviousThrottle, IdleThrottle, 100.0), Demand, FMath::Max(0.0, Seconds),
            Demand > PreviousThrottle ? 80.0 : 120.0);
        const double Brake = Throttle <= IdleThrottle + 0.01
            ? FMath::Clamp((-Error - Deadband) / 75.0, 0.0, MaxBrake) : 0.0;
        return {Throttle, Brake};
    }
};
