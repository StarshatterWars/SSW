#include "OrionOfficerQuarters.h"
#include "OrionCasinoCrew.h"
#include "OrionCinema.h"
#include "AfterglowStage.h"
#include "OrionDoorIdentificationPanel.h"

#include "Components/StaticMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/PointLightComponent.h"
#include "TimerManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/Canvas.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "StarshatterGameDataSubsystem.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"
#include "OrionBedActor.h"
#include "OrionCabinControl.h"
#include "OrionReadyRoomTerminal.h"

AOrionOfficerQuarters::AOrionOfficerQuarters()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Room")));
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> BedFrame(
        TEXT("/Game/Models/Orion/Quarters/SM_OrionQuartersBedFrame.SM_OrionQuartersBedFrame"));
    QuartersBedFrame = BedFrame.Object;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Stock(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Finish(TEXT("/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel.M_OrionCeilingPipe_BrushedSteel"));
    SeatMountStock = Stock.Object;
    SeatMountFinish = Finish.Object;
}

void AOrionOfficerQuarters::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    RebuildFurnishings();
}

namespace
{
    bool IsCabinToilet(FName Name)
    {
        return Name == TEXT("SM_BedroomToliet") || Name == TEXT("SM_BedroomToliet_LidUp") ||
            Name == TEXT("SM_OrionHeadToilet") || Name == TEXT("SM_OrionHeadToilet_LidUp");
    }
}

