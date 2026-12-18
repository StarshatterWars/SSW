#pragma once
#include "CoreMinimal.h"

// Planet-fixed address for prefetch, diagnostics and future authored overrides.
// Tangent projection keeps the poles finite. Ties resolve X, then Y, then Z.
struct FWSPlanetSector
{
    int32 Face=0, Level=0, U=0, V=0;
    bool operator==(const FWSPlanetSector&) const = default;

    static FWSPlanetSector Locate(FVector P,double Radius)
    {
        const FVector A=P.GetAbs();
        const double Max=A.GetMax();
        if (Max<=UE_SMALL_NUMBER || Radius<=0.) return {};
        const int32 L=FMath::Clamp(FMath::RoundToInt(FMath::Log2(Radius*UE_HALF_PI/4096.)),0,20);
        const int32 Edge=1<<L;
        const auto Index=[&](double T)
        {
            return FMath::Clamp(FMath::FloorToInt32((.5+2.*FMath::Atan(T/Max)/UE_PI)*Edge),0,Edge-1);
        };
        if (A.X==Max) return {P.X<0 ? -1 : 1,L,Index(P.Y),Index(P.Z)};
        if (A.Y==Max) return {P.Y<0 ? -2 : 2,L,Index(P.X),Index(P.Z)};
        return {P.Z<0 ? -3 : 3,L,Index(P.X),Index(P.Y)};
    }
};

// One game-thread record per layer, including sectors that produced no instances.
// Native WorldScape scatter cells use nearest integer rounding rather than floor.
struct FWSFoliageWindow
{
    struct FCell
    {
        FVector Grid=FVector::ZeroVector;
        double Size=0;
        bool Active=false;
        bool Changed=false;
    };
    TArray<FCell> Cells;
    FWSPlanetSector Sector;
    void Reset() { Cells.Reset(); Sector={}; }

    bool Visit(int32 Layer,const FVector& Local,double Distance,double Size)
    {
        if (Cells.Num()<=Layer) Cells.SetNum(Layer+1);
        FCell& Last=Cells[Layer];
        Last.Changed=false;
        if (Size<=0. || Distance>=2.*Size)
        {
            Last.Active=false;
            return false;
        }
        const FVector Grid(round(Local.X/Size),round(Local.Y/Size),round(Local.Z/Size));
        if (Last.Active && Last.Size==Size && Last.Grid==Grid) return false;
        Last={Grid,Size,true,true};
        return true;
    }
};
