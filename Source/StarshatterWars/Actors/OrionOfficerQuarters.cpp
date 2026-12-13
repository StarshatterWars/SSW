#include "OrionOfficerQuarters.h"
#include "OrionCasinoCrew.h"
#include "OrionCinema.h"
#include "AfterglowStage.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "OrionCabinControl.h"
#include "OrionBedActor.h"
#include "OrionReadyRoomTerminal.h"

AOrionOfficerQuarters::AOrionOfficerQuarters()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Room")));
}

void AOrionOfficerQuarters::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    RebuildFurnishings();
}

void AOrionOfficerQuarters::RebuildFurnishings()
{
    for (UStaticMeshComponent* Component : FurnishingComponents)
        if (IsValid(Component))
            Component->DestroyComponent();
    FurnishingComponents.Reset();

    for (const FOrionQuarterProp& Prop : Furnishings)
    {
        if (!Prop.Mesh)
            continue;
        auto* Component = NewObject<UStaticMeshComponent>(this);
        Component->CreationMethod = EComponentCreationMethod::UserConstructionScript;
        Component->SetupAttachment(GetRootComponent());
        Component->SetMobility(EComponentMobility::Movable);
        Component->SetRelativeTransform(Prop.Transform);
        Component->SetStaticMesh(Prop.Mesh);
        for (int32 Index = 0; Index < Prop.Materials.Num(); ++Index)
            if (Prop.Materials[Index])
                Component->SetMaterial(Index, Prop.Materials[Index]);
        Component->SetCollisionProfileName(Prop.bCollision ? TEXT("BlockAllDynamic") : TEXT("NoCollision"));
        Component->RegisterComponent();
        FurnishingComponents.Add(Component);
    }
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

    for (const FTransform& Anchor : SeatAnchors)
    {
        FActorSpawnParameters Params;
        Params.Owner = this;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        if (auto* Seat = GetWorld()->SpawnActor<AOrionSeatActor>(
                AOrionSeatActor::StaticClass(), Anchor * GetActorTransform(), Params))
        {
            Seat->InteractionDistance = 100.f;
            Seat->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
            Seats.Add(Seat);
        }
    }

    for (const FOrionQuarterProp& Prop : Furnishings)
    {
        if (!Prop.Mesh)
            continue;
        const FName MeshName = Prop.Mesh->GetFName();
        EOrionCabinControl Fixture = EOrionCabinControl::Toilet;
        if (MeshName == TEXT("SM_BathShowerSink"))
            Fixture = EOrionCabinControl::Sink;
        else if (MeshName == TEXT("SM_ShowerHeadFaucet"))
            Fixture = EOrionCabinControl::Shower;
        else if (MeshName != TEXT("SM_BedroomToliet") && MeshName != TEXT("SM_BedroomToliet_LidUp"))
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
            HeadFixtures.Add(Control);
        }
    }

    TArray<UStaticMeshComponent*> Fixtures;
    for (UStaticMeshComponent* Part : FurnishingComponents)
        if (Part->GetMaterialIndex(TEXT("Indicator")) != INDEX_NONE)
            Fixtures.Add(Part);
    if (!Fixtures.IsEmpty())
    {
        FActorSpawnParameters Params;
        Params.Owner = this;
        if (auto* Switch = GetWorld()->SpawnActor<AOrionCabinControl>(AOrionCabinControl::StaticClass(),
            GetActorTransform().TransformPosition(FVector(-125, 20, 139)), GetActorRotation(), Params))
        {
            Switch->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
            Switch->ConfigureLights(Fixtures, CabinPointLights);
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
        Display->bSelectableContent = !bJunior;
        Display->FinishSpawning(WorldMount);
        Display->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
        Displays.Add(Display);
    }
}

void AOrionOfficerQuarters::RefreshDisplays(Ship* Pilot)
{
    for (AOrionReadyRoomTerminal* Display : Displays)
        if (IsValid(Display))
            Display->UpdateLiveDisplay(Pilot);
}

void AOrionOfficerQuarters::EndPlay(const EEndPlayReason::Type Reason)
{
    for (AOrionReadyRoomTerminal* Display : Displays)
        if (IsValid(Display))
            Display->Destroy();
    for (AOrionCabinetDoorActor* Door : Doors)
        if (IsValid(Door))
            Door->Destroy();
    for (AOrionSeatActor* Seat : Seats)
        if (IsValid(Seat))
            Seat->Destroy();
    for (AOrionCabinControl* Fixture : HeadFixtures)
        if (IsValid(Fixture))
            Fixture->Destroy();
    Super::EndPlay(Reason);
}
