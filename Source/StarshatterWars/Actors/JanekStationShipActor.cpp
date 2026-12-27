#include "JanekStationShipActor.h"
#include "Components/SpotLightComponent.h"
#include "WeatherController.h"
#include "Engine/World.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
    struct FJanekBuildingGroup
    {
        UStaticMesh* Mesh = nullptr;
        TArray<FTransform> Instances;
    };

    bool ReadJanekBuildingGroups(TArray<FJanekBuildingGroup>& Groups)
    {
        FString Text;
        TSharedPtr<FJsonObject> Layout;
        const FString Path = FPaths::ProjectContentDir() / TEXT("GameData/Galaxy/JanekAirbaseBuildings.json");
        if (!FFileHelper::LoadFileToString(Text, *Path) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Layout) || !Layout.IsValid())
            return false;

        const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
        if (!Layout->TryGetArrayField(TEXT("groups"), Entries) || Entries->IsEmpty())
            return false;

        for (const auto& Entry : *Entries)
        {
            const TSharedPtr<FJsonObject>* Group = nullptr;
            const TArray<TSharedPtr<FJsonValue>>* Instances = nullptr;
            FString MeshPath;
            if (!Entry->TryGetObject(Group) ||
                !(*Group)->TryGetStringField(TEXT("mesh"), MeshPath) ||
                !(*Group)->TryGetArrayField(TEXT("instances"), Instances) || Instances->IsEmpty())
                return false;

            auto& Building = Groups.AddDefaulted_GetRef();
            Building.Mesh = LoadObject<UStaticMesh>(nullptr, *MeshPath);
            if (!Building.Mesh)
                return false;

            for (const auto& Instance : *Instances)
            {
                const TArray<TSharedPtr<FJsonValue>>* Fields = nullptr;
                if (!Instance->TryGetArray(Fields) || Fields->Num() != 7)
                    return false;

                double Data[7];
                for (int32 Index = 0; Index < UE_ARRAY_COUNT(Data); ++Index)
                    if (!(*Fields)[Index]->TryGetNumber(Data[Index]) || !FMath::IsFinite(Data[Index]))
                        return false;

                const FVector Scale(Data[4], Data[5], Data[6]);
                if (Scale.GetMin() <= 0.)
                    return false;
                Building.Instances.Emplace(FRotator(0., Data[3], 0.),
                    FVector(Data[0], Data[1], Data[2]) * 100., Scale);
            }
            // Large aircraft shelter on the unused southwest apron. Reuse existing
            // material batches and full-size modules. The east face stays open.
            const FName MeshName=Building.Mesh->GetFName();
            if (MeshName==TEXT("SM_Roof_A_4x4m") || MeshName==TEXT("SM_Floor_A_4x4m"))
            {
                const double Z=MeshName==TEXT("SM_Roof_A_4x4m") ? 24. : -.52;
                for (int X=-298; X<-172; X+=4)
                    for (int Y=-258; Y<-164; Y+=4)
                        Building.Instances.Emplace(FVector(X,Y,Z)*100.);
            }
            if (MeshName==TEXT("SM_Wall_A_4x4m"))
            {
                for (int Z=0; Z<24; Z+=4)
                {
                    for (int X=-298; X<-172; X+=4)
                    {
                        Building.Instances.Emplace(FRotator::ZeroRotator,FVector(X,-260,Z)*100.);
                        Building.Instances.Emplace(FRotator(0.,180.,0.),FVector(X,-164,Z)*100.);
                    }
                    for (int Y=-258; Y<-164; Y+=4)
                        Building.Instances.Emplace(FRotator(0.,-90.,0.),FVector(-300,Y,Z)*100.);
                }
            }
        }
        return true;
    }
}

AJanekStationShipActor::AJanekStationShipActor()
{
    SetActorScale3D(FVector(4.0f));
    // Bound ships build their lights, engines and mounts from the parsed design.
    NavLightDefs.Reset();
}

