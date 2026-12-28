#pragma once
#include "CoreMinimal.h"

struct FAirfieldBake
{
    struct FSite { const TCHAR* Name; const TCHAR* Region; int32 X,Z; };
    static constexpr FSite Sites[]={
        {TEXT("Janek"),TEXT("Janek Station"),-25000,0},
        {TEXT("Foothill"),TEXT("Telmera"),-56000,-49000},
        {TEXT("Tanis"),TEXT("Tanis"),54000,5000},
        {TEXT("Lovo"),TEXT("Lovo"),-25000,25000},
        {TEXT("Tiger"),TEXT("Tiger Bay"),-55000,-8000},
        {TEXT("Radix"),TEXT("Shadow Canyon"),40000,-90000},
        {TEXT("Telmera"),TEXT("Telmera"),55000,22000}
    };
    // A 4km biome apron surrounds the 24km graded square.
    static constexpr int32 Radius=16000, Step=200, N=2*Radius/Step+1;
    struct FCell { float Height; uint8 Primary,Secondary,Blend,Density; };
    static_assert(sizeof(FCell)==8);
    const FSite* Site=nullptr;
    TArray<FCell> Cells;
    bool Load(const FSite& Field);
    const FCell* Find(double X,double Z) const;
    double Interpolate(double X,double Z) const;
    static uint8 Density(uint8 Biome);
    static FString Path(const FSite& Field);
    static uint32 Signature(const FSite& Field);
};