void AOrionOfficerQuarters::RebuildFurnishings()
{
    for (UStaticMeshComponent* Component : FurnishingComponents)
        if (IsValid(Component))
            Component->DestroyComponent();
    FurnishingComponents.Reset();

    // Batch like props within a room. Each batch has local bounds for occlusion.
    struct FPropBatch
    {
        const FOrionQuarterProp* First;
        TArray<FTransform> Transforms;
    };
    TArray<FPropBatch> Batches;
    const auto IsWatchGlass = [](FName Name)
    {
        return Name == TEXT("Fenris_Bridge_Prop_Monitor03_Screen_001") ||
               Name == TEXT("Fenris_Bridge_Prop_Monitor02_Screen_001");
    };
    TArray<FVector> MattressCenters;
    for (const FOrionQuarterProp& Prop : Furnishings)
        if (Prop.Mesh && Prop.Mesh->GetFName() == TEXT("SM_Mattress"))
            MattressCenters.Add(Prop.Transform.TransformPosition(Prop.Mesh->GetBounds().Origin));
    for (const FOrionQuarterProp& Prop : Furnishings)
    {
        if (!Prop.Mesh)
            continue;
        FPropBatch* Batch = nullptr;
        const FName MeshName = Prop.Mesh->GetFName();
        const bool bToilet = IsCabinToilet(MeshName);
        // The display material only has a standard static mesh permutation.
        // Leave the desk, housing and chairs in their usual instance batches.
        if (!bToilet && !IsWatchGlass(MeshName) && MeshName != TEXT("SM_OrionQuartersBedFrame")
            && MeshName != TEXT("SM_BedFrameV001") && GetWorld() && GetWorld()->IsGameWorld())
        {
            Batch = Batches.FindByPredicate([&Prop](const FPropBatch& Candidate)
            {
                return Candidate.First->Mesh == Prop.Mesh && Candidate.First->bCollision == Prop.bCollision &&
                    Candidate.First->Materials == Prop.Materials;
            });
        }
        if (!Batch)
            Batch = &Batches.Add_GetRef({&Prop, {}});
        FTransform Fit=AOrionBedActor::FitBedding(*Prop.Mesh, Prop.Transform, MattressCenters, false);
        if (MeshName==TEXT("SM_OrionGalleySink") && SeatMountStock && SeatMountFinish)
        {
            // The authored sink is a countertop unit. Its tap sets the top bound,
            // with the rim at 45/94 of that height. Leave toe room under the lip.
            const auto Bounds=Prop.Mesh->GetBounds().TransformBy(Fit);
            const double Base=Bounds.Origin.Z-Bounds.BoxExtent.Z;
            const double Lift=104.-Base-2.*Bounds.BoxExtent.Z*(45./94.);
            if (Lift>0.)
            {
                Fit.AddToTranslation(FVector(0.,0.,Lift));
                auto* Cabinet=NewObject<UStaticMeshComponent>(this);
                Cabinet->CreationMethod=EComponentCreationMethod::UserConstructionScript;
                Cabinet->SetupAttachment(GetRootComponent());
                Cabinet->SetMobility(EComponentMobility::Movable);
                Cabinet->SetStaticMesh(SeatMountStock);
                Cabinet->SetMaterial(0,SeatMountFinish);
                Cabinet->SetRelativeLocation(FVector(Bounds.Origin.X,Bounds.Origin.Y,Base+Lift*.5));
                Cabinet->SetRelativeScale3D(FVector(Bounds.BoxExtent.X*1.94,Bounds.BoxExtent.Y*1.68,Lift)/100.);
                Cabinet->SetCollisionProfileName(Prop.bCollision ? TEXT("BlockAllDynamic") : TEXT("NoCollision"));
                Cabinet->SetCullDistance(12000.f);
                Cabinet->RegisterComponent();
                FurnishingComponents.Add(Cabinet);
            }
        }
        Batch->Transforms.Add(Fit);
    }
    for (const FPropBatch& Batch : Batches)
    {
        const FOrionQuarterProp& Prop = *Batch.First;
        auto* Instances = Batch.Transforms.Num() > 1 ? NewObject<UInstancedStaticMeshComponent>(this) : nullptr;
        UStaticMeshComponent* Component = Instances ? Instances : NewObject<UStaticMeshComponent>(this);
        Component->CreationMethod = EComponentCreationMethod::UserConstructionScript;
        Component->SetupAttachment(GetRootComponent());
        Component->SetMobility(EComponentMobility::Movable);
        const bool bRefitBed = QuartersBedFrame && Prop.Mesh->GetFName() == TEXT("SM_BedFrameV001");
        Component->SetStaticMesh(bRefitBed ? QuartersBedFrame.Get() : Prop.Mesh.Get());
        if (!bRefitBed)
            for (int32 Index = 0; Index < Prop.Materials.Num(); ++Index)
                if (Prop.Materials[Index])
                    Component->SetMaterial(Index, Prop.Materials[Index]);
        const FName Name = Prop.Mesh->GetFName();
        if (Name == TEXT("SM_Sofa_LoveSeat_V008"))
        {
            // The donor uses a separate chrome frame. Tint the leather once per room batch.
            const int32 Leather = Component->GetMaterialIndex(TEXT("MM_Master_Material_Sofa_Inst"));
            if (Leather != INDEX_NONE)
                if (auto* Upholstery = Component->CreateDynamicMaterialInstance(Leather))
                    Upholstery->SetVectorParameterValue(TEXT("Color"), FLinearColor(.088f,.167f,.245f,1.f));
        }
        // The donor monitor glass expects a feed. Give unattended watch
        // stations an Alliance chart without a tick, scene capture or video.
        if (IsWatchGlass(Name) &&
            Prop.Materials.IsEmpty() && GetWorld() && GetWorld()->IsGameWorld() &&
            GetNetMode() != NM_DedicatedServer)
        {
            const TSoftObjectPtr<UMaterialInterface> Panel(FSoftObjectPath(TEXT(
                "/Game/Models/Orion/Quarters/M_OrionBedDisplay.M_OrionBedDisplay")));
            const TSoftObjectPtr<UTexture2D> Chart(FSoftObjectPath(Name == TEXT("Fenris_Bridge_Prop_Monitor03_Screen_001")
                ? TEXT("/Game/UI/Campaigns/03/Map.Map") : TEXT("/Game/UI/Campaigns/02/Map_Renser.Map_Renser")));
            UAssetManager::GetStreamableManager().RequestAsyncLoad(
                TArray<FSoftObjectPath>{Panel.ToSoftObjectPath(), Chart.ToSoftObjectPath()},
                FStreamableDelegate::CreateWeakLambda(Component, [Component, Panel, Chart]()
                {
                    if (!Panel.IsValid() || !Chart.IsValid()) return;
                    if (auto* MID = Component->CreateDynamicMaterialInstance(0, Panel.Get()))
                        MID->SetTextureParameterValue(TEXT("BedDisplay"), Chart.Get());
                }));
        }
        if (bRefitBed || Name == TEXT("SM_OrionQuartersBedFrame")
            || Name == TEXT("SM_Mattress") || Name == TEXT("SM_BedroomPillow"))
            Component->SetAffectDistanceFieldLighting(false);
        if (Name == TEXT("SM_Mattress") && MattressMaterial)
            Component->SetMaterial(0, MattressMaterial);
        if (Name == TEXT("SM_BedroomPillow") && PillowMaterial)
            Component->SetMaterial(0, PillowMaterial);
        Component->SetCollisionProfileName(Prop.bCollision ? TEXT("BlockAllDynamic") : TEXT("NoCollision"));
        if (Prop.bCollision)
            Component->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
        Component->SetCullDistance(12000.f);
        if (Instances)
        {
            Instances->SetCullDistances(0, 12000);
            Instances->AddInstances(Batch.Transforms, false, false, false);
        }
        else
        {
            Component->SetRelativeTransform(Batch.Transforms[0]);
        }
        Component->RegisterComponent();
        FurnishingComponents.Add(Component);
    }
    BuildSeatMounts();
}

