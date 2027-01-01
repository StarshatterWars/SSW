#pragma once

#include "CoreMinimal.h"
#include "Weather.h"

namespace PlanetFront
{
    struct FSample
    {
        Weather::STATE State = Weather::CLEAR;
        double Strength = 0.;
        double Humidity = 0.;
        double Cloud = 0.;
        double Spiral = 0.;
        double PressureDelta=0.; // hPa equivalent at Earth reference pressure
        double Condensate=0.;
        FVector Parcel = FVector::ZeroVector;
        FVector WesterlyParcel = FVector::ZeroVector;
        double WesterlyWeight = 0.;
        double Cirrus = 0.;
        FVector UpperWindMps = FVector::ZeroVector;
        FVector WindMps = FVector::ZeroVector;
    };

    // The simulation uses west-positive longitude. Viewed north-up from
    // orbit, a prograde body's east points right (decreasing longitude).
    inline FVector EastAt(const FVector& Up)
    {
        return FVector::CrossProduct(Up,FVector::UpVector).GetSafeNormal(1.e-12,-FVector::RightVector);
    }

    struct FWindBands
    {
        double SurfaceEast, UpperEast, Westerlies, Jet;
    };

    inline FWindBands BandsAt(double Latitude, double Meander, double Declination, double Rate)
    {
        const double Direction=Rate<0. ? -1. : 1.;
        const double Lat=FMath::Abs(FMath::RadiansToDegrees(Latitude));
        const double Westerlies=FMath::SmoothStep(25.,36.,Lat)*(1.-FMath::SmoothStep(55.,68.,Lat));
        const double Shift=(Latitude<0. ? -1. : 1.)*(Meander+FMath::RadiansToDegrees(Declination)*.18);
        const double Subtropical=FMath::Exp(-FMath::Square((Lat-30.-Shift)/4.5));
        const double Polar=FMath::Exp(-FMath::Square((Lat-55.-1.5*Shift)/6.));
        const double Scale=Direction*(1.-FMath::SmoothStep(80.,90.,Lat));
        const double Surface=Scale*FMath::Lerp(-9.,13.,Westerlies);
        return {Surface,Surface+Scale*(54.*Subtropical+46.*Polar),Westerlies,Subtropical+Polar};
    }

    // A body-fixed unit vector avoids longitude seams and singular polar cells.
    inline FVector SurfacePoint(FVector Anchor, double Radius, FVector2D EastNorth)
    {
        const FVector Up = Anchor.GetSafeNormal();
        const FVector East = EastAt(Up);
        const FVector North = FVector::CrossProduct(East, Up);
        const double Distance = EastNorth.Size();
        if (Distance < 1.e-6 || Radius <= 0.) return Up;
        const double Arc = Distance / Radius;
        return Up * FMath::Cos(Arc) + (East * EastNorth.X + North * EastNorth.Y) * (FMath::Sin(Arc) / Distance);
    }

    // Approximate one layer of atmosphere on the unit sphere. Integrate a
    // parcel upstream under pressure, Coriolis and linear drag, then sample
    // the moisture source there. No history buffer is needed on time jumps.
    inline FVector Upstream(FVector P, double Radius, double Phase, double Drift, double Speed,
        double RotationRate, FVector& Wind)
    {

        const FVector Low = FVector(FMath::Cos(Drift), FMath::Sin(Drift), .4*FMath::Sin(Phase)).GetSafeNormal();
        const double Step = FMath::Min(900., Radius/1000.);
        Wind = EastAt(P) * Speed;
        for (int32 I=0; I<4; ++I)
        {
            const FVector Tangent = FVector::VectorPlaneProject(Low, P);
            // Negative surface gradient of a sinusoidal pressure field.
            const FVector Pressure = Tangent * (.0025 * FMath::Sin(8.*FVector::DotProduct(P,Low)+Phase));
            const double Coriolis = FMath::Clamp(2.*RotationRate*P.Z*Step,-.4,.4);
            Wind = (Wind + Pressure*Step + FVector::CrossProduct(P,Wind)*Coriolis) / (1.+Step/18000.);
            P = (P - Wind*(Step/Radius)).GetSafeNormal();
            Wind = FVector::VectorPlaneProject(Wind,P);
        }
        return P;
    }

