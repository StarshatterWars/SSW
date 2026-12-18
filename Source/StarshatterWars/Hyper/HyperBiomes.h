#pragma once
#include "CoreMinimal.h"

// Named families in Hyper 5.0 Core/WeatherManager/Datamodel/Enumerations/E_Biomes.
// These are local flags, never serialized Blueprint enum numbers.
namespace HyperBiomes
{
    enum class EFamily : uint8
    {
        None=0, Aquatic=1, Grassland=2, Forest=4, Desert=8, Tundra=16
    };
    ENUM_CLASS_FLAGS(EFamily)

    struct FMatch
    {
        EFamily Families=EFamily::None;
        bool bKnown=false;
        bool Has(EFamily Family) const { return EnumHasAnyFlags(Families,Family); }
        bool HasSurfaceWeather() const { return Families!=EFamily::None; }
    };

    inline FMatch Match(FName Name)
    {
        static const FName Aquatic(TEXT("Aquatic")),Grassland(TEXT("Grassland")),Forest(TEXT("Forest")),
            Desert(TEXT("Desert")),Tundra(TEXT("Tundra")),Alpine(TEXT("Alpine")),Wetland(TEXT("Wetland")),
            Barren(TEXT("Barren")),GasGiant(TEXT("GasGiant"));
        if (Name==Aquatic) return {EFamily::Aquatic,true};
        if (Name==Grassland) return {EFamily::Grassland,true};
        if (Name==Forest) return {EFamily::Forest,true};
        if (Name==Desert) return {EFamily::Desert,true};
        if (Name==Tundra || Name==Alpine) return {EFamily::Tundra,true};
        if (Name==Wetland) return {EFamily::Grassland|EFamily::Aquatic,true};
        if (Name==Barren || Name==GasGiant) return {EFamily::None,true};
        return {};
    }

    // Resolve the palette once while reading the catalog. Keep wetland distinct
    // from a planet which allows open water and meadows but no marshes.
    struct FPalette
    {
        EFamily Families=EFamily::None;
        bool bMarsh=false, bOpenWater=false, bMeadow=false;
        bool Add(FName Name)
        {
            const FMatch M=Match(Name);
            if (!M.bKnown) return false;
            Families|=M.Families;
            bMarsh|=M.Has(EFamily::Grassland) && M.Has(EFamily::Aquatic);
            bOpenWater|=M.Families==EFamily::Aquatic;
            bMeadow|=M.Families==EFamily::Grassland;
            return true;
        }
        bool Has(EFamily Family) const { return EnumHasAnyFlags(Families,Family); }
    };
}
