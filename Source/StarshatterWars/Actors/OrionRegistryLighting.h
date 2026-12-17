#pragma once
#include "Components/SpotLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

// The registration band is recessed between the two bridge brows. Channel 2
// isolates the four small washes from the command gallery behind the hull.
namespace OrionRegistry
{
inline void Install(USceneComponent& Root, UInstancedStaticMeshComponent& Part)
{
    const UStaticMesh* Mesh = Part.GetStaticMesh();
    if (!Mesh) return;
    const bool bLetters = Mesh->GetFName() == TEXT("SM_OrionRegistry");
    if (bLetters || Mesh->GetFName() == TEXT("OrionHullTwoDorsalWindows") ||
        Mesh->GetFName() == TEXT("OrionHullCommandWindows"))
        Part.SetLightingChannels(true, false, true);
    if (!bLetters || Root.GetNetMode() == NM_DedicatedServer) return;
    for (const double Side : {-1., 1.})
    {
        for (const double X : {3920., 5680.})
        {
            const FVector Lens(X, Side * 3858., 16173.);
            const FVector Target(X, Side * 3456., 15944.);
            auto* Light = NewObject<USpotLightComponent>(Root.GetOwner(), NAME_None, RF_Transient);
            Light->SetupAttachment(&Root);
            Light->SetMobility(EComponentMobility::Movable);
            Light->SetRelativeLocationAndRotation(Lens, (Target-Lens).Rotation());
            Light->SetLightingChannels(false, false, true);
            Light->SetLightColor(FLinearColor(.86f, .94f, 1.f));
            Light->SetIntensityUnits(ELightUnits::Candelas);
            Light->SetIntensity(250.f);
            Light->SetInnerConeAngle(32.f);
            Light->SetOuterConeAngle(69.f);
            Light->SetAttenuationRadius(1450.f);
            Light->SetSourceRadius(21.f);
            Light->SetCastShadows(false);
            Light->MaxDrawDistance = 145000.f;
            Light->MaxDistanceFadeRange = 35000.f;
            Light->RegisterComponent();
        }
    }
}
}
