#include "RecoveryBayLighting.h"

#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"

namespace
{
    constexpr float GuidanceStepSeconds = 0.15f;
}

void ARecoveryBayLighting::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    SetRecoveryActive(bRecoveryActive);
}

void ARecoveryBayLighting::BeginPlay()
{
    Super::BeginPlay();
    UpdateGuidance();
}

void ARecoveryBayLighting::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    GetWorldTimerManager().ClearTimer(GuidanceTimer);
    Super::EndPlay(EndPlayReason);
}

void ARecoveryBayLighting::SetRecoveryActive(bool bActive)
{
    bRecoveryActive = bActive;
    const FLinearColor Color = bActive
        ? FLinearColor(1.0f, 0.024f, 0.016f)
        : FLinearColor(1.0f, 1.0f, 1.0f);
    for (APointLight* Light : BayLights)
    {
        if (IsValid(Light))
            Light->GetLightComponent()->SetLightColor(Color, false);
    }

    UMaterialInterface* Material = bActive ? RecoveryLensMaterial : NormalLensMaterial;
    if (Material)
    {
        for (AStaticMeshActor* Lens : FixtureLenses)
        {
            if (IsValid(Lens))
                Lens->GetStaticMeshComponent()->SetMaterial(0, Material);
        }
    }
    UpdateGuidance();
}

void ARecoveryBayLighting::UpdateGuidance()
{
    if (GuidanceRows.IsEmpty() || !IdleGuidanceMaterial || !PulseGuidanceMaterial)
        return;

    UWorld* World = GetWorld();
    const bool bRun = bRecoveryActive && World && World->IsGameWorld() && HasActorBegunPlay();
    if (bRun && GetWorldTimerManager().IsTimerActive(GuidanceTimer))
        return;

    if (World)
        GetWorldTimerManager().ClearTimer(GuidanceTimer);
    for (int32 Row = 0; Row < GuidanceRows.Num(); ++Row)
        SetGuidanceRowMaterial(Row, IdleGuidanceMaterial);
    ActiveGuidanceRow = INDEX_NONE;

    if (bRun)
    {
        AdvanceGuidance();
        FTimerManagerTimerParameters Parameters;
        Parameters.bLoop = true;
        Parameters.bMaxOncePerFrame = true;
        GetWorldTimerManager().SetTimer(GuidanceTimer, this, &ARecoveryBayLighting::AdvanceGuidance,
            GuidanceStepSeconds, Parameters);
    }
}

void ARecoveryBayLighting::AdvanceGuidance()
{
    if (GuidanceRows.IsEmpty())
        return;

    SetGuidanceRowMaterial(ActiveGuidanceRow, IdleGuidanceMaterial);
    ActiveGuidanceRow = (ActiveGuidanceRow + 1) % GuidanceRows.Num();
    SetGuidanceRowMaterial(ActiveGuidanceRow, PulseGuidanceMaterial);
}

void ARecoveryBayLighting::SetGuidanceRowMaterial(int32 Row, UMaterialInterface* Material)
{
    if (!GuidanceRows.IsValidIndex(Row))
        return;

    for (AStaticMeshActor* Marker : GuidanceRows[Row].Markers)
        if (IsValid(Marker))
            Marker->GetStaticMeshComponent()->SetMaterial(0, Material);
}
