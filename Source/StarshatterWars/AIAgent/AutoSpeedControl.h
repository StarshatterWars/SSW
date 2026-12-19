#pragma once

#include "Math/UnrealMathUtility.h"

struct FAutoSpeedControl
{
    double Throttle;
    double Brake;

    // Bank into an automated return turn without commanding combat pitch.
    // The arcade integrator sheds forward speed on every heading change.
    static double ReturnTurnScale(double Pitch, double Yaw)
    {
        const double Demand = FMath::Sqrt(Pitch*Pitch + Yaw*Yaw);
        return Demand > .18 ? .18 / Demand : 1.;
    }

    // Arcade flight loses speed in a turn. Trim the current power setting
    // gradually so a short heading change cannot command a full power cycle.
    static FAutoSpeedControl ReturnCruise(double Target, double Speed, double Previous, double Seconds,
        double SettledSpeed = -1.)
    {
        const double Error = Target - Speed;
        // Stop trimming down once the applied thrust already implies the
        // target speed. Let the remaining forward momentum decay naturally.
        const double TrimError = Error < 0. && SettledSpeed >= 0.
            ? FMath::Clamp(Target - SettledSpeed, Error, 0.) : Error;
        const double Trim = FMath::Abs(Error) <= 2.0 ? 0.0 : FMath::Clamp(TrimError * .07, -6., 6.);
        const double Request = FMath::Clamp(Previous + Trim * FMath::Clamp(Seconds, 0., .25), 0., 100.);
        return {Request, Request <= .01 ? FMath::Clamp((-Error - 5.) / 75., 0., .25) : 0.};
    }

    // Use measured closing speed. Rated drive thrust is not delivered
    // acceleration. Match the ship's spool and damp small course corrections.
    static FAutoSpeedControl ReturnStep(double Target, double Speed, double Previous,
        double Seconds, double MaxBrake)
    {
        const double Dt = FMath::Clamp(Seconds, 0., .25);
        const double Current = FMath::Clamp(Previous, 0., 100.);
        const double Error = Target - Speed;
        const double Demand = FMath::Clamp(2. * (Error - 5.), 0., 100.);
        const double Change = (Demand - Current) * (1. - FMath::Exp(-5. * Dt));
        const double Requested = Current + FMath::Clamp(Change, -25. * Dt, 25. * Dt);
        const double Brake = Requested <= .01 ? FMath::Clamp((-Error - 5.) / 75., 0., MaxBrake) : 0.;
        return {Requested, Brake};
    }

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