// The seat meshes retain collision and interaction. Fabricate one nonblocking
// rail per table side and two floor runners per sofa in a single room batch.
void AOrionOfficerQuarters::BuildSeatMounts()
{
    if (!SeatMountStock || !SeatMountFinish || GetNetMode() == NM_DedicatedServer) return;
    TArray<FTransform> Parts;
    TArray<FVector> Seats;
    TArray<FBoxSphereBounds> Tables;
    auto Bar = [&](FVector Center, FVector Size, FQuat Rotation = FQuat::Identity)
    {
        Parts.Emplace(Rotation, Center, Size / 100.);
    };
    auto Foot = [&](FVector P, FQuat Rotation)
    {
        Bar(P + FVector(0,0,1), FVector(12,44,2), Rotation);
        for (double End : {-18.,18.})
            Bar(P + Rotation.RotateVector(FVector(0,End,2.8)), FVector(3,3,1.6), Rotation);
    };
    for (const auto& Prop : Furnishings)
    {
        if (!Prop.Mesh) continue;
        const FName Name = Prop.Mesh->GetFName();
        if (Name == TEXT("SM_OrionMessSeat"))
            Seats.Add(Prop.Transform.TransformPosition(Prop.Mesh->GetBounds().Origin));
        else if (Name == TEXT("SM_OrionMessTable") || Name == TEXT("SM_OrionEnlistedTable"))
            Tables.Add(Prop.Mesh->GetBounds().TransformBy(Prop.Transform));
        else if (Name == TEXT("SM_Sofa_LoveSeat_V008"))
        {
            const auto Bounds = Prop.Mesh->GetBounds();
            FVector Center = Prop.Transform.TransformPosition(Bounds.Origin);
            Center.Z = 0.;
            const auto Rotation = Prop.Transform.GetRotation();
            const double Span = Bounds.BoxExtent.X * FMath::Abs(Prop.Transform.GetScale3D().X) * .8;
            for (double X : {-Span,Span})
            {
                const FVector P = Center + Rotation.RotateVector(FVector(X,0,0));
                Foot(P, Rotation);
                Bar(P + FVector(0,0,6), FVector(8,30,8), Rotation);
            }
            Bar(Center + FVector(0,0,9), FVector(Span*2,6,5), Rotation);
        }
    }
    for (const auto& Table : Tables)
        for (double Side : {-86.,86.})
        {
            const double Y = Table.Origin.Y + Side;
            double First = BIG_NUMBER, Last = -BIG_NUMBER;
            for (const FVector& Seat : Seats)
            {
                if (FMath::Abs(Seat.X - Table.Origin.X) > Table.BoxExtent.X || FMath::Abs(Seat.Y - Y) > .5) continue;
                First = FMath::Min(First, Seat.X);
                Last = FMath::Max(Last, Seat.X);
                Foot(FVector(Seat.X,Y,0), FQuat::Identity);
                Bar(FVector(Seat.X,Y,19), FVector(7,7,34));
            }
            if (Last >= First)
                Bar(FVector((First+Last)*.5,Y,14), FVector(Last-First+10,8,7));
        }
    if (Parts.IsEmpty()) return;
    auto* Mounts = NewObject<UInstancedStaticMeshComponent>(this);
    Mounts->CreationMethod = EComponentCreationMethod::UserConstructionScript;
    Mounts->SetupAttachment(GetRootComponent());
    Mounts->ComponentTags.Add(TEXT("OrionSeatMounts"));
    Mounts->SetMobility(EComponentMobility::Movable);
    Mounts->SetStaticMesh(SeatMountStock);
    Mounts->SetMaterial(0, SeatMountFinish);
    Mounts->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mounts->SetCanEverAffectNavigation(false);
    Mounts->SetCastShadow(false);
    Mounts->SetAffectDistanceFieldLighting(false);
    Mounts->SetCullDistances(0, 2500);
    Mounts->AddInstances(Parts, false, false, false);
    Mounts->RegisterComponent();
    FurnishingComponents.Add(Mounts);
}

bool AOrionOfficerQuarters::HasPlacedFurnishings() const
{
    int32 Count = 0;
    for (const UStaticMeshComponent* Part : FurnishingComponents)
    {
        if (!IsValid(Part) || !Part->IsRegistered() || !Part->GetStaticMesh()
            || !Part->GetStaticMesh()->HasValidRenderData())
            return false;
        const auto* Instances = Cast<UInstancedStaticMeshComponent>(Part);
        if (Part->ComponentHasTag(TEXT("OrionSeatMounts"))) continue;
        Count += Instances ? Instances->GetInstanceCount() : 1;
    }
    return Count == Furnishings.Num();
}

