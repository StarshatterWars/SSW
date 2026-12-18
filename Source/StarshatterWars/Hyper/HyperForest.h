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
        static constexpr FLayer Layers[]={
#include "HyperForestLayers.inl"
            // Share 210 tree candidates per 380 m sector with the baked pine selector.
            {TEXT("/Game/EuropeanHornbeam/Geometry/SimpleWind/SM_EuropeanHornbeam_Forest_09.SM_EuropeanHornbeam_Forest_09"),380.f,46.f},
            // Independent Fab scans, separate from the advanced graph references.
            {TEXT("/Game/TerrainScans/wjwwdbj/wjwwdbj_tier_2/StaticMeshes/wjwwdbj_tier_2.wjwwdbj_tier_2"),210.f,7.f},
            {TEXT("/Game/TerrainScans/wfstchwaw/wfstchwaw_tier_2/StaticMeshes/wfstchwaw_tier_2.wfstchwaw_tier_2"),210.f,6.f},
            {TEXT("/Game/TerrainScans/vimrfjsaw/vimrfjsaw_tier_2/StaticMeshes/vimrfjsaw_tier_2.vimrfjsaw_tier_2"),210.f,10.f},
        };
        for (auto* Existing:Globe.Foliages)
            if (Existing && Existing->GetFName()==Name)
                return Existing->FoliageList.Num()==UE_ARRAY_COUNT(Layers);
        auto* Collection=NewObject<UWorldScapeFoliagesCollection>(&Globe,Name);
        for (const auto& Entry:Layers)
        {
            auto* Mesh=LoadObject<UStaticMesh>(nullptr,Entry.Path);
            if (!Mesh) continue;
            auto* Layer=NewObject<UWorldScapeFoliagesAsset>(Collection,Mesh->GetFName());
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
