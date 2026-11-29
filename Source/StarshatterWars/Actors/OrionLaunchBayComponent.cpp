#include "OrionLaunchBayComponent.h"

#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "FlightDeckShield.h"
#include "Ship.h"
#include "ShipActor.h"
#include "Sim.h"
#include "Materials/MaterialInterface.h"
#include "TimerManager.h"

bool UOrionLaunchBayComponent::LoadLayout(UStaticMeshComponent& SourceHull)
{
    if (bInstalled)
        return true;

    const auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay.DA_OrionLaunchBay"));
    if (!Layout || Layout->MeshGroups.IsEmpty())
        return false;

    WhiteLens = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens.M_RecoveryCeilingWhiteLens"));
    RedLens = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingRedLens.M_RecoveryCeilingRedLens"));
    IdleMarker = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidanceIdle.M_RecoveryGuidanceIdle"));
    PulseMarker = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidancePulse.M_RecoveryGuidancePulse"));

    // Keep the bound hull and all its authored simulation and camera anchors.
    // Only its rendered surface is supplied by the new interior/exterior layout.
    for (const FOrionLaunchMeshGroup& Group : Layout->MeshGroups)
    {
        auto* Part = NewObject<UInstancedStaticMeshComponent>(GetOwner());
        Part->SetupAttachment(this);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetCollisionEnabled(Group.bWalkCollision ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
        Part->SetCollisionResponseToAllChannels(ECR_Ignore);
        Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        Part->SetVisibility(!Group.bHidden);
        Part->SetCanEverAffectNavigation(false);
        Part->SetStaticMesh(Group.Mesh);
        for (int32 Slot = 0; Slot < Group.Materials.Num(); ++Slot)
            Part->SetMaterial(Slot, Group.Materials[Slot]);
        Part->AddInstances(Group.Transforms, false, false, false);
        Part->RegisterComponent();
        if (Group.bAlertLens)
            AlertLenses.Add(Part);
        if (Group.ChaseRow != INDEX_NONE)
        {
            if (ChaseRows.Num() <= Group.ChaseRow)
                ChaseRows.SetNum(Group.ChaseRow + 1);
            ChaseRows[Group.ChaseRow] = Part;
        }
    }
    for (const FOrionLaunchLight& Fixture : Layout->Lights)
    {
        auto* Light = NewObject<UPointLightComponent>(GetOwner());
        Light->SetupAttachment(this);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetRelativeLocation(Fixture.Position);
        Light->SetIntensityUnits(ELightUnits::Lumens);
        Light->SetIntensity(Fixture.bAlertLight ? FMath::Max(32000.f, Fixture.Intensity) : Fixture.Intensity);
        const float Radius = Fixture.bAlertLight ? FMath::Max(7200.f, Fixture.Radius) : Fixture.Radius;
        Light->SetAttenuationRadius(Radius * GetComponentScale().GetAbsMax());
        BayLights.Add(Light);
        AuthoredLightRadii.Add(Radius);
        Light->SetCastShadows(false);
        Light->RegisterComponent();
        if (Fixture.bAlertLight)
            AlertLights.Add(Light);
    }
    for (const FOrionLaunchDecal& Marking : Layout->Decals)
    {
        auto* Decal = NewObject<UDecalComponent>(GetOwner());
        Decal->SetupAttachment(this);
        Decal->SetRelativeTransform(Marking.Transform);
        Decal->DecalSize = Marking.Size;
        Decal->SetDecalMaterial(Marking.Material);
        Decal->RegisterComponent();
    }

    auto* ShieldPlane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    auto* ShieldMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryArt/M_OrionBayPassageRipple.M_OrionBayPassageRipple"));
    if (ShieldPlane && ShieldMaterial)
    {
        for (const FTransform& Opening : Layout->ShieldOpenings)
        {
            FActorSpawnParameters Spawn;
            Spawn.Owner = GetOwner();
            auto* Shield = GetWorld()->SpawnActor<AFlightDeckShield>(Spawn);
            if (!Shield)
                continue;
            Shield->AttachToComponent(this, FAttachmentTransformRules::KeepRelativeTransform);
            Shield->SetActorRelativeTransform(Opening);
            Shield->GetRootComponent()->SetAbsolute(false, false, true);
            Shield->SetActorScale3D(FVector::OneVector);
            Shield->ConfigureOpening(ShieldPlane, ShieldMaterial, FVector2D(4450.0, 1900.0));
            LaunchShields.Add(Shield);
        }
    }

    auto* DeflectorMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* DeflectorMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/M_OrionBlastDeflector.M_OrionBlastDeflector"));
    if (DeflectorMesh && DeflectorMaterial)
    {
        // Bay coordinates are the authored centimeters used by the launch layout.
        constexpr double DeckHeight = -2034.1747;
        for (const double Lane : {-6366.68, -3183.34, 3183.34, 6366.68})
        {
            auto* Hinge = NewObject<USceneComponent>(GetOwner());
            Hinge->SetupAttachment(this);
            Hinge->SetMobility(EComponentMobility::Movable);
            Hinge->SetRelativeLocation(FVector(80300.0, Lane, DeckHeight + 3.0));
            Hinge->RegisterComponent();

            auto* Plate = NewObject<UStaticMeshComponent>(GetOwner());
            Plate->SetupAttachment(Hinge);
            Plate->SetMobility(EComponentMobility::Movable);
            Plate->SetStaticMesh(DeflectorMesh);
            Plate->SetMaterial(0, DeflectorMaterial);
            Plate->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Plate->SetGenerateOverlapEvents(false);
            Plate->SetCanEverAffectNavigation(false);
            Plate->SetRelativeLocation(FVector(-300.0, 0.0, -8.0));
            Plate->SetRelativeScale3D(FVector(6.0, 18.0, .16));
            Plate->RegisterComponent();
            BlastDeflectors.Add(Hinge);
        }
    }

    ActiveLayout = Layout;
    for (const FOrionTerminalPlacement& Placement : Layout->Terminals)
    {
        FActorSpawnParameters Params;
        Params.Owner = GetOwner();
        auto* Terminal = GetWorld()->SpawnActor<AOrionReadyRoomTerminal>(Params);
        if (!Terminal)
            continue;
        Terminal->Screen = Placement.Screen;
        Terminal->AttachToComponent(this, FAttachmentTransformRules::KeepRelativeTransform);
        Terminal->SetActorRelativeTransform(Placement.Transform);
        Terminals.Add(Terminal);
    }

    if (!Terminals.IsEmpty())
        GetWorld()->GetTimerManager().SetTimer(TerminalTimer, this, &UOrionLaunchBayComponent::RefreshTerminalDisplays, 1.f, true);

    SourceHull.SetVisibility(false);
    bInstalled = true;
    if (!ChaseRows.IsEmpty())
    {
        AdvanceChase();
        GetWorld()->GetTimerManager().SetTimer(ChaseTimer, this, &UOrionLaunchBayComponent::AdvanceChase, .30f, true);
    }
    UE_LOG(LogTemp, Display, TEXT("[OrionLaunchBay] Loaded %d presentation groups and %d chase rows"),
        Layout->MeshGroups.Num(), ChaseRows.Num());
    return true;
}

void UOrionLaunchBayComponent::RefreshTerminalDisplays()
{
    Sim* Simulation = Sim::GetSim();
    Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    Ship* Carrier = Pilot ? Pilot->GetCarrier() : nullptr;
    if (!Carrier || Carrier->GetNativePresentation() != GetOwner() || Pilot->GetFlightPhase() >= EOPSMode::LOCKED)
        Pilot = nullptr;
    for (AOrionReadyRoomTerminal* Terminal : Terminals)
        if (IsValid(Terminal))
            Terminal->UpdateLiveDisplay(Pilot);
}

bool UOrionLaunchBayComponent::ResolveReadyRoomSpawn(FTransform& Spawn) const
{
    if (!ActiveLayout || Terminals.IsEmpty() || GetComponentScale().GetAbsMax() < .9)
        return false;
    Spawn = ActiveLayout->ReadyRoomSpawn * GetComponentTransform();
    return true;
}

bool UOrionLaunchBayComponent::ResolveFighterLift(const FVector& DeckPosition, FVector& Lift) const
{
    if (!ActiveLayout || ActiveLayout->FighterLiftPositions.Num() != 4)
        return false;

    const FVector LocalDeck = GetComponentTransform().InverseTransformPosition(DeckPosition);
    double Best = TNumericLimits<double>::Max();
    for (const FVector& Position : ActiveLayout->FighterLiftPositions)
    {
        const double Distance = FMath::Abs(Position.Y - LocalDeck.Y);
        if (Distance < Best)
        {
            Best = Distance;
            Lift = GetComponentTransform().TransformPosition(Position);
        }
    }
    return true;
}

AFlightDeckShield* UOrionLaunchBayComponent::FindLaunchShield(const FVector& LaunchStart)
{
    const FVector2D OpeningExtent = FVector2D(4450.0, 1900.0) * GetComponentScale().GetAbsMax();
    AFlightDeckShield* Closest = nullptr;
    double Best = TNumericLimits<double>::Max();
    for (AFlightDeckShield* Shield : LaunchShields)
    {
        if (ShieldExtent != OpeningExtent)
            Shield->ResizeOpening(OpeningExtent);
        const double Lateral = FMath::Abs(Shield->GetActorTransform().InverseTransformPosition(LaunchStart).X);
        if (Lateral < Best)
        {
            Closest = Shield;
            Best = Lateral;
        }
    }
    ShieldExtent = OpeningExtent;
    return Closest;
}

uint8 UOrionLaunchBayComponent::GetPoweredDeflector(const FVector& FighterPosition) const
{
    const FVector FighterLocal = GetComponentTransform().InverseTransformPosition(FighterPosition);
    int32 Lane = INDEX_NONE;
    double Closest = 1600.0;
    for (int32 Index = 0; Index < BlastDeflectors.Num(); ++Index)
    {
        const double Distance = FMath::Abs(FighterLocal.Y - BlastDeflectors[Index]->GetRelativeLocation().Y);
        if (Distance < Closest)
        {
            Lane = Index;
            Closest = Distance;
        }
    }
    return Lane == INDEX_NONE ? 0 : 1 << Lane;
}

void UOrionLaunchBayComponent::UpdateBlastDeflectors(uint8 PoweredLanes, float DeltaSeconds)
{
    for (int32 Index = 0; Index < BlastDeflectors.Num(); ++Index)
    {
        USceneComponent* Hinge = BlastDeflectors[Index];
        const float Pitch = Hinge->GetRelativeRotation().Pitch;
        const float Target = (PoweredLanes & (1 << Index)) ? -60.f : 0.f;
        if (!FMath::IsNearlyEqual(Pitch, Target))
            Hinge->SetRelativeRotation(FRotator(FMath::FInterpConstantTo(Pitch, Target, DeltaSeconds, 48.f), 0, 0));
    }
}

void UOrionLaunchBayComponent::RefreshLightScale()
{
    const double Scale = GetComponentScale().GetAbsMax();
    if (LastLightScale == Scale)
        return;

    LastLightScale = Scale;
    for (int32 Index = 0; Index < BayLights.Num(); ++Index)
        BayLights[Index]->SetAttenuationRadius(AuthoredLightRadii[Index] * Scale);
}

void UOrionLaunchBayComponent::SetLaunchAlert(bool bActive)
{
    if (!bInstalled || bAlert == bActive)
        return;

    bAlert = bActive;
    for (UInstancedStaticMeshComponent* Lens : AlertLenses)
        Lens->SetMaterial(0, bActive ? RedLens : WhiteLens);
    for (UPointLightComponent* Light : AlertLights)
        Light->SetLightColor(bActive ? FLinearColor(1.f, .03f, .02f) : FLinearColor::White);

    if (!ChaseRows.IsEmpty())
        GetWorld()->GetTimerManager().SetTimer(ChaseTimer, this, &UOrionLaunchBayComponent::AdvanceChase,
            bActive ? .15f : .30f, true);
}

void UOrionLaunchBayComponent::AdvanceChase()
{
    if (ChaseRows.IsValidIndex(ActiveRow) && ChaseRows[ActiveRow])
        ChaseRows[ActiveRow]->SetMaterial(0, IdleMarker);
    ActiveRow = (ActiveRow + 1) % ChaseRows.Num();
    if (ChaseRows[ActiveRow])
        ChaseRows[ActiveRow]->SetMaterial(0, PulseMarker);
}

void UOrionLaunchBayComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GetTimerManager().ClearTimer(ChaseTimer);
    for (AFlightDeckShield* Shield : LaunchShields)
        if (IsValid(Shield))
            Shield->Destroy();
    GetWorld()->GetTimerManager().ClearTimer(TerminalTimer);
    for (AOrionReadyRoomTerminal* Terminal : Terminals)
        if (IsValid(Terminal))
            Terminal->Destroy();
    Super::EndPlay(Reason);
}
