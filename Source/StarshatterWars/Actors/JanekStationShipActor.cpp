#include "JanekStationShipActor.h"
#include "Components/BoxComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "JanekSurfaceGrade.h"
#include "../Mission/JanekOperations.h"
#include "FighterActor.h"
#include "FighterLandingGearComponent.h"
#include "OrionTowComponent.h"
#include "ZodiacShipActor.h"
#include "Sim.h"
#include "InputCoreTypes.h"
#include "Components/SpotLightComponent.h"
#include "WeatherController.h"
#include "OrionDutyCrew.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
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

    // Work in pavement-local axes so both strips, including the diagonal, stay
    // inside the perimeter even on rotated bases. Donor meshes are in centimetres.
    void InstallAirfieldFence(AActor& Owner, USceneComponent& Frame, UStaticMesh& Panel,
        const FBox& SiteBounds, double Unit, FName Site)
    {
        const FBox Bounds=Panel.GetBoundingBox();
        const FVector Size=Bounds.GetSize();
        const double Width=Size.X*.01*Unit, Height=Size.Z*.01*Unit;
        if (Width<=0 || Height<=0 || !SiteBounds.IsValid) return;
        const double Ground=(JanekSurfaceGrade::SoilHeight-.25)*Unit;
        const FVector Lo=SiteBounds.Min-FVector(180.*Unit);
        const FVector Hi=SiteBounds.Max+FVector(180.*Unit);
        const FVector Corners[]={{Lo.X,Lo.Y,Ground},{Hi.X,Lo.Y,Ground},
            {Hi.X,Hi.Y,Ground},{Lo.X,Hi.Y,Ground}};
        auto* Fence=NewObject<UHierarchicalInstancedStaticMeshComponent>(&Owner);
        Owner.AddInstanceComponent(Fence);
        Fence->SetupAttachment(&Frame);
        Fence->SetMobility(EComponentMobility::Movable);
        // The trim uses a translucent material. Preserve the source panel bounds for the runway safety check.
        Fence->bDisallowNanite=true;
        Fence->SetStaticMesh(&Panel);
        Fence->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Fence->SetGenerateOverlapEvents(false);
        Fence->SetCanEverAffectNavigation(false);
        Fence->SetCastShadow(false);
        Fence->ComponentTags.Add(TEXT("AirfieldPerimeter"));
        TArray<FTransform> Panels;
        const FVector Foot(Bounds.GetCenter().X,Bounds.GetCenter().Y,Bounds.Min.Z);
        for(int32 Side=0;Side<4;++Side)
        {
            const FVector A=Corners[Side], B=Corners[(Side+1)%4];
            const double Length=(B-A).Size();
            const int32 N=FMath::Max(1,FMath::CeilToInt(Length/Width));
            const double Pitch=Length/N;
            const FQuat Rotation=(B-A).Rotation().Quaternion();
            const FVector Scale((Pitch+.015*Unit)/Size.X,.01*Unit,.01*Unit);
            const FVector Offset=Rotation.RotateVector(Scale*Foot);
            for(int32 I=0;I<N;++I)
                Panels.Emplace(Rotation,FMath::Lerp(A,B,(I+.5)/N)-Offset,Scale);

            // Overlap at corners. No per-panel physics, aircraft collision or navmesh rebuild.
            auto* Rail=NewObject<UBoxComponent>(&Owner);
            Owner.AddInstanceComponent(Rail);
            Rail->SetupAttachment(&Frame);
            Rail->SetRelativeLocationAndRotation((A+B)*.5+FVector(0.,0.,Height*.5),Rotation);
            Rail->SetBoxExtent(FVector(Length*.5+.16*Unit,.13*Unit,Height*.5));
            Rail->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Rail->SetCollisionResponseToAllChannels(ECR_Ignore);
            Rail->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
            Rail->SetCollisionResponseToChannel(ECC_Camera,ECR_Block);
            Rail->SetGenerateOverlapEvents(false);
            Rail->SetCanEverAffectNavigation(false);
            Rail->ComponentTags.Add(TEXT("AirfieldPedestrianBoundary"));
            Rail->RegisterComponent();
        }
        Fence->AddInstances(Panels,false,false,false);
        Fence->RegisterComponent();
        UE_LOG(LogTemp,Display,TEXT("[AirfieldPerimeter] %s panels=%d size=%.0fx%.0f m"),
            *Site.ToString(),Panels.Num(),(Hi.X-Lo.X)/Unit,(Hi.Y-Lo.Y)/Unit);
    }

    // Two 40 m service bays share the large shelter's north wall. Keep a
    // 32 m opening into each and a separate pedestrian route to pilot seating.
    bool IsJanekPassage(int X,int Z)
    {
        return (Z<8 && (FMath::Abs(X+264)<16 || FMath::Abs(X+224)<16)) ||
               (Z==0 && X==-194);
    }

    bool FitJanekAnnex(TArray<FJanekBuildingGroup>& Groups)
    {
        auto Equipment=[&](const TCHAR* Asset, TArray<FVector> Marks)
        {
            UStaticMesh* Mesh=LoadObject<UStaticMesh>(nullptr,Asset);
            if (!Mesh) return false;
            const FBox Bounds=Mesh->GetBoundingBox();
            const FVector Foot(Bounds.GetCenter().X,Bounds.GetCenter().Y,Bounds.Min.Z);
            auto& Group=Groups.AddDefaulted_GetRef();
            Group.Mesh=Mesh;
            for (const auto& Mark:Marks)
            {
                const FRotator Rotation(0.,Mark.Z,0.);
                Group.Instances.Emplace(Rotation,FVector(Mark.X*100.,Mark.Y*100.,.5)-Rotation.RotateVector(Foot));
            }
            return true;
        };
        TArray<FVector> Seats,Desks,Benches,Racks,Rotors,Tools;
        for (double X:{-201.,-199.,-192.,-190.})
            for (double Y:{-162.5,-161.,-155.5,-154.5}) Seats.Emplace(X,Y,0.);
        for (double X:{-201.,-197.,-193.}) Desks.Emplace(X,-153.5,90.);
        for (double X:{-264.,-224.})
        {
            for (int I=-4; I<=4; ++I)
                Benches.Emplace(X+I*2.,-125.5,0.);
            for (double Side:{-1.,1.})
            {
                for (int I=0; I<5; ++I)
                    Racks.Emplace(X+Side*18.,-130.-2.5*I,Side>0 ? -90. : 90.);
                Rotors.Emplace(X+Side*15.,-128.,0.);
                Tools.Emplace(X+Side*17.,-149.,Side>0 ? -90. : 90.);
            }
        }
        return Equipment(TEXT("/Game/Models/Orion/RoomEquipment/SM_OrionTransitBench"),MoveTemp(Seats)) &&
            Equipment(TEXT("/Game/Models/Orion/RoomEquipment/SM_OrionStraightConsole"),MoveTemp(Desks)) &&
            Equipment(TEXT("/Game/Models/Orion/RoomEquipment/SM_OrionFlightMaintenanceBench"),MoveTemp(Benches)) &&
            Equipment(TEXT("/Game/Models/Orion/RoomEquipment/SM_OrionServiceRack"),MoveTemp(Racks)) &&
            Equipment(TEXT("/Game/Models/Orion/Equipment/MachineShop/SM_OrionRotorStand"),MoveTemp(Rotors)) &&
            Equipment(TEXT("/Game/Models/Orion/Equipment/MachineShop/SM_OrionFabricationCabinet"),MoveTemp(Tools));
    }

    // The service precinct is north of the taxi and approach lanes. Reuse
    // already loaded material batches and keep the shared maintenance bays.
    void FitServicePrecinct(TArray<FJanekBuildingGroup>& Groups,FName Site,GroundAirfield::EMark Mark)
    {
        using GroundAirfield::EMark;
        if (Site.IsNone() || Site==TEXT("Janek Station")) return;
        const auto Place=[&](FName Name,double X,double Y,double Z,double Yaw=0.,FVector Scale=FVector::OneVector)
        {
            for (auto& G:Groups)
                if (G.Mesh->GetFName()==Name)
                {
                    G.Instances.Emplace(FRotator(0.,Yaw,0.),FVector(X,Y,Z)*100.,Scale);
                    return;
                }
        };
        const auto Hall=[&](int X,int Y,int W,int D,int H)
        {
            const int Left=X-W/2,Right=X+W/2,Front=Y-D/2,Back=Y+D/2;
            for (int U=Left+2;U<Right;U+=4)
            {
                for (int V=Front+2;V<Back;V+=4)
                {
                    Place(TEXT("SM_Roof_A_4x4m"),U,V,H);
                    Place(TEXT("SM_Floor_A_4x4m"),U,V,-.52);
                }
                for (int Z=0;Z<H;Z+=4)
                {
                    const bool Door=Z==0 && U==X;
                    const bool Glass=Z==H-4 && FMath::Abs(U-X)>4 && Mark!=EMark::Marakan;
                    Place(Door ? TEXT("SM_Gate_A_4x4m") : Glass ? TEXT("SM_Wall_B_4x4m_Window") : TEXT("SM_Wall_A_4x4m"),U,Front,Z);
                    Place(TEXT("SM_Wall_A_4x4m"),U,Back,Z,180.);
                }
            }
            for (int V=Front+2;V<Back;V+=4)
                for (int Z=0;Z<H;Z+=4)
                {
                    Place(TEXT("SM_Wall_A_4x4m"),Left,V,Z,-90.);
                    Place(TEXT("SM_Wall_A_4x4m"),Right,V,Z,90.);
                }
            if (Mark!=EMark::Civilian)
                Place(TEXT("SM_JanekAllianceMark"),X,Front-.24,6.,0.,FVector(2.75));
        };
        if (Site==TEXT("Foothill Base"))
        {
            // Paired Dantari solar operations halls.
            for (int X:{-94,-52})
            {
                Hall(X,92,28,16,8);
                for (int U=-8;U<=8;U+=8) Place(TEXT("SM_SolarPanel"),X+U,92,8.,180.);
            }
        }
        else if (Site==TEXT("Tanis Base"))
        {
            // Dantari highland observatory and low auxiliary wings.
            Hall(-76,105,20,24,20);
            Place(TEXT("SM_Antenna_A"),-76,105,20);
            for (int X:{-108,-44}) Hall(X,88,20,16,8);
        }
        else if (Site==TEXT("Lovo Base"))
        {
            // Marakan fuel depot with two guarded tank rows.
            Hall(-52,94,28,24,12);
            for (int X:{-116,-100,-84}) for (int Y:{84,104})
                Place(TEXT("SM_Tank"),X,Y,0.,0.,FVector(1.5,1.5,1.25));
        }
        else if (Site==TEXT("Tiger Base"))
        {
            // Paired Marakan watch towers flanking a recessed command post.
            for (int X:{-112,-40})
            {
                Hall(X,86,12,16,20);
                Place(TEXT("SM_RTower"),X,86,20.,90.);
            }
            Hall(-76,111,36,16,12);
        }
        else if (Site==TEXT("Radix Base"))
        {
            // Stepped communications battery.
            for (int I=0;I<3;++I)
            {
                const int X=-48-36*I,Y=82+17*I,H=8+8*I;
                Hall(X,Y,20,20,H);
                Place(TEXT("SM_Antenna_A"),X,Y,H);
            }
        }
        else if (Site==TEXT("Telmera Starport"))
        {
            Hall(-80,115,68,16,8);
            for (int X=-112;X<=-48;X+=16)
                for (int Y:{76,92}) Place(TEXT("SM_Container"),X,Y,0.);
        }
    }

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
            // material batches with 8 m panels on uninterrupted spans. The east face stays open.
            const FName MeshName=Building.Mesh->GetFName();
            if (MeshName==TEXT("SM_Roof_A_4x4m") || MeshName==TEXT("SM_Floor_A_4x4m"))
            {
                const double Z=MeshName==TEXT("SM_Roof_A_4x4m") ? 24. : -.52;
                for (int X=-296; X<-172; X+=8)
                    for (int Y=-256; Y<-164; Y+=8)
                        Building.Instances.Emplace(FRotator::ZeroRotator,FVector(X,Y,Z)*100.,FVector(2.,2.,1.));
            }
            if (MeshName==TEXT("SM_Roof_A_4x4m") || MeshName==TEXT("SM_Floor_A_4x4m"))
            {
                const bool Roof=MeshName==TEXT("SM_Roof_A_4x4m");
                for (int X=-282; X<-188; X+=4)
                    for (int Y=-162; Y<(X<-204 ? -124 : -152); Y+=4)
                        Building.Instances.Emplace(FVector(X,Y,Roof ? (X<-204 ? 12. : 4.) : -.52)*100.);
            }
            if (MeshName==TEXT("SM_Wall_A_4x4m"))
            {
                for (int Z=0; Z<12; Z+=4)
                {
                    for (int X=-282; X<-204; X+=4)
                        Building.Instances.Emplace(FRotator(0.,180.,0.),FVector(X,-124,Z)*100.);
                    for (int Y=-162; Y<-124; Y+=4)
                        for (int X:{-284,-244,-204})
                            if (!(X==-204 && Y==-158 && Z==0))
                                Building.Instances.Emplace(FRotator(0.,90.,0.),FVector(X,Y,Z)*100.);
                }
                for (int X=-202; X<-188; X+=4)
                    Building.Instances.Emplace(FRotator(0.,180.,0.),FVector(X,-152,0)*100.);
                for (int Y=-162; Y<-152; Y+=4)
                    Building.Instances.Emplace(FRotator(0.,90.,0.),FVector(-188,Y,0)*100.);
                for (int Z=0; Z<24; Z+=4)
                {
                    for (int X=-298; X<-172; X+=4)
                    {
                        if ((X+298)%8==0 && Z%8==0)
                            Building.Instances.Emplace(FRotator::ZeroRotator,FVector(X+2,-260,Z)*100.,FVector(2.,1.,2.));
                        if (!IsJanekPassage(X,Z))
                            Building.Instances.Emplace(FRotator(0.,180.,0.),FVector(X,-164,Z)*100.);
                    }
                    if (Z%8==0)
                        for (int Y=-256; Y<-164; Y+=8)
                            Building.Instances.Emplace(FRotator(0.,-90.,0.),FVector(-300,Y,Z)*100.,FVector(2.,1.,2.));
                }
            }
        }
        return FitJanekAnnex(Groups);
    }
}

