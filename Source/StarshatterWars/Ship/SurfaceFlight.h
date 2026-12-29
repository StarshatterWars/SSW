#pragma once
#include "CoreMinimal.h"

namespace SurfaceFlight
{
    // Terellian traffic rules use simulation metres and seconds, Y up.
    constexpr double CeilingMSL = 3000.;
    constexpr double TrafficSpeed = 130.;
    constexpr bool Restricted(double MSL, bool InCombat)
    {
        return MSL < CeilingMSL && !InCombat;
    }

    inline bool LocalCircuit(const FVector& Position, const FVector& Start, const FVector& End)
    {
        return FVector::DistSquared(Position, End) <= FMath::Square(12000.)
            && FVector::DistSquared(Start, End) > FMath::Square(6000.);
    }

    // Use the runway's authored traffic side, including at rotated airfields.
    struct FPattern
    {
        FVector Base, Join;
        static FPattern Make(FVector Start, FVector End, FVector Traffic)
        {
            const FVector Join = End + (Start-End).GetSafeNormal()*4500.;
            const FVector Side = FVector(Join.Z-End.Z,0.,End.X-Join.X).GetSafeNormal();
            return {Join + (Join-End)*.45 + Side*(((Traffic-Join)|Side) >= 0. ? 2400. : -2400.) + FVector(0.,200.,0.), Join};
        }
    };

    // Position along a constant-deceleration final with a level flare at touchdown.
    struct FGlide
    {
        FVector From, To, Axis;
        double Entry;
        FVector ArrivalDirection = FVector::ZeroVector;
        double Exit() const { return FMath::Min(Entry, 50.); }
        double Duration() const { return 2.*FVector::Distance(From,To)/(Entry+Exit()); }
        FVector Position(double Elapsed) const
        {
            const double T = FMath::Clamp(Elapsed / FMath::Max(Duration(), .001), 0., 1.);
            const double U = T * (2.*Entry + (Exit()-Entry)*T) / (Entry+Exit());
            const FVector Along = Axis * ((From-To) | Axis);
            const FVector Offset = From-To-Along;
            FVector P = To + Along*(1.-U) + Offset*(1.-FMath::SmoothStep(0.,.6,U));
            // Follow the ILS line down to the last tenth, then round out.
            const double Flare = FMath::Max(0.,(U-.9)*10.);
            P.Y = FMath::Lerp(From.Y,To.Y,U+.1*Flare*Flare*(1.-Flare));
            // Ease the incoming horizontal tangent onto the centreline.
            if (U < .35 && !ArrivalDirection.IsNearlyZero())
            {
                FVector Correction = ArrivalDirection*FVector::Distance(From,To) + Along;
                Correction.Y = 0.;
                P += Correction * (U*FMath::Square(1.-U/.35));
            }
            return P;
        }
    };
}
