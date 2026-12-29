#pragma once
#include "CoreMinimal.h"

// Two cascaded first-order responses, integrated exactly for a constant command.
// Force / mass is acceleration. Its derivative (jerk) stays continuous even
// when the director changes its demand instantly or reverses into braking.
struct FAutomaticDrive
{
    struct FChannel
    {
        double TargetStage = 0., Force = 0.;
        void Advance(double Demand, double Time, double Decay)
        {
            const double Error = TargetStage-Demand;
            Force = Demand + (Force-Demand + Time*Error)*Decay;
            TargetStage = Demand + Error*Decay;
            if (FMath::Abs(Force-Demand)+FMath::Abs(TargetStage-Demand)<1.e-8)
                Force=TargetStage=Demand;
        }
    };
    FChannel Main, Translation;
    double ResponseSeconds = 0.;

    void Advance(double Seconds, float& Forward, float& ForeAft)
    {
        if (ResponseSeconds <= 0. || Seconds <= 0.) return;
        const double Time = Seconds/ResponseSeconds;
        const double Decay = FMath::Exp(-Time);
        Main.Advance(Forward,Time,Decay);
        Translation.Advance(ForeAft,Time,Decay);
        Forward = static_cast<float>(Main.Force);
        ForeAft = static_cast<float>(Translation.Force);
    }
};

// The next guidance slice must read its original commands, never filtered feedback.
struct FScopedDriveForces
{
    TGuardValue<float> Main, Translation;
    FScopedDriveForces(FAutomaticDrive& State, double Dt, float& Forward, float& ForeAft)
        : Main(Forward,Forward), Translation(ForeAft,ForeAft)
    {
        State.Advance(Dt,Forward,ForeAft);
    }
};