#include "LevelSequence.h"
#include "UObject/ConstructorHelpers.h"

AJanekStationShipActor::AJanekStationShipActor()
{
    HangarGear.LoadInConstructor();
    SetActorScale3D(FVector(4.0f));
    // Bound ships build their lights, engines and mounts from the parsed design.
    NavLightDefs.Reset();
}

bool AJanekStationShipActor::InstallGroundAirbase(GroundAirfield::EMark Mark, FName Site)
{
    if (bGroundAirbaseInstalled)
        return true;

    static const TSoftObjectPtr<UStaticMesh> Pavement(FSoftObjectPath(
        TEXT("/Game/Assets/Ground/JanekAirbase/SM_JanekFlightLine.SM_JanekFlightLine")));
    UStaticMesh* Runway = Pavement.LoadSynchronous();
    TArray<FJanekBuildingGroup> Groups;
    auto* BoundaryMesh=LoadObject<UStaticMesh>(nullptr,TEXT("/Game/SciFiMegaBundle/Meshes/Exterior/SM_Exterior_Fence_1.SM_Exterior_Fence_1"));
    if (!HullMesh || !Runway || !BoundaryMesh || !ReadJanekBuildingGroups(Groups))
        return false;

    using GroundAirfield::EMark;
    UMaterialInterface* Seal=nullptr;
    UMaterialInterface* Generator=nullptr;
    if (Mark!=EMark::Alliance)
    {
        const TCHAR* Prefix=Mark==EMark::Marakan ? TEXT("Marakan") :
            Mark==EMark::Dantari ? TEXT("Dantari") : TEXT("Civilian");
        const auto LoadPaint=[Prefix](const TCHAR* Part)
        {
            const FString Name=FString::Printf(TEXT("M_%s%s"),Prefix,Part);
            return LoadObject<UMaterialInterface>(nullptr,
                *(TEXT("/Game/Assets/Ground/JanekAirbase/")+Name+TEXT(".")+Name));
        };
        if (Mark!=EMark::Civilian) Seal=LoadPaint(TEXT("Mark"));
        Generator=LoadPaint(TEXT("Generator"));
        if (!Generator || (Mark!=EMark::Civilian && !Seal)) return false;
    }

    FitServicePrecinct(Groups,Site,Mark);
    // The sequence contains a camera template. Load after engine registries exist.
    RecoveryShot=LoadObject<ULevelSequence>(nullptr,
        TEXT("/Game/Assets/Ground/JanekAirbase/LS_JanekRecovery.LS_JanekRecovery"));
    SetHullMesh(Runway);
    HullMesh->EmptyOverrideMaterials();
    // The original Base1 flight deck uses the same local pavement axes.
    HullMesh->SetWorldLocationAndRotation(GetActorLocation(), GetActorQuat() * FQuat(FVector::UpVector, HALF_PI));

    // The compound occupies the extended apron east of the original parking area.
    const FVector ApronOrigin(150., 610., 4.);
    const double MeshToSite = GetPresentationUnitsPerMeter() / (100. * HullMesh->GetComponentScale().GetAbsMax());
    FBox SiteBounds=Runway->GetBoundingBox();
    for (const FJanekBuildingGroup& Group : Groups)
    {
        for (const FTransform& Instance : Group.Instances)
        {
            const FBox Box=Group.Mesh->GetBoundingBox().TransformBy(Instance);
            SiteBounds+=ApronOrigin+Box.Min*MeshToSite;
            SiteBounds+=ApronOrigin+Box.Max*MeshToSite;
        }
        // Partition large, fixed batches spatially without splitting materials or
        // duplicating components. Nanite already culls individual instances.
        UInstancedStaticMeshComponent* Building;
        if (Group.Instances.Num()>=64 && !Group.Mesh->HasValidNaniteData())
            Building=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        else
            Building=NewObject<UInstancedStaticMeshComponent>(this);
        AddInstanceComponent(Building);
        Building->SetupAttachment(HullMesh);
        Building->SetMobility(EComponentMobility::Movable);
        Building->SetStaticMesh(Group.Mesh);
        if (Group.Mesh->GetFName()==TEXT("SM_JanekAllianceMark"))
        {
            if (Mark==EMark::Civilian) { Building->DestroyComponent(); continue; }
            if (Seal) Building->SetMaterial(0,Seal);
            // Printed insignia sit on a solid backing that already occludes light.
            Building->SetCastShadow(false);
            Building->SetAffectDistanceFieldLighting(false);
        }
        if (Generator && Group.Mesh->GetFName()==TEXT("SM_JanekGenerator"))
            Building->SetMaterial(0,Generator);
        // These panels are rigid even when the station reference frame moves.
        // Transform changes still invalidate cached virtual shadow pages.
        const FName Panel=Group.Mesh->GetFName();
        if (Panel==TEXT("SM_Roof_A_4x4m") || Panel==TEXT("SM_Floor_A_4x4m") || Panel==TEXT("SM_Wall_A_4x4m") ||
            Panel==TEXT("SM_OrionServiceRack") || Panel==TEXT("SM_OrionRotorStand") ||
            Panel==TEXT("SM_OrionFabricationCabinet") || Panel==TEXT("SM_OrionFlightMaintenanceBench"))
        {
            Building->SetEvaluateWorldPositionOffset(false);
            Building->ShadowCacheInvalidationBehavior=EShadowCacheInvalidationBehavior::Rigid;
        }
        Building->SetRelativeLocation(ApronOrigin);
        Building->SetRelativeScale3D(FVector(MeshToSite));
        Building->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Building->SetCanEverAffectNavigation(false);
        Building->ComponentTags.Add(TEXT("JanekAirbaseBuildings"));
        Building->AddInstances(Group.Instances, false, false, false);
        Building->RegisterComponent();
        if (Panel==TEXT("SM_Floor_A_4x4m") && Group.Instances.ContainsByPredicate([](const FTransform& T)
            { return T.GetLocation().Equals(FVector(-29600,-25600,-52),.1); }))
        {
            // Continuous slab through the open east entrance. Only pedestrians
            // use this surface. Flight, taxi and tug clearance stay unchanged.
            auto* Slab=NewObject<UBoxComponent>(this);
            AddInstanceComponent(Slab);
            Slab->SetupAttachment(Building);
            Slab->SetRelativeLocation(FVector(-22800,-21200,-25));
            Slab->SetBoxExtent(FVector(7200,4800,25));
            Slab->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Slab->SetCollisionResponseToAllChannels(ECR_Ignore);
            Slab->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
            Slab->SetGenerateOverlapEvents(false);
            Slab->SetCanEverAffectNavigation(false);
            Slab->ComponentTags.Add(TEXT("JanekHangarFloor"));
            Slab->RegisterComponent();
        }
        if (Panel==TEXT("SM_GrandTower1") && Group.Instances.Num() && GetNetMode()!=NM_DedicatedServer)
        {
            const FBox Roof=Group.Mesh->GetBoundingBox().TransformBy(Group.Instances[0]);
            auto* Rotor=NewObject<USceneComponent>(this);
            AddInstanceComponent(Rotor);
            Rotor->SetupAttachment(Building);
            Rotor->SetRelativeLocation(FVector(Roof.GetCenter().X,Roof.GetCenter().Y,Roof.Max.Z+55.));
            Rotor->ComponentTags.Add(TEXT("AirfieldBeacon"));
            Rotor->RegisterComponent();
            auto* Lens=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
            auto* Glow=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Materials/M_NavlightEmissive.M_NavlightEmissive"));
            for (int32 K=0;K<2;++K)
            {
                const FLinearColor Colour=K ? FLinearColor(.055f,1.f,.24f) : FLinearColor::White;
                auto* Beam=NewObject<USpotLightComponent>(this);
                AddInstanceComponent(Beam);
                Beam->SetupAttachment(Rotor);
                Beam->SetRelativeRotation(FRotator(-4.,180.*K,0.));
                Beam->SetCastShadows(false);
                Beam->SetUseInverseSquaredFalloff(false);
                Beam->SetIntensity(4.f);
                Beam->SetLightColor(Colour);
                Beam->SetInnerConeAngle(3.f);
                Beam->SetOuterConeAngle(8.f);
                Beam->SetAttenuationRadius(155.f*GetPresentationUnitsPerMeter());
                Beam->MaxDrawDistance=750.f*GetPresentationUnitsPerMeter();
                Beam->RegisterComponent();
                if (Lens && Glow)
                {
                    auto* Bulb=NewObject<UStaticMeshComponent>(this);
                    AddInstanceComponent(Bulb);
                    Bulb->SetupAttachment(Beam);
                    Bulb->SetStaticMesh(Lens);
                    Bulb->SetRelativeLocation(FVector(27.,0.,0.));
                    Bulb->SetRelativeScale3D(FVector(.23,.55,.48));
                    Bulb->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Bulb->SetCastShadow(false);
                    Bulb->SetAffectDistanceFieldLighting(false);
                    if (auto* MID=Bulb->CreateDynamicMaterialInstance(0,Glow))
                    {
                        MID->SetVectorParameterValue(TEXT("GlowColor"),Colour);
                        MID->SetScalarParameterValue(TEXT("GlowIntensity"),10.f);
                    }
                    Bulb->RegisterComponent();
                }
            }
            FTimerHandle Timer;
            GetWorldTimerManager().SetTimer(Timer,FTimerDelegate::CreateWeakLambda(Rotor,[Rotor]()
            {
                const double Yaw=FMath::Fmod(double(Rotor->GetWorld()->GetTimeSeconds()),4.)*90.;
                Rotor->SetRelativeRotation(FRotator(0.,Yaw,0.));
            }),.05f,true);
        }
        // The roof modules already describe the covered footprint. Leave gaps
        // over the apron uncovered, even inside a building group's bounds.
        if (Group.Mesh->GetName()==TEXT("SM_Roof_A_4x4m"))
        {
            // Layout offsets use donor centimetres. Light radii use world units.
            if (GetNetMode()!=NM_DedicatedServer)
            {
                if (GetWorld()->IsGameWorld())
                {
                    ApronFrame=Building;
                    // Build the three retarget graphs once while loading this site.
                    // The timer only changes visibility and pose evaluation.
                    RefreshGroundCrew();
                    GetWorld()->GetTimerManager().SetTimer(GroundCrewTimer,this,
                        &AJanekStationShipActor::RefreshGroundCrew,.5f,true);
                }
                const float Units=GetPresentationUnitsPerMeter();
                auto Downlight=[&](FVector LightPosition,float Radius)
                {
                    auto* Light=NewObject<USpotLightComponent>(this);
                    AddInstanceComponent(Light);
                    Light->SetupAttachment(Building);
                    Light->SetMobility(EComponentMobility::Movable);
                    Light->SetRelativeLocationAndRotation(LightPosition*100.,FRotator(-90.,0.,0.));
                    Light->SetUseInverseSquaredFalloff(false);
                    Light->SetAttenuationRadius(Radius*Units);
                    Light->SetLightFalloffExponent(2.f);
                    Light->SetInnerConeAngle(45.f);
                    Light->SetOuterConeAngle(72.f);
                    Light->SetLightColor(FLinearColor(.89f,.95f,1.f));
                    Light->SetIntensity(3.f);
                    Light->SetIndirectLightingIntensity(.35f);
                    Light->SetCastShadows(false);
                    Light->SetAffectTranslucentLighting(false);
                    Light->SetVolumetricScatteringIntensity(0.f);
                    // Keep the open shelter visible across the apron. Cull small room lights sooner.
                    Light->MaxDrawDistance=FMath::Clamp(Radius*2.5f,32.f,95.f)*Units;
                    Light->MaxDistanceFadeRange=FMath::Min(20.f*Units,Light->MaxDrawDistance*.25f);
                    Light->ComponentTags.Add(TEXT("JanekWorkLight"));
                    Light->RegisterComponent();
                };
                for (int X=-274; X<-204; X+=20)
                    for (int Y : {-154,-134})
                        Downlight(FVector(X,Y,11.5),22.f);
                for (int X : {-201,-196,-191})
                    for (int Y : {-161,-155})
                        Downlight(FVector(X,Y,3.6),6.f);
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
                // All three adjoining roofs are contiguous within their own footprint.
                auto AddCover=[&](FName Name,FVector Centre,FVector Extent)
                {
                    auto& Area=Rooms.AddDefaulted_GetRef();
                    Area.Name=Name;
                    Area.bShelter=true;
                    Area.Centre=Centre;
                    Area.Extent=Extent;
                };
                AddCover(TEXT("JanekRepairs"),{-244.,-144.,6.},{40.,20.,6.});
                AddCover(TEXT("JanekReadyRoom"),{-196.,-158.,2.},{8.,6.,2.});
                AddCover(TEXT("JanekLargeAircraftShelter"),{-236.,-212.,12.},{64.,48.,12.});
                for (const FTransform& Tile:Group.Instances)
                {
                    const FVector Top=Tile.GetLocation()/100.;
                    if (Top.Z<=0. || Top.X < -170.) continue;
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

    if (ApronFrame.IsValid())
        for (const auto& Group:Groups)
            if (Group.Mesh->GetFName()==TEXT("SM_Wall_A_4x4m"))
            {
                InstallShutters(*ApronFrame.Get(),*Group.Mesh);
                break;
            }
    InstallAirfieldFence(*this,*HullMesh,*BoundaryMesh,SiteBounds,100.*MeshToSite,Site);
    bGroundAirbaseInstalled = true;
    UE_LOG(LogTemp, Display, TEXT("[JanekAirbase] Proxima III airfield buildings and extended apron installed"));
    return true;
}

void AJanekStationShipActor::RefreshGroundCrew()
{
    auto* Frame=ApronFrame.Get();
    const auto* PC=GetWorld()->GetFirstPlayerController();
    const auto* Camera=PC ? PC->PlayerCameraManager.Get() : nullptr;
    FVector Eye=Camera ? Camera->GetCameraLocation() : FVector::ZeroVector;
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
    if (const auto* Weather=GetWorld()->GetSubsystem<UWeatherController>(); Weather && Weather->ProbeEye.IsSet())
        Eye=Weather->ProbeEye.GetValue();
#endif
    const FVector Local=Frame ? Frame->GetComponentTransform().InverseTransformPosition(Eye)/100. : FVector::ZeroVector;
    static const FVector Posts[]={{-167.,-166.,.005},{-167.,-258.,.005},{-207.,-160.,.005}};
    if (!Frame) return;
    for (int32 Index=0; Index<UE_ARRAY_COUNT(Posts); ++Index)
    {
        auto& Driver=Directors[Index];
        const FVector Spot=Posts[Index];
        if (!bGroundAirbaseInstalled)
        {
            const TCHAR* Name=Index==1 ? TEXT("Isaiah") : TEXT("Omari");
            auto* Standby=LoadObject<UAnimSequence>(nullptr,
                TEXT("/Game/Aircraft_Marshalling_Animation/Animations/AS_MarshallAircraft_StandBy_Loop"));
            if (!Standby) continue;
            const FVector Approach=Index==2 ? FVector(-224.,-171.,0.) : FVector(-200.,-212.,0.);
            const FTransform Pose(FRotator(0.,(Approach-Spot).Rotation().Yaw,0.),Spot*100.);
            Driver=OrionDutyCrew::Staff(*Frame,Pose,Name,
                TEXT("Aircraft_Marshalling_Animation"),OrionDeckRoles::EJob::Director);
            if (Driver.IsValid())
            {
                Driver->PlayAnimation(Standby,true);
                for (auto* Part:TInlineComponentArray<USkeletalMeshComponent*>(Driver->GetOwner()))
                    if (Part->IsComponentTickEnabled()) Part->ComponentTags.AddUnique(TEXT("JanekPose"));
            }
        }
        if (!Driver.IsValid()) continue;
        auto* Person=Driver->GetOwner();
        const double DistanceSq=FVector::DistSquared(Local,Spot);
        const bool Near=Camera && !IsHidden() && DistanceSq<=FMath::Square(Person->IsHidden() ? 42. : 50.);
        if (Person->IsHidden()==Near) Person->SetActorHiddenInGame(!Near);
        // The hidden driver cannot use its own render time. Check the visible wardrobe instead.
        if (!Near && Person->ActorHasTag(TEXT("JanekDormant"))) continue;
        if (Near) Person->Tags.Remove(TEXT("JanekDormant"));
        else Person->Tags.AddUnique(TEXT("JanekDormant"));
        const auto Parts=TInlineComponentArray<USkeletalMeshComponent*>(Person);
        const double Now=GetWorld()->GetTimeSeconds();
        bool Visible=Near && DistanceSq<FMath::Square(12.);
        for (const auto* Part:Parts)
            if (Near && Part!=Driver.Get() && Part->IsVisible() && Now-Part->GetLastRenderTimeOnScreen()<.8)
                Visible=true;
        for (auto* Part:Parts)
            if (Part->IsComponentTickEnabled()!=Visible && Part->ComponentHasTag(TEXT("JanekPose")))
                Part->SetComponentTickEnabled(Visible);
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
            if (Near && FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")))
            {
                auto* Node=Driver->GetSingleNodeInstance();
                auto* Body=FindObjectFast<USkeletalMeshComponent>(Driver->GetOwner(),TEXT("Body"));
                if (Body && Node && Node->GetCurrentAsset())
                    UE_LOG(LogTemp,Display,TEXT("JanekDirector post=%d active=%d clip=%s time=%.3f hand=%s"),
                        Index,Visible,*Node->GetCurrentAsset()->GetName(),Node->GetCurrentTime(),
                        *Body->GetSocketTransform(TEXT("hand_r"),RTS_Component).GetLocation().ToString());
            }
#endif
    }
}

void AJanekStationShipActor::EndPlay(const EEndPlayReason::Type Reason)
{
    FinishDeparture();
    GetWorld()->GetTimerManager().ClearTimer(ShutterTimer);
    GetWorld()->GetTimerManager().ClearTimer(GroundCrewTimer);
    for (auto& Driver:Directors)
        if (Driver.IsValid()) Driver->GetOwner()->Destroy();
    Super::EndPlay(Reason);
}

#include "JanekDeparture.inl"
