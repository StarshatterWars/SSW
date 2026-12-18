#pragma once
#include "WorldScapeRoot.h"
#include "WSClimateTable.h"
#include "WorldScapeFoliagesCollection.h"

namespace HyperForest
{
    struct FLayer
    {
        const TCHAR* Path;
        float SectorMetres;
        float Candidates;
    };

    // Hyper's Landscape sampler is planar. Use its baked mesh selectors with
    // WorldScape's spherical sector sampler, climate masks and instancing.
    inline bool Install(AWorldScapeRoot& Globe)
    {
        if (!Globe.SurfaceClimateTable || !Globe.SurfaceClimateTable->bVegetated ||
            Globe.GetNetMode()==NM_DedicatedServer) return false;
        static const FName Name(TEXT("HyperForest"));
        for (auto* Existing:Globe.Foliages)
            if (Existing && Existing->GetFName()==Name) return true;
        static constexpr FLayer Layers[]={
#include "HyperForestLayers.inl"
        };
        auto* Collection=NewObject<UWorldScapeFoliagesCollection>(&Globe,Name);
        for (const auto& Entry:Layers)
        {
            auto* Mesh=LoadObject<UStaticMesh>(nullptr,Entry.Path);
            if (!Mesh) continue;
            auto* Layer=NewObject<UWorldScapeFoliagesAsset>(Collection);
            Layer->StaticMesh=Mesh;
            Layer->bOverrideCollectionConstraint=true;
            Layer->SpawnInWater=EFoliageWaterSpawn::OutsideWater;
            Layer->Temperature=FWorldScapeFoliagesContraintNormalized(.27f,.45f,.76f,.9f);
            Layer->Humidity=FWorldScapeFoliagesContraintNormalized(.36f,.56f,.92f,1.f);
            Layer->Slope=FWorldScapeFoliagesContraintNormalized(0.f,0.f,.18f,.38f);
            Layer->FoliageSectorSize=Entry.SectorMetres;
            Layer->FoliagesCount=Entry.Candidates;
            Layer->MinScale=.008f;
            Layer->MaxScale=.012f;
            Layer->bCollision=false;
            Layer->bGenerateOnServer=false;
            Layer->bCastShadows=false;
            Layer->bCastFarShadow=false;
            Layer->bCastDistanceFieldIndirectShadow=false;
            Layer->bAffectDistanceFieldLighting=false;
            Collection->FoliageList.Add(Layer);
        }
        Globe.Foliages.Add(Collection);
        return Collection->FoliageList.Num()==UE_ARRAY_COUNT(Layers);
    }
}
