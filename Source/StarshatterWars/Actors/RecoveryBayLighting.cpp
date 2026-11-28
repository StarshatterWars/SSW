#include "RecoveryBayLighting.h"

#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMeshActor.h"

void ARecoveryBayLighting::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    SetRecoveryActive(bRecoveryActive);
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
}
