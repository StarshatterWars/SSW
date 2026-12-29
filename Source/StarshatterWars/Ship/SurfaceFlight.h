#pragma once
#include "CoreMinimal.h"
#include "GameStructs.h"

namespace SurfaceFlight
{
    // Terellian traffic rules use simulation metres and seconds, Y up.
    constexpr double CeilingMSL = 3000.;
    constexpr double TrafficSpeed = 130.;
    constexpr bool UsesFighterPattern(CLASSIFICATION Type)
    {
        return Type == CLASSIFICATION::FIGHTER || Type == CLASSIFICATION::ATTACK;
    }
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

    // Geometry of the final with a level flare at touchdown.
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

        // The centreline correction and flare change the distance travelled per
        // unit of curve time. Advance by physical metres, preserving the path.
        struct FStep { FVector Point; double Cursor; double AirSeconds; };
        FStep Advance(double Cursor, double Seconds, double Clearance) const
        {
            const double End = Duration();
            const auto At = [&](double T)
            {
                return Position(T) + FVector(0., Clearance * FMath::SmoothStep(.6, 1., T/FMath::Max(.001,End)), 0.);
            };
            const FVector Start = At(Cursor);
            if (Cursor >= End || Seconds <= 0.) return {Start,Cursor,0.};
            const auto TimeTo = [&](double T, const FVector& P)
            {
                // Quintic easing starts and finishes with zero acceleration and jerk.
                const double U = (Cursor+T)/(2.*End);
                const double Blend = U*U*U*(10.+U*(-15.+6.*U));
                const double MeanSpeed = FMath::Lerp(Entry,Exit(),Blend);
                return FVector::Distance(Start,P)/FMath::Max(.001,MeanSpeed);
            };
            double Lo = Cursor, Hi = End;
            double T = FMath::Min(Cursor+Seconds,End);
            for (int Iteration=0; Iteration<24; ++Iteration)
            {
                const FVector P = At(T);
                const double TravelTime = TimeTo(T,P);
                // The remainder of the touchdown frame belongs to ground roll.
                if (T == End && TravelTime <= Seconds) return {P,T,TravelTime};
                if (FMath::Abs(TravelTime-Seconds) <= Seconds*1.e-8) return {P,T,Seconds};
                if (TravelTime < Seconds) Lo=T;
                else Hi=T;
                const double Estimate = Cursor+(T-Cursor)*Seconds/FMath::Max(TravelTime,1.e-12);
                // Test the endpoint directly when the predicted step would
                // cross it. Bisection can round to End on the last iteration.
                if (Hi==End && Estimate>=End && T<End && TravelTime<Seconds)
                    T=End;
                else
                    T = Estimate > Lo && Estimate <= Hi ? Estimate : .5*(Lo+Hi);
            }
            const FVector Point=At(T);
            return {Point,T,T==End ? FMath::Min(Seconds,TimeTo(T,Point)) : Seconds};
        }
    };
}
