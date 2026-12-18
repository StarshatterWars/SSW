#pragma once
#include "CoreMinimal.h"

#include "HyperClimateData.h"

namespace HyperBiomes
{
    using EFamily=EHyperBiome;
    using FDefinition=FHyperBiomeDefinition;

    // The five donor names are from Hyper 5.0 E_Biomes. SSW supplies the
    // weather centres (degrees C / 30, moisture, relief), tint and extensions.
    inline TConstArrayView<FDefinition> Definitions()
    {
        using F=EFamily;
        static const FDefinition Rows[] = {
            {TEXT("Barren"),    F::Barren,    F::None,                    {-.4, .02, .25}, {.79f, .78f, .77f}},
            {TEXT("GasGiant"),  F::None,      F::None,                    {-.6, .00, .00}, {1.f, 1.f, 1.f}},
            {TEXT("Desert"),    F::Desert,    F::None,                    {1.0, .13, .12}, {1.08f, .92f, .77f}},
            {TEXT("Grassland"), F::Grassland, F::None,                    {.53, .43, .15}, {.95f, 1.f, .84f}},
            {TEXT("Forest"),    F::Forest,    F::None,                    {.60, .70, .18}, {.83f, .98f, .85f}},
            {TEXT("Wetland"),   F::Wetland,   F::Aquatic | F::Grassland, {.63, .85, .02}, {.78f, .91f, .84f}},
            {TEXT("Aquatic"),   F::Aquatic,   F::None,                    {.54, .99, -.25}, {.80f, .93f, .99f}},
            {TEXT("Tundra"),    F::Tundra,    F::None,                    {-.2, .47, .21}, {.86f, .90f, .96f}},
            {TEXT("Alpine"),    F::Alpine,    F::Tundra,                  {-.17, .51, .85}, {1.02f, 1.04f, 1.07f}}
        };
        return MakeArrayView(Rows);
    }

    struct FMatch
    {
        EFamily Id=EFamily::None;
        EFamily Families=EFamily::None;
        bool bKnown=false;
        bool Has(EFamily Family) const { return EnumHasAnyFlags(Families,Family); }
        bool HasSurfaceWeather() const { return Id!=EFamily::None && Id!=EFamily::Barren; }
    };

    inline FMatch Match(FName Name)
    {
        for (const auto& Row:Definitions())
            if (Name==Row.Name) return {Row.Id,Row.Id|Row.Traits,true};
        return {};
    }

    // Keep exact catalog permissions separate from inherited biome traits.
    struct FPalette
    {
        EFamily Allowed=EFamily::None, Families=EFamily::None;
        bool bGasGiant=false;
        bool Add(FName Name)
        {
            const FMatch M=Match(Name);
            if (!M.bKnown) return false;
            bGasGiant|=M.Id==EFamily::None;
            Allowed|=M.Id;
            Families|=M.Families;
            return true;
        }
        bool Allows(EFamily Family) const
        {
            return Family==EFamily::None ? bGasGiant : EnumHasAnyFlags(Allowed,Family);
        }
        bool Has(EFamily Family) const { return EnumHasAnyFlags(Families,Family); }
    };
}