void AOrionOfficerQuarters::BeginPlay()
{
    Super::BeginPlay();
    if (Furnishings.ContainsByPredicate([](const FOrionQuarterProp& P)
        { return P.Mesh && P.Mesh->GetFName()==TEXT("SM_OrionCinemaFrame"); }))
    {
        auto* Cinema=NewObject<UOrionCinema>(this);
        AddInstanceComponent(Cinema);
        Cinema->RegisterComponent();
    }
    const auto* RingTable=Furnishings.FindByPredicate([](const FOrionQuarterProp& P)
        { return P.Mesh && P.Mesh->GetFName()==TEXT("SM_GameTable"); });
    if (GetNetMode()==NM_Standalone && RingTable)
    {
        auto* Crew=NewObject<UOrionCasinoCrew>(this);
        Crew->BankSide=RingTable->Transform.TransformPosition(RingTable->Mesh->GetBounds().Origin).Y<0?-1.:1.;
        AddInstanceComponent(Crew);
        Crew->RegisterComponent();
    }
    const FOrionQuarterProp* Stage = Furnishings.FindByPredicate([](const FOrionQuarterProp& Prop)
    {
        return Prop.Mesh && Prop.Mesh->GetFName() == TEXT("SM_OrionCommonRoomStage");
    });
    if (Stage)
    {
        const FBoxSphereBounds StageBounds = Stage->Mesh->GetBounds().TransformBy(Stage->Transform);
        const FVector StageTop = StageBounds.Origin + FVector(0., 0., StageBounds.BoxExtent.Z);
        if (GetNetMode() != NM_DedicatedServer && GetClass()->GetFName() == TEXT("BP_OrionMainOfficersClub_C"))
        {
            auto* Show = NewObject<UAfterglowStage>(this);
            AddInstanceComponent(Show);
            Show->RegisterComponent();
            Show->SetStage(StageTop);
        }
        else if (GetNetMode() != NM_DedicatedServer)
        for (const double Side : {-1., 1.})
        {
            USpotLightComponent* Spot = NewObject<USpotLightComponent>(this);
            AddInstanceComponent(Spot);
            Spot->SetupAttachment(GetRootComponent());
            Spot->SetMobility(EComponentMobility::Movable);
            const FVector Mount = StageTop + FVector(Side * 95., -125., 235.);
            Spot->SetRelativeLocation(Mount);
            Spot->SetRelativeRotation((StageTop - Mount).Rotation());
            Spot->SetIntensity(850.f);
            Spot->SetAttenuationRadius(430.f);
            Spot->SetInnerConeAngle(13.f);
            Spot->SetOuterConeAngle(24.f);
            Spot->SetCastShadows(false);
            Spot->RegisterComponent();
            const FTimerDelegate Animate = FTimerDelegate::CreateWeakLambda(Spot, [Spot, Mount, StageTop, Side]()
            {
                const double Phase = Spot->GetWorld()->GetTimeSeconds() * .65 + Side;
                const FVector Target = StageTop + FVector(70. * FMath::Sin(Phase), 22. * FMath::Cos(Phase), 60.);
                Spot->SetRelativeRotation((Target - Mount).Rotation());
                const FLinearColor Blue(.12f, .42f, 1.f);
                const FLinearColor Violet(.67f, .15f, 1.f);
                const FLinearColor Amber(1.f, .48f, .12f);
                const FLinearColor Cool = FMath::Lerp(Blue, Violet, static_cast<float>((FMath::Sin(Phase) + 1.) * .5));
                Spot->SetLightColor(FMath::Lerp(Cool, Amber, static_cast<float>((FMath::Cos(Phase * .5) + 1.) * .5)));
            });
            Animate.Execute();
            FTimerHandle Timer;
            GetWorldTimerManager().SetTimer(Timer, Animate, .05f, true);
        }
    }
    for (const FOrionCabinetDoorPlacement& Placement : InteriorDoors)
    {
        const FTransform WorldHinge = Placement.Hinge * GetActorTransform();
        auto* Door = GetWorld()->SpawnActorDeferred<AOrionCabinetDoorActor>(
            AOrionCabinetDoorActor::StaticClass(), WorldHinge, GetOwner(), nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Door)
            continue;
        Door->Configure(Placement);
        Door->FinishSpawning(WorldHinge);
        Door->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
        Doors.Add(Door);
    }

    const auto SpawnPose = [this](UClass* Class, const FTransform& Anchor)
    {
        if (Class == AChairActor::StaticClass() && DutySeats.ContainsByPredicate([&](const FVector& Seat)
            { return FVector::DistSquared2D(Anchor.GetLocation(),Seat) < FMath::Square(40.); })) return;
        FActorSpawnParameters Params;
        Params.Owner = this;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        if (auto* Pose = GetWorld()->SpawnActor<AOrionPoseAnchorActor>(
                Class, Anchor * GetActorTransform(), Params))
        {
            Pose->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
            PoseAnchors.Add(Pose);
            if (AOrionBedActor* Bed = Cast<AOrionBedActor>(Pose))
            {
                UStaticMeshComponent* NearestFrame = nullptr;
                double Closest = FMath::Square(180.0);
                for (UStaticMeshComponent* Component : FurnishingComponents)
                {
                    if (!Component->GetStaticMesh()
                        || Component->GetStaticMesh()->GetFName() != TEXT("SM_OrionQuartersBedFrame"))
                        continue;
                    const double Distance = FVector::DistSquared2D(Component->Bounds.Origin, Bed->GetActorLocation());
                    if (Distance < Closest)
                    {
                        NearestFrame = Component;
                        Closest = Distance;
                    }
                }
                if (NearestFrame)
                    Bed->ConfigureDisplays(*NearestFrame);
            }
        }
    };
    if (!Furnishings.IsEmpty())
    {
        for (const FTransform& Anchor : SeatAnchors)
            SpawnPose(AChairActor::StaticClass(), Anchor);
    }
    const FOrionQuarterProp* CabinMattress = Furnishings.FindByPredicate([](const FOrionQuarterProp& Prop)
    {
        return Prop.Mesh && Prop.Mesh->GetName().Contains(TEXT("Mattress"));
    });
    for (const FOrionQuarterProp& Prop : Furnishings)
    {
        if (CabinMattress && Prop.Mesh && Prop.Mesh->GetName().Contains(TEXT("BedFrame")))
            continue;
        const FName Action = AOrionPoseAnchorActor::GetFurniturePose(Prop.Mesh);
        if (Action.IsNone())
            continue;
        const FTransform Anchor = AOrionPoseAnchorActor::GetFurniturePoseAnchor(Prop.Mesh, Prop.Transform, 0.f);
        const bool bChair = Action == TEXT("Sit");
        if (bChair && SeatAnchors.ContainsByPredicate([&Anchor](const FTransform& Explicit)
            { return FVector::DistSquared2D(Explicit.GetLocation(), Anchor.GetLocation()) < FMath::Square(50.f); }))
            continue;
        SpawnPose(bChair ? AChairActor::StaticClass() : AOrionBedActor::StaticClass(), Anchor);
    }

    for (const FOrionQuarterProp& Prop : Furnishings)
    {
        if (!Prop.Mesh)
            continue;
        const FName MeshName = Prop.Mesh->GetFName();
        EOrionCabinControl Fixture = EOrionCabinControl::Toilet;
        if (MeshName == TEXT("SM_BathShowerSink") || MeshName == TEXT("SM_OrionHeadVanity"))
            Fixture = EOrionCabinControl::Sink;
        else if (MeshName == TEXT("SM_ShowerHeadFaucet") || MeshName == TEXT("SM_OrionHeadShowerFixture"))
            Fixture = EOrionCabinControl::Shower;
        else if (!IsCabinToilet(MeshName))
            continue;

        FVector Center = Prop.Transform.TransformPosition(Prop.Mesh->GetBounds().Origin);
        if (Fixture == EOrionCabinControl::Shower)
            Center.Z = 130;
        else
            Center.Z += Fixture == EOrionCabinControl::Sink ? 40 : 18;
        FActorSpawnParameters Params;
        Params.Owner = this;
        if (auto* Control = GetWorld()->SpawnActor<AOrionCabinControl>(
            AOrionCabinControl::StaticClass(), GetActorTransform().TransformPosition(Center), GetActorRotation(), Params))
        {
            Control->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
            Control->Configure(Fixture);
            if (Fixture == EOrionCabinControl::Toilet)
            {
                const auto* Component = FurnishingComponents.FindByPredicate([&Prop](const UStaticMeshComponent* Part)
                {
                    return Part->GetStaticMesh() == Prop.Mesh && Part->GetRelativeTransform().Equals(Prop.Transform);
                });
                if (Component)
                    Control->ConfigureToilet(**Component);
            }
            HeadFixtures.Add(Control);
        }
    }

    TArray<UStaticMeshComponent*> Fixtures;
    for (UStaticMeshComponent* Part : FurnishingComponents)
        if (Part->GetMaterialIndex(TEXT("Indicator")) != INDEX_NONE)
            Fixtures.Add(Part);
    const bool bOfficerCabin = GetClass()->GetName().Contains(TEXT("OfficerQuarters")) && CabinMattress;
    if (!Fixtures.IsEmpty() || bOfficerCabin)
    {
        FActorSpawnParameters Params;
        Params.Owner = this;
        if (auto* Switch = GetWorld()->SpawnActor<AOrionCabinControl>(AOrionCabinControl::StaticClass(),
            GetActorTransform().TransformPosition(FVector(-125, 20, 139)), GetActorRotation(), Params))
        {
            Switch->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
            TArray<TObjectPtr<UPointLightComponent>> FixtureLights;
            for (const FOrionQuarterProp& Prop : Furnishings)
            {
                if (!Prop.Mesh || Prop.Mesh->GetMaterialIndex(TEXT("Indicator")) == INDEX_NONE)
                    continue;
                const FBox Bounds = Prop.Mesh->GetBoundingBox().TransformBy(Prop.Transform);
                if (Bounds.GetCenter().Z < 250.0 || Bounds.GetSize().Z > 45.0)
                    continue;

                // Emit below the visible diffuser so the ceiling does not show a separate hotspot.
                auto* Light = NewObject<USpotLightComponent>(this);
                AddInstanceComponent(Light);
                Light->SetupAttachment(GetRootComponent());
                Light->SetMobility(EComponentMobility::Movable);
                const FVector Center = Bounds.GetCenter();
                Light->SetRelativeLocation(FVector(Center.X, Center.Y, Bounds.Min.Z - 2.0));
                Light->SetRelativeRotation(FRotator(-90.0, 0.0, 0.0));
                Light->SetIntensityUnits(ELightUnits::Candelas);
                Light->SetIntensity(320.f);
                Light->SetAttenuationRadius(750.f);
                Light->SetInnerConeAngle(49.f);
                Light->SetOuterConeAngle(80.f);
                Light->SetCastShadows(false);
                Light->RegisterComponent();
                FixtureLights.Add(Light);
            }
            if (!FixtureLights.IsEmpty())
            {
                for (UPointLightComponent* Light : CabinPointLights)
                {
                    if (IsValid(Light) && Light->GetVisibleFlag())
                    {
                        SuppressedCabinLights.Add(Light);
                        Light->SetVisibility(false);
                    }
                }
            }
            auto RoomLights = FixtureLights.IsEmpty() ? CabinPointLights : FixtureLights;
            if (bOfficerCabin)
            {
                // Low-output diffuse fill keeps the cabin readable between the ceiling fixtures.
                auto* Fill = NewObject<UPointLightComponent>(this);
                AddInstanceComponent(Fill);
                Fill->SetupAttachment(GetRootComponent());
                Fill->SetMobility(EComponentMobility::Movable);
                const FVector Bunk = CabinMattress->Transform.TransformPosition(CabinMattress->Mesh->GetBounds().Origin);
                const FVector Aisle = (FVector(0, 420, Bunk.Z) - Bunk).GetSafeNormal2D();
                Fill->SetRelativeLocation(Bunk + Aisle * 125.0 + FVector(0, 0, 100.0));
                Fill->SetIntensityUnits(ELightUnits::Candelas);
                Fill->SetIntensity(RoomLights.IsEmpty() ? 135.f : 75.f);
                Fill->SetAttenuationRadius(320.f);
                Fill->SetSourceRadius(42.f);
                Fill->SetSpecularScale(.15f);
                Fill->SetCastShadows(false);
                Fill->RegisterComponent();
                RoomLights.Add(Fill);
            }
            Switch->ConfigureLights(Fixtures, RoomLights);
            HeadFixtures.Add(Switch);
        }
    }

    // The partition is 46 cm behind the serving counter. Keep the hatch and staff door clear.
    if (GetNetMode() != NM_DedicatedServer && Furnishings.ContainsByPredicate([](const FOrionQuarterProp& Prop)
        { return Prop.Mesh && Prop.Mesh->GetFName() == TEXT("SM_OrionGalleyRange"); }))
    {
        const auto* Counter = Furnishings.FindByPredicate([](const FOrionQuarterProp& Prop)
            { return Prop.Mesh && Prop.Mesh->GetFName() == TEXT("SM_OrionMessServingLine"); });
        if (Counter)
        {
            const FVector Center = Counter->Mesh->GetBounds().TransformBy(Counter->Transform).Origin;
            const bool bCompact = Center.Y < 630.;
            const double Width = bCompact ? 192. : 304.;
            const FTransform Mount(FRotator(0., 90., 0.),
                FVector(bCompact ? -289. : -450., Center.Y + 37., bCompact ? 230. : 198.),
                FVector(Width / (AOrionReadyRoomTerminal::DisplayWidth * .21)));
            const FTransform WorldMount = Mount * GetActorTransform();
            auto* Feed = GetWorld()->SpawnActorDeferred<AOrionReadyRoomTerminal>(
                AOrionReadyRoomTerminal::StaticClass(), WorldMount, GetOwner(), nullptr,
                ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (Feed)
            {
                Feed->Screen = EOrionReadyRoomScreen::Footage;
                Feed->bDisplayOnly = true;
                Feed->DisplayRange = bCompact ? 1340.f : 1750.f;
                Feed->FinishSpawning(WorldMount);
                Feed->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
                Displays.Add(Feed);
            }
        }
    }

    for (int32 Index = 0; bHasMonitor && Index < (bJunior ? 2 : 1); ++Index)
    {
        FTransform Mount = MapConsole;
        if (bJunior)
            Mount.AddToTranslation(MapConsole.GetRotation().RotateVector(FVector(0, Index == 0 ? -46 : 46, 0)));
        const FTransform WorldMount = Mount * GetActorTransform();
        auto* Display = GetWorld()->SpawnActorDeferred<AOrionReadyRoomTerminal>(
            AOrionReadyRoomTerminal::StaticClass(), WorldMount, GetOwner(), nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Display)
            continue;
        Display->Screen = Index == 0 ? EOrionReadyRoomScreen::System : EOrionReadyRoomScreen::Region;
        Display->bDisplayOnly = false;
        Display->bCabinLibrary = true;
        Display->FinishSpawning(WorldMount);
        Display->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
        Displays.Add(Display);
    }
}

namespace
{
constexpr uint32 GrandOrderFlag = 1u << 15;

void DrawAwardLabel(UCanvas& Canvas, const TCHAR* Label, const FVector2D Position)
{
    Canvas.K2_DrawText(GEngine->GetLargeFont(), Label, Position, FVector2D(1.5, 1.5),
        FLinearColor(.73f, .83f, .90f), 0.f, FLinearColor::Transparent, FVector2D::ZeroVector, true);
}

void DrawMedal(UCanvas& Canvas, const UStarshatterGameDataSubsystem& Data, uint32 Flag,
    FVector2D Position, FVector2D Size)
{
    FMedalInfo Medal;
    if (!Data.GetMedalInfoByFlag(Flag, Medal))
        return;
    UTexture2D* Image = Medal.LargeImage.LoadSynchronous();
    if (!Image)
        Image = Medal.SmallImage.LoadSynchronous();
    if (!Image)
        return;
    const double Ratio = static_cast<double>(Image->GetSizeX()) / FMath::Max(1, Image->GetSizeY());
    const FVector2D Fit(FMath::Min(Size.X, Size.Y * Ratio), FMath::Min(Size.Y, Size.X / Ratio));
    Canvas.K2_DrawTexture(Image, Position + (Size - Fit) * .5, Fit, FVector2D::ZeroVector,
        FVector2D::UnitVector, FLinearColor::White, BLEND_Translucent);
}
}

void AOrionOfficerQuarters::ShowPlayerAwards(uint32 Mask)
{
    if (GetNetMode() == NM_DedicatedServer)
        return;

    if (!AwardsDisplay)
    {
        static const TSoftObjectPtr<UStaticMesh> Housing(FSoftObjectPath(TEXT(
            "/Game/Models/Orion/Quarters/SM_OrionBerthAwardsCase.SM_OrionBerthAwardsCase")));
        static const TSoftObjectPtr<UMaterialInterface> ScreenMaterial(FSoftObjectPath(TEXT(
            "/Game/Models/Orion/Quarters/M_OrionBedDisplay.M_OrionBedDisplay")));
        static const TSoftObjectPtr<UStaticMesh> ScreenMesh(FSoftObjectPath(TEXT("/Engine/BasicShapes/Plane.Plane")));
        UStaticMesh* Frame = Housing.LoadSynchronous();
        UStaticMesh* Plane = ScreenMesh.LoadSynchronous();
        UMaterialInterface* Screen = ScreenMaterial.LoadSynchronous();
        if (!Frame || !Plane || !Screen)
            return;

        const auto MountDisplay = [this, Frame, Plane, Screen](const FTransform& Mount, int32 Width, int32 Height)
        {
            auto* Case = NewObject<UStaticMeshComponent>(this);
            Case->SetupAttachment(GetRootComponent());
            Case->SetRelativeTransform(Mount);
            Case->SetStaticMesh(Frame);
            Case->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Case->RegisterComponent();
            AwardsFixtures.Add(Case);

            auto* Panel = NewObject<UStaticMeshComponent>(this);
            Panel->SetupAttachment(Case);
            Panel->SetRelativeLocation(FVector(4.5, 0, 0));
            Panel->SetRelativeRotation(FRotationMatrix::MakeFromXY(FVector::RightVector, FVector::UpVector).Rotator());
            Panel->SetRelativeScale3D(FVector(.59, .38, 1));
            Panel->SetStaticMesh(Plane);
            Panel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Panel->RegisterComponent();
            AwardsFixtures.Add(Panel);
            auto* Target = UCanvasRenderTarget2D::CreateCanvasRenderTarget2D(this,
                UCanvasRenderTarget2D::StaticClass(), Width, Height);
            if (Target)
                Panel->CreateDynamicMaterialInstance(0, Screen)->SetTextureParameterValue(TEXT("BedDisplay"), Target);
            return Target;
        };

        AwardsDisplay = MountDisplay(AwardsCaseMount, 900, 576);
        FTransform PlaqueMount = AwardsCaseMount;
        PlaqueMount.AddToTranslation(AwardsCaseMount.GetRotation().RotateVector(FVector(0, 52, 0)));
        PlaqueMount.SetScale3D(FVector(1, .48, .7));
        GrandOrderDisplay = MountDisplay(PlaqueMount, 384, 384);
        if (AwardsDisplay)
            AwardsDisplay->OnCanvasRenderTargetUpdate.AddDynamic(this, &AOrionOfficerQuarters::DrawAwardsCase);
        if (GrandOrderDisplay)
            GrandOrderDisplay->OnCanvasRenderTargetUpdate.AddDynamic(this, &AOrionOfficerQuarters::DrawGrandOrder);
    }
    else if (Mask == DisplayedAwards)
        return;

    DisplayedAwards = Mask;
    if (AwardsDisplay)
        AwardsDisplay->UpdateResource();
    if (GrandOrderDisplay)
        GrandOrderDisplay->UpdateResource();
}

void AOrionOfficerQuarters::HidePlayerAwards()
{
    for (UStaticMeshComponent* Part : AwardsFixtures)
        if (IsValid(Part))
            Part->DestroyComponent();
    AwardsFixtures.Reset();
    AwardsDisplay = nullptr;
    GrandOrderDisplay = nullptr;
}

void AOrionOfficerQuarters::DrawAwardsCase(UCanvas* Canvas, int32, int32)
{
    const UGameInstance* Game = GetGameInstance();
    const auto* Data = Game ? Game->GetSubsystem<UStarshatterGameDataSubsystem>() : nullptr;
    if (!Data || !GEngine)
        return;
    DrawAwardLabel(*Canvas, TEXT("SERVICE AWARDS"), FVector2D(450, 20));
    for (int32 Slot = 0; Slot < 15; ++Slot)
    {
        const uint32 Flag = 1u << Slot;
        if (DisplayedAwards & Flag)
            DrawMedal(*Canvas, *Data, Flag, FVector2D(31 + 174 * (Slot % 5), 65 + 164 * (Slot / 5)), FVector2D(140, 145));
    }
}

void AOrionOfficerQuarters::DrawGrandOrder(UCanvas* Canvas, int32, int32)
{
    const UGameInstance* Game = GetGameInstance();
    const auto* Data = Game ? Game->GetSubsystem<UStarshatterGameDataSubsystem>() : nullptr;
    if (!Data || !GEngine)
        return;
    DrawAwardLabel(*Canvas, TEXT("GRAND ORDER"), FVector2D(192, 20));
    if (DisplayedAwards & GrandOrderFlag)
        DrawMedal(*Canvas, *Data, GrandOrderFlag, FVector2D(52, 65), FVector2D(280, 292));
}

void AOrionOfficerQuarters::RefreshDisplays(Ship* Pilot)
{
    for (AOrionReadyRoomTerminal* Display : Displays)
        if (IsValid(Display))
            Display->UpdateLiveDisplay(Pilot);
}

void AOrionOfficerQuarters::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(BandTimer);
    BandAssets.Reset();
    StopClubBand();
    for (AOrionReadyRoomTerminal* Display : Displays)
        if (IsValid(Display))
            Display->Destroy();
    for (AOrionCabinetDoorActor* Door : Doors)
        if (IsValid(Door))
            Door->Destroy();
    for (AOrionPoseAnchorActor* Pose : PoseAnchors)
        if (IsValid(Pose))
            Pose->Destroy();
    for (AOrionCabinControl* Fixture : HeadFixtures)
        if (IsValid(Fixture))
            Fixture->Destroy();
    for (const TWeakObjectPtr<UPointLightComponent>& Suppressed : SuppressedCabinLights)
        if (auto* Light = Suppressed.Get())
            Light->SetVisibility(true);
    HidePlayerSidearmSafe();
    Super::EndPlay(Reason);
}