    // Moving lows with staggered lifetimes. Build once per weather map or
    // directly for a single site. The envelope vanishes before a track resets.
    struct FLow
    {
        FVector Centre, East, North;
        double Life, Spin, Angle;
    };
    struct FSystems
    {
        FLow Lows[4];
        FSystems(uint32 Seed, double Seconds, double Rate)
        {
            const double Offset=(Seed%997)/997.;
            for (int32 I=0; I<4; ++I)
            {
                const double Period=I%2 ? 124200. : 145800.;
                const double Phase=Seconds/Period + (I%2 ? .49 : .026) + (I>=2 ? .21 : 0.);
                const double Age=Phase-FMath::FloorToDouble(Phase);
                FLow& Low=Lows[I];
                Low.Life=FMath::SmoothStep(.265,.49,Age)*(1.-FMath::SmoothStep(.52,.765,Age));
                const double Lat=(I%2 ? -1. : 1.)*(.29+.32*FMath::SmoothStep(.25,.8,Age));
                // Tropical westward drift gives way to poleward recurvature.
                const double T=Age-.5;
                const double Track=(Rate<0. ? -1. : 1.)*(.25*T-1.9*T*T);
                const double Lon=(I>=2 ? 1.57 : -1.57)+(I%2 ? -.36 : -.10)+.26*(Offset-.5)+Track;
                Low.Centre=FVector(FMath::Cos(Lat)*FMath::Cos(Lon),FMath::Cos(Lat)*FMath::Sin(Lon),FMath::Sin(Lat));
                Low.East=EastAt(Low.Centre);
                Low.North=FVector::CrossProduct(Low.East,Low.Centre);
                Low.Spin=Lat*Rate<0. ? -1. : 1.;
                Low.Angle=Age*9.+Offset*UE_DOUBLE_TWO_PI;
            }
        }
    };

    inline void ApplySystems(FSample& Out, const FSystems& Systems, const FVector& Point, double Moisture)
    {
        for (const FLow& Low : Systems.Lows)
        {
            if (Low.Life<=0. || FVector::DotProduct(Low.Centre,Point)<.78) continue;
            const double X=FVector::DotProduct(Point,Low.East);
            const double Y=FVector::DotProduct(Point,Low.North);
            const double Distance=FMath::Sqrt(X*X+Y*Y);
            const double R=Distance/(.105+.165*Low.Life);
            // Carry irregular cloud edges around the centre with the local flow.
            if (R>=1.) continue;
            const double Force=Low.Life*FMath::SmoothStep(.25,.65,Moisture)*(1.-FMath::SmoothStep(.44,1.,R));
            const double Twist=Low.Spin*FMath::Atan2(Y,X)-Low.Angle+18.*Distance;
            const FVector Swirl(FMath::Cos(Twist)*R,FMath::Sin(Twist)*R,Low.Angle*.06);
            const double Noise=.24*FMath::PerlinNoise3D(Swirl*6.)+.14*FMath::PerlinNoise3D(Swirl*19.);
            const double Bands=FMath::SmoothStep(-.55,.85,FMath::Cos(3.*Twist+.90*FMath::Sin(Twist)+Noise*5.));
            const double Eye=FMath::SmoothStep(.028,.085,R);
            const double Core=1.-FMath::SmoothStep(.12,.29,R);
            const double Rain=Force*Eye*FMath::Clamp(.10+.91*Core+.60*Bands+1.35*Noise,0.,1.);
            Out.PressureDelta-=18.*Force*Core;
            Out.Spiral=FMath::Max(Out.Spiral,Rain);
            Out.Cloud=FMath::Lerp(Out.Cloud,Out.Cloud*Eye,Force);
            Out.Strength=FMath::Max(Out.Strength, Rain);
            Out.Humidity=FMath::Lerp(Out.Humidity,1.,Rain*.65);
            const FVector Tangent=FVector::CrossProduct(Point,Low.Centre);
            Out.WindMps+=Tangent*(Low.Spin*Force*32./FMath::Max(.026,Distance));
        }
    }