bool AJanekStationShipActor::InstallGroundAirbase()
{
    if (bGroundAirbaseInstalled)
        return true;

    static const TSoftObjectPtr<UStaticMesh> Pavement(FSoftObjectPath(
        TEXT("/Game/Assets/Ground/JanekAirbase/SM_JanekRunwayAndApron.SM_JanekRunwayAndApron")));
    UStaticMesh* Runway = Pavement.LoadSynchronous();
    TArray<FJanekBuildingGroup> Groups;
    if (!HullMesh || !Runway || !ReadJanekBuildingGroups(Groups))
        return false;

    SetHullMesh(Runway);
    HullMesh->EmptyOverrideMaterials();
    // The original Base1 flight deck uses the same local pavement axes.
    HullMesh->SetWorldLocationAndRotation(GetActorLocation(), GetActorQuat() * FQuat(FVector::UpVector, HALF_PI));

    // The compound occupies the extended apron east of the original parking area.
    const FVector ApronOrigin(150., -610., 3.96);
    const double MeshToSite = GetPresentationUnitsPerMeter() / (100. * HullMesh->GetComponentScale().GetAbsMax());
    for (const FJanekBuildingGroup& Group : Groups)
    {
        auto* Building = NewObject<UInstancedStaticMeshComponent>(this);
        AddInstanceComponent(Building);
        Building->SetupAttachment(HullMesh);
        Building->SetMobility(EComponentMobility::Movable);
        Building->SetStaticMesh(Group.Mesh);
        Building->SetRelativeLocation(ApronOrigin);
        Building->SetRelativeScale3D(FVector(MeshToSite));
        Building->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Building->SetCanEverAffectNavigation(false);
        Building->ComponentTags.Add(TEXT("JanekAirbaseBuildings"));
        Building->AddInstances(Group.Instances, false, false, false);
        Building->RegisterComponent();
        // The roof modules already describe the covered footprint. Leave gaps
        // over the apron uncovered, even inside a building group's bounds.
        if (Group.Mesh->GetName()==TEXT("SM_Roof_A_4x4m"))
        {
            // Layout offsets use donor centimetres. Light radii use world units.
            if (GetNetMode()!=NM_DedicatedServer)
            {
                const float Units=GetPresentationUnitsPerMeter();
                auto Downlight=[&](FVector Position,float Radius)
                {
                    auto* Light=NewObject<USpotLightComponent>(this);
                    AddInstanceComponent(Light);
                    Light->SetupAttachment(Building);
                    Light->SetMobility(EComponentMobility::Movable);
                    Light->SetRelativeLocationAndRotation(Position*100.,FRotator(-90.,0.,0.));
                    Light->SetUseInverseSquaredFalloff(false);
                    Light->SetAttenuationRadius(Radius*Units);
                    Light->SetLightFalloffExponent(2.f);
                    Light->SetInnerConeAngle(45.f);
                    Light->SetOuterConeAngle(72.f);
                    Light->SetLightColor(FLinearColor(.89f,.95f,1.f));
                    Light->SetIntensity(3.f);
                    Light->SetCastShadows(false);
                    Light->SetVolumetricScatteringIntensity(0.f);
                    Light->MaxDrawDistance=95.f*Units;
                    Light->MaxDistanceFadeRange=20.f*Units;
                    Light->ComponentTags.Add(TEXT("JanekWorkLight"));
                    Light->RegisterComponent();
                };
                for (int X=-284; X<-172; X+=32)
                    for (int Y=-244; Y<-164; Y+=32)
                        Downlight(FVector(X,Y,23.),38.f);
                for (double Y : {6.5,10.,13.5})
                    Downlight({63.,Y,3.65},5.8f);
                for (double X : {-1.,1.})
                    for (double Y : {-1.,1.})
                    {
                        Downlight({-22.+7.*X,-75.+6.*Y,11.4},18.f);
                        Downlight({-20.+6.*X,-22.+5.*Y,7.4},14.f);
                        Downlight({-18.+6.*X,35.+5.*Y,7.4},14.f);
                    }
            }
            if (auto* Controller=GetWorld()->GetSubsystem<UWeatherController>())
            {
                TArray<FWeatherArea> Rooms;
                // One contiguous volume avoids 768 extra per-view roof tests.
                auto& LargeBay=Rooms.AddDefaulted_GetRef();
                LargeBay.Name=TEXT("JanekLargeAircraftShelter");
                LargeBay.bShelter=true;
                LargeBay.Centre=FVector(-236.,-212.,12.);
                LargeBay.Extent=FVector(64.,48.,12.);
                for (const FTransform& Tile:Group.Instances)
                {
                    const FVector Top=Tile.GetLocation()/100.;
                    if (Top.Z<=0. || Top.Z==24.) continue;
                    auto& Room=Rooms.AddDefaulted_GetRef();
                    Room.Name=TEXT("JanekRoof");
                    Room.bShelter=true;
                    Room.Centre=FVector(Top.X,Top.Y,Top.Z*.5);
                    Room.Extent=FVector(2.001,2.001,Top.Z*.5);
                }
                Controller->RegisterSite(Building,100.,MoveTemp(Rooms));
            }
        }
    }

    bGroundAirbaseInstalled = true;
    UE_LOG(LogTemp, Display, TEXT("[JanekAirbase] Proxima III airfield buildings and extended apron installed"));
    return true;
}