void AOrionOfficerQuarters::ShowPlayerSidearmSafe(FName BerthNumber)
{
    if (IsValid(SidearmSafeKeypad) || !GetWorld() || BerthNumber.IsNone())
        return;

    static const TSoftObjectPtr<UStaticMesh> SafeAsset(FSoftObjectPath(
        TEXT("/Game/Models/Orion/Equipment/SM_OrionSidearmSafe.SM_OrionSidearmSafe")));
    UStaticMesh* Mesh = SafeAsset.LoadSynchronous();
    if (!Mesh)
        return;

    const FTransform LocalSafe = bJunior
        ? FTransform(FRotator(0, -90, 0), FVector(-417, 145, 105))
        : FTransform(FRotator(0, 180, 0), FVector(-195, 13, 105));
    const FTransform KeypadOnSafe(FRotator(0, 180, 0), FVector(0, -5, 6), FVector(.65));
    const FTransform WorldKeypad = KeypadOnSafe * LocalSafe * GetActorTransform();
    auto* Keypad = GetWorld()->SpawnActorDeferred<AOrionDoorIdentificationPanel>(
        AOrionDoorIdentificationPanel::StaticClass(), WorldKeypad, this, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Keypad)
        return;
    if (!Keypad->ConfigureSidearmSafe(BerthNumber.ToString()))
    {
        Keypad->Destroy();
        return;
    }

    PlayerSidearmSafe = NewObject<UStaticMeshComponent>(this);
    PlayerSidearmSafe->SetupAttachment(GetRootComponent());
    PlayerSidearmSafe->SetStaticMesh(Mesh);
    PlayerSidearmSafe->SetRelativeTransform(LocalSafe);
    PlayerSidearmSafe->SetCollisionProfileName(TEXT("BlockAll"));
    PlayerSidearmSafe->SetCanEverAffectNavigation(false);
    PlayerSidearmSafe->RegisterComponent();

    Keypad->FinishSpawning(WorldKeypad);
    Keypad->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
    SidearmSafeKeypad = Keypad;
}

void AOrionOfficerQuarters::HidePlayerSidearmSafe()
{
    if (IsValid(SidearmSafeKeypad))
        SidearmSafeKeypad->Destroy();
    SidearmSafeKeypad = nullptr;
    if (IsValid(PlayerSidearmSafe))
        PlayerSidearmSafe->DestroyComponent();
    PlayerSidearmSafe = nullptr;
}
