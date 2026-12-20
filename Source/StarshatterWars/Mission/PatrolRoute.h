#pragma once
#include "CoreMinimal.h"

namespace SSWPatrol
{
    struct FRoute
    {
        FVector Offset[5]{};
        explicit FRoute(int32 Seed)
        {
            FRandomStream R(Seed);
            const double A = R.FRandRange(0.f, 2.f * UE_PI);
            const FVector Axis(FMath::Cos(A),0.,FMath::Sin(A));
            const FVector Across(-Axis.Z,0.,Axis.X);
            const double Near = R.FRandRange(14000.f,18000.f);
            const double Far = R.FRandRange(26000.f,32000.f);
            const double Width = R.FRandRange(5000.f,8500.f);
            const double Altitude = R.FRandRange(1500.f,3000.f);
            for (int32 I=0; I<4; ++I)
                Offset[I] = Axis * ((I==1 || I==2) ? Far : Near)
                    + Across * (I<2 ? -Width : Width) + FVector(0.,Altitude,0.);
            Offset[4] = FVector::ZeroVector;
        }

        bool Reached(int32 Index, const FVector& Relative) const
        {
            return Index>=0 && Index<=4 &&
                FVector::DistSquared(Relative,Offset[Index]) <= FMath::Square(2500.);
        }
    };
}
