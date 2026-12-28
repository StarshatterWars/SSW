#include "Components/InstancedStaticMeshComponent.h"
#include "HyperBiomes.h"
#include "Engine/StaticMesh.h"

// Native heightfields only. Live Janek has its own WorldScape foliage sectors.
void ANativeTerrainActor::StreamGroundCover(Terrain* Model,const FVector& Observer,const FVector& Center)
{
    if (!Model || !Model->GetRegion() || GetNetMode()==NM_DedicatedServer)
    {
        if (CoverCell.X!=MAX_int32)
            for (auto& Layer:CoverLayers) if (Layer) Layer->ClearInstances();
        CoverCell=FIntPoint(MAX_int32,MAX_int32);
        return;
    }
    constexpr int32 Width=FAirfieldBake::Step;
    const FIntPoint Here(FMath::RoundToInt(Observer.X/Width),FMath::RoundToInt(Observer.Z/Width));
    if (Here==CoverCell && LastModel==Model && Center==CoverCenter) return;
    CoverCell=Here;
    CoverCenter=Center;
    enum { Rock,Tree,Fern,Grass,NumLayers };
    static constexpr const TCHAR* Paths[]={
        TEXT("/Game/Models/MiningStation/SM_Mining_Asteroid_Small.SM_Mining_Asteroid_Small"),
        TEXT("/Game/EuropeanHornbeam/Geometry/SimpleWind/SM_EuropeanHornbeam_Forest_09.SM_EuropeanHornbeam_Forest_09"),
        TEXT("/Game/Hyper/ResourcePack/Environments/Foliage/Ferns/SM_Fern_03.SM_Fern_03"),
        TEXT("/Game/Hyper/ResourcePack/Environments/Foliage/grass_medium_01/Mesh/SM_grass_medium_01_grass_medium_01_large_a_LOD0.SM_grass_medium_01_grass_medium_01_large_a_LOD0")
    };
    TArray<FTransform> Groups[NumLayers];
    const FString RegionName=UTF8_TO_TCHAR(Model->GetRegion()->GetName());
    const uint32 Seed=FCrc::StrCrc32(*RegionName);
    const double Step=FMath::Max(1.,Model->NativeSampleSpacing());
    // Follow the exact triangle split of the visible grid, even on steep relief.
    auto Surface=[Model,Step](double X,double Z)
    {
        const double I=FMath::FloorToDouble(X/Step)*Step,J=FMath::FloorToDouble(Z/Step)*Step;
        const double U=(X-I)/Step,V=(Z-J)/Step;
        const double B=Model->Height(I+Step,J),C=Model->Height(I,J+Step);
        if (U+V<=1.) return (1.-U-V)*Model->Height(I,J)+U*B+V*C;
        return (U+V-1.)*Model->Height(I+Step,J+Step)+(1.-V)*B+(1.-U)*C;
    };
    for (int32 J=Here.Y-4;J<=Here.Y+4;++J)
    for (int32 I=Here.X-4;I<=Here.X+4;++I)
    {
        const double X=double(I)*Width,Z=double(J)*Width;
        if (FMath::Max(FMath::Abs(X-Center.X),FMath::Abs(Z-Center.Z))+Width>128*Step) continue;
        const auto* Cached=Model->BakedCell(X,Z);
        if (Cached && !Cached->Density) continue;
        FName A,B;
        double Blend,Density;
        if (Cached)
        {
            A=HyperBiomes::Definitions()[Cached->Primary].Name;
            B=HyperBiomes::Definitions()[Cached->Secondary].Name;
            Blend=Cached->Blend/255.;
            Density=Cached->Density;
        }
        else
        {
            const double H=Model->Height(X,Z);
            const double Slope=FVector2D(Model->Height(X+32,Z)-H,Model->Height(X,Z+32)-H).Size()/32.;
            if (Slope>=.65) continue;
            const auto Sample=HyperPlanetClimate::Sample(*Model->GetRegion(),{X,Z},H,Slope);
            A=Sample.Biome; B=Sample.NeighborBiome; Blend=Sample.NeighborWeight;
            auto Rate=[](FName Name)
            {
                const int32 K=HyperBiomes::Definitions().IndexOfByPredicate([Name](const auto& Row){return Row.Name==Name;});
                return K<0 ? 0. : double(FAirfieldBake::Density(K));
            };
            Density=FMath::Lerp(Rate(A),Rate(B),Blend);
        }
        FRandomStream Random(int32(Seed ^ (uint32(I)*73856093u) ^ (uint32(J)*19349663u)));
        for (int32 K=0;K<48;++K)
        {
            if (Random.FRand()*255.>=Density) continue;
            const double PX=X+Random.FRandRange(-98.f,98.f),PZ=Z+Random.FRandRange(-98.f,98.f);
            const double H=Surface(PX,PZ);
            if (H<0.) continue;
            using F=HyperBiomes::EFamily;
            const auto Kind=HyperBiomes::Match(Random.FRand()<Blend ? B : A).Id;
            int32 Layer=Rock;
            switch(Kind)
            {
            case F::Forest: Layer=Random.FRand()<.72 ? Tree : Fern; break;
            case F::Wetland: Layer=Random.FRand()<.65 ? Fern : Grass; break;
            case F::Grassland: Layer=Random.FRand()<.04 ? Tree : Grass; break;
            case F::Tundra: Layer=Random.FRand()<.5 ? Grass : Rock; break;
            case F::Alpine: case F::Desert: case F::Barren: break;
            default: continue;
            }
            const double Size=Random.FRandRange(.65f,1.25f)*(Kind==F::Alpine ? 2. : Kind==F::Desert ? .55 : 1.);
            Groups[Layer].Emplace(FRotator(0,Random.FRand()*360.,0),FVector(PZ-Center.Z,PX-Center.X,H),FVector(Size));
        }
    }
    CoverLayers.SetNum(NumLayers);
    for (int32 L=0;L<NumLayers;++L)
    {
        auto& Batch=CoverLayers[L];
        if (Batch) Batch->ClearInstances();
        if (Groups[L].IsEmpty()) continue;
        if (!Batch)
        {
            auto* Asset=LoadObject<UStaticMesh>(nullptr,Paths[L]);
            if (!Asset) continue;
            Batch=NewObject<UInstancedStaticMeshComponent>(this);
            Batch->SetupAttachment(GetRootComponent());
            Batch->SetStaticMesh(Asset);
            Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Batch->SetCanEverAffectNavigation(false);
            Batch->SetCastShadow(false);
            Batch->SetCullDistances(500,750);
            Batch->RegisterComponent();
        }
        const auto Bounds=Batch->GetStaticMesh()->GetBounds();
        for (auto& T:Groups[L])
        {
            const double Scale=T.GetScale3D().X*(L==Rock ? 1.8/FMath::Max(1.,double(Bounds.SphereRadius)) : .01);
            T.SetScale3D(FVector(Scale));
            if (L==Rock) T.AddToTranslation(-T.TransformVector(Bounds.Origin));
        }
        Batch->AddInstances(Groups[L],false,false,false);
    }
}
