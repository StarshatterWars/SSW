#include "OrionLaunchBayComponent.h"

#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "FlightDeckShield.h"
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
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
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
        Light->SetIntensity(Fixture.Intensity);
        Light->SetAttenuationRadius(Fixture.Radius * GetComponentScale().GetAbsMax());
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

    SourceHull.SetVisibility(false);
    bInstalled = true;
    UE_LOG(LogTemp, Display, TEXT("[OrionLaunchBay] Loaded %d presentation groups and %d chase rows"),
        Layout->MeshGroups.Num(), ChaseRows.Num());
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

void UOrionLaunchBayComponent::SetLaunchAlert(bool bActive)
{
    if (!bInstalled || bAlert == bActive)
        return;

    bAlert = bActive;
    for (UInstancedStaticMeshComponent* Lens : AlertLenses)
        Lens->SetMaterial(0, bActive ? RedLens : WhiteLens);
    for (UPointLightComponent* Light : AlertLights)
        Light->SetLightColor(bActive ? FLinearColor(1.f, .03f, .02f) : FLinearColor::White);

    GetWorld()->GetTimerManager().ClearTimer(ChaseTimer);
    if (ChaseRows.IsValidIndex(ActiveRow) && ChaseRows[ActiveRow])
        ChaseRows[ActiveRow]->SetMaterial(0, IdleMarker);
    ActiveRow = INDEX_NONE;
    if (bActive && !ChaseRows.IsEmpty())
    {
        AdvanceChase();
        GetWorld()->GetTimerManager().SetTimer(ChaseTimer, this, &UOrionLaunchBayComponent::AdvanceChase, .15f, true);
    }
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
    Super::EndPlay(Reason);
}