    // Travelling wave bands bend around moving low pressure centres. Evaluate
    // only requested points, including forecasts, without a planetary tick.
    inline FSample Evaluate(uint32 Seed, FVector Point, double Radius, double Seconds,
        double Moisture, double Celsius, double Declination, double Daylight, double Elevation, bool bDust, double RotationRate = UE_DOUBLE_TWO_PI/86400., const FSystems* Prepared=nullptr)
    {
        FSample Out;
        if (Radius <= 0. || Point.IsNearlyZero() || !FMath::IsFinite(Seconds)) return Out;
        const double Phase = (Seed % 65536u) * (UE_DOUBLE_TWO_PI / 65536.);
        Point.Normalize();
        const double Latitude=FMath::Asin(FMath::Clamp(Point.Z,-1.,1.));
        const double Drift = UE_DOUBLE_TWO_PI * FMath::Fmod(Seconds, 432000.) / 432000. + Phase;
        const double Direction=RotationRate<0. ? -1. : 1.;
        // Separate rotating fields avoid winding the noise into streaks at large stardates.
        const auto Backtrack=[&](double EastMps)
        {
            const double Period=UE_DOUBLE_TWO_PI*Radius/FMath::Abs(EastMps);
            return FQuat(FVector::UpVector,Direction*EastMps*FMath::Fmod(Seconds,Period)/Radius-Phase);
        };
        const FVector High=Backtrack(66.).RotateVector(Point);
        const double Wave=FMath::Sin(4.*High.X+3.*High.Y+Drift);
        const auto Air=BandsAt(Latitude,4.*Wave,Declination,RotationRate);
        const FVector East=EastAt(Point);
        const FVector North=FVector::CrossProduct(East,Point);
        // Let the jet follow the travelling meander, with zero polar drift.
        const double Crosswind=Direction*FMath::Cos(Latitude)*(2.+9.*Air.Jet)*
            FMath::Cos(4.*High.X+3.*High.Y+Drift);
        Out.UpperWindMps=East*Air.UpperEast+North*Crosswind;
        const FQuat Trades=Backtrack(-12.), West=Backtrack(21.);
        FVector Wind;
        const FVector P=Upstream(Point,Radius,Phase,Drift,Air.SurfaceEast,RotationRate,Wind);
        Out.Parcel=Trades.RotateVector(P);
        Out.WesterlyParcel=West.RotateVector(P);
        Out.WesterlyWeight=Air.Westerlies;
        Out.Cirrus=Air.Jet*FMath::Clamp(.48+.65*FMath::PerlinNoise3D(High*12.)+
            .28*FMath::PerlinNoise3D(High*37.),0.,1.);
        const double Belt=P.Z-.4*FMath::Sin(Declination);
        const auto Waves=[&](const FVector& Q)
        {
            const double Bend=FMath::Sin(6.*Q.Y+3.*Belt+Drift);
            const double Eddy=FMath::PerlinNoise3D(Q*5.+FVector(0.,0.,Bend))+
                .44*FMath::PerlinNoise3D(Q*12.)+.19*FMath::PerlinNoise3D(Q*29.);
            const double Boundary=FMath::Sin(7.*Q.X+4.*Belt+1.3*Bend+1.75*Eddy)+.28*FMath::Cos(9.*Q.Y-Drift);
            return FVector(Bend,.5+.5*FMath::Cos(5.*Q.Y-4.*Belt+Drift),FMath::Exp(-6.*Boundary*Boundary));
        };
        const FVector Field=Air.Westerlies<=0. ? Waves(Out.Parcel) : Air.Westerlies>=1. ? Waves(Out.WesterlyParcel) :
            FMath::Lerp(Waves(Out.Parcel),Waves(Out.WesterlyParcel),Air.Westerlies);
        const double Bend=Field.X,Lift=Field.Y,Ridge=Field.Z;
        Out.Humidity = FMath::Clamp(Moisture + .10*(1.-Daylight) + .12*Ridge + .08*Bend, 0., 1.);
        // The moving pressure wave and its tangential gradient use the same phase.
        // A local minimum gives convergence. Project to avoid any radial wind.
        const double Theta=4.*High.X+3.*High.Y+Drift;
        const FVector Gradient=FVector::VectorPlaneProject(
            Backtrack(66.).UnrotateVector(FVector(4.,3.,0.)),Point);
        Out.PressureDelta=7.*Wave-10.*Ridge;
        Wind-=Gradient*(FMath::Cos(Theta)*FMath::Min(2.,4000000./Radius));
        const double Fuel = bDust ? 1.-Out.Humidity : Out.Humidity;
        Out.Strength = Ridge * (.38 + .62*Lift) * FMath::Clamp(.24 + Fuel, 0., 1.);
        Out.Cloud = FMath::Clamp(.36*Out.Humidity + .22*Lift + .64*Out.Strength, 0., 1.);
        Out.WindMps = FVector::VectorPlaneProject(Wind,Point) *
            ((.55 + 1.25*Out.Strength)*FMath::Clamp(1.-Elevation/20000., .25, 1.));
        if (!bDust && Moisture>.25)
        {
            if (Prepared) ApplySystems(Out,*Prepared,Point,Moisture);
            else ApplySystems(Out,FSystems(Seed,Seconds,RotationRate),Point,Moisture);
            Out.Cloud=FMath::Max(Out.Cloud,Out.Spiral);
        }
        if (Out.Strength >= .62) Out.State = Weather::STORM;
        else if (!bDust && Out.Humidity > .85 && Daylight < .25 && Celsius < 22. && Out.Strength < .18) Out.State = Weather::FOG;
        else if (Out.Cloud >= .60) Out.State = Weather::OVERCAST;
        else if (Out.Cloud >= .40) Out.State = Weather::MODERATE_CLOUDS;
        else if (Out.Cloud >= .24) Out.State = Weather::HIGH_CLOUDS;
        return Out;
    }
}
