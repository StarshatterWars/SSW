#pragma once
#include "CoreMinimal.h"

namespace JanekOperations
{
inline const TCHAR* ProbeDesign()
{
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
    static const int32 Index=[]() -> int32
    {
        int32 Stop=-1;
        FString User;
        if (FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")) &&
            FParse::Value(FCommandLine::Get(),TEXT("UserDir="),User) && User.EndsWith(TEXT("IsolatedUser")) &&
            FParse::Value(FCommandLine::Get(),TEXT("JanekStop="),Stop) && Stop>=100 && Stop<110)
            return Stop-100;
        return -1;
    }();
    static const TCHAR* Types[]={TEXT("Falcon"),TEXT("Eagle"),TEXT("Thunderbolt"),TEXT("Stormhawk"),
        TEXT("Zodiac"),TEXT("ZodiacAmbulance"),TEXT("Prospector"),TEXT("ZodiacCargo"),TEXT("ZodiacSWACS"),TEXT("CrewShuttle")};
    if (Index>=0) return Types[Index];
#endif
    return nullptr;
}

enum class EGroundPhase : uint8 { Idle, Shelter, Couple, Tow, Withdraw, Board, Boarding, Taxi, Hold, Rollout, Pickup, Hitch, Pushback, Parked };

// East openings in apron metres. The leaf rolls into a cassette above the clear span.
struct FHangarOpening
{
    double X,Y,Width,Height;
    static FHangarOpening ForLane(double LaneY)
    {
        return LaneY < -100. ? FHangarOpening{-172.,-212.,96.,24.}
                             : FHangarOpening{-8.,-75.,22.,8.};
    }
    double Lift(double Fraction) const
    {
        return Height*FMath::SmoothStep(0.,1.,Fraction);
    }
    FVector ConstrainView(FVector Offset,FVector Center,double Ride) const
    {
        Offset.Y=Center.Y+FMath::Clamp(Offset.Y-Center.Y,1.-Width*.5,Width*.5-1.);
        Offset.Z=FMath::Clamp(Offset.Z,1.-Ride,Height-1.-Ride);
        return Offset;
    }
};

// Ground control follows these marked curves from the boarding point to the authored deck spot.
struct FTaxiLane
{
    TArray<FVector> Points;
    double Distance=0., Speed=0., Total=0.;
    int32 Segment=1;
    void Build(FVector Start,FVector Threshold,FVector Direction)
    {
        *this=FTaxiLane{};
        TArray<FVector> Route{Start};
        if (Start.Y>-100.)
        {
            Route.Add({43.,Start.Y,0.});
            Route.Add({43.,-118.,0.});
            Route.Add({-101.,-118.,0.});
        }
        else
        {
            Route.Add({-65.,Start.Y,0.});
            Route.Add({-65.,-140.,0.});
            Route.Add({-101.,-92.,0.});
        }
        Threshold.Z=0.;
        const FVector Hold=Threshold-Direction*78.;
        Route.Add({-101.,Hold.Y,0.});
        Route.Add(Hold);
        Route.Add(Threshold);
        Round(Route);
    }

    void BuildReturn(FVector Start,FVector Pickup)
    {
        *this=FTaxiLane{};
        Start.Z=0.;
        // Runway 31 arrives towards -X/-Y. Follow the painted 96 m radius
        // turn across the intersection rather than snapping through 180 degrees.
        TArray<FVector> Route;
        const FVector Centre=Start+FVector(68.,-68.,0.);
        for (int32 I=0;I<=32;++I)
            Route.Add(Centre+FVector(-68.,68.,0.).RotateAngleAxis(180.*I/32.,FVector::UpVector));
        Route.Add({-375.,-1723.,0.});
        Route.Add({-375.,-370.,0.});
        Route.Add({-102.,-370.,0.});
        if (Pickup.Y<-100.)
        {
            Route.Add({-102.,Pickup.Y,0.});
        }
        else
        {
            Route.Add({-102.,-118.,0.});
            Route.Add({12.,-118.,0.});
        }
        Route.Add(Pickup);
        Round(Route);
    }

    void Round(const TArray<FVector>& Route)
    {
        Points.Add(Route[0]);
        for(int32 I=1;I+1<Route.Num();++I)
        {
            const FVector A=Route[I-1],B=Route[I],C=Route[I+1];
            const double Radius=FMath::Min(48.,.45*FMath::Min((B-A).Size(),(C-B).Size()));
            if(Radius<.01) continue;
            const FVector P=B+(A-B).GetSafeNormal()*Radius,Q=B+(C-B).GetSafeNormal()*Radius;
            for(int32 J=0;J<=16;++J)
            {
                const double T=J/16.;
                Points.Add(FMath::Lerp(FMath::Lerp(P,B,T),FMath::Lerp(B,Q,T),T));
            }
        }
        Points.Add(Route.Last());
        for(int32 I=1;I<Points.Num();++I) Total+=FVector::Distance(Points[I-1],Points[I]);
    }

    bool Advance(double Dt,FVector& Position,FVector& Heading)
    {
        if(!Points.IsValidIndex(Segment)) return false;
        const double Left=Total-Distance;
        const double Goal=FMath::Min(9.,FMath::Sqrt(5.*FMath::Max(0.,Left)));
        Speed=FMath::FInterpConstantTo(Speed,Goal,Dt,2.5);
        const double Step=FMath::Min(Speed*Dt,Left);
        Distance+=Step;
        double Travel=Step;
        while(Segment<Points.Num())
        {
            const FVector Delta=Points[Segment]-Points[Segment-1];
            const double Length=Delta.Size();
            const double Remaining=Length-Along;
            if(Travel>=Remaining && Segment+1<Points.Num())
            {
                Travel-=Remaining;
                ++Segment;
                Along=0.;
                continue;
            }
            Along=FMath::Min(Length,Along+Travel);
            Heading=Delta.GetSafeNormal();
            Position=Points[Segment-1]+Heading*Along;
            break;
        }
        if(Total-Distance>.001) return false;
        Position=Points.Last();
        Heading=(Position-Points[Points.Num()-2]).GetSafeNormal();
        Speed=0.;
        return true;
    }
private:
    double Along=0.;
};
}
