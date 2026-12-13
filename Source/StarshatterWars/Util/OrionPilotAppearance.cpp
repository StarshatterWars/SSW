#include "OrionPilotAppearance.h"

#include "Components/MeshComponent.h"
#include "GameFramework/Actor.h"
#include "GameStructs.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/PackageName.h"

namespace
{
const UMaterialInterface* SourceMaterial(const UMeshComponent& Mesh, int32 Slot)
{
    const UMaterialInterface* Material = Mesh.GetMaterial(Slot);
    while (const auto* Dynamic = Cast<UMaterialInstanceDynamic>(Material))
        Material = Dynamic->Parent.Get();
    return Material;
}

bool IsScalpMaterial(const UMaterialInterface* Material)
{
    return Material && Material->GetName().Contains(TEXT("WI_Hair_"));
}

void ApplyParameter(UMeshComponent& Mesh, int32 Slot, FName Parameter, float Value)
{
    if (!FMath::IsFinite(Value) || Value < 0.f)
        return;

    auto* Material = Mesh.GetMaterial(Slot);
    float Existing = 0.f;
    if (!Material || !Material->GetScalarParameterValue(FMaterialParameterInfo(Parameter), Existing))
        return;

    auto* Dynamic = Cast<UMaterialInstanceDynamic>(Material);
    if (!Dynamic)
        Dynamic = Mesh.CreateDynamicMaterialInstance(Slot, Material);
    if (Dynamic)
        Dynamic->SetScalarParameterValue(Parameter, FMath::Clamp(Value, 0.f, 1.f));
}
}

TConstArrayView<FName> OrionPilotAppearance::BodyPresets(bool bFemale)
{
    static const TArray<FName> Male = []()
    {
        TArray<FName> Presets{TEXT("Kelvin"), TEXT("Isaiah"), TEXT("Omari"),
            TEXT("Jorge"), TEXT("Mateo"), TEXT("Trey"), NAME_None};
        const FName Bruce(TEXT("Bruce"));
        if (FPackageName::DoesPackageExist(BaseBodyClass(Bruce).GetLongPackageName()))
            Presets.Add(Bruce);
        return Presets;
    }();
    static const TArray<FName> Female = []()
    {
        TArray<FName> Presets{TEXT("Asha"), TEXT("Jelena"), TEXT("Zuri"),
            TEXT("Aera"), TEXT("Lani"), TEXT("Sook-ja"), TEXT("Sunita")};
        const FName Vivian(TEXT("Vivian"));
        if (FPackageName::DoesPackageExist(BaseBodyClass(Vivian).GetLongPackageName()))
            Presets.Add(Vivian);
        return Presets;
    }();
    return bFemale ? TConstArrayView<FName>(Female) : TConstArrayView<FName>(Male);
}

bool OrionPilotAppearance::IsScalpHair(const USceneComponent& Component)
{
    const FString Name = Component.GetName();
    if (Component.ComponentHasTag(TEXT("ScalpHair")) || Name.Equals(TEXT("Hair"), ESearchCase::IgnoreCase) ||
        Name.StartsWith(TEXT("Hair_"), ESearchCase::IgnoreCase))
        return true;

    if (const auto* Mesh = Cast<UMeshComponent>(&Component))
    {
        for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
            if (IsScalpMaterial(SourceMaterial(*Mesh, Slot)))
                return true;
    }
    return false;
}

void OrionPilotAppearance::ApplyFaceHair(AActor& Actor, const FOrionPilotFaceHair& Style, bool bHelmetWorn)
{
    TInlineComponentArray<USceneComponent*> Components;
    Actor.GetComponents(Components, true);
    for (USceneComponent* Component : Components)
    {
        if (IsScalpHair(*Component))
            Component->SetHiddenInGame(Style.bShaved || bHelmetWorn);

        auto* Mesh = Cast<UMeshComponent>(Component);
        if (!Mesh)
            continue;

        for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
        {
            const UMaterialInterface* Material = SourceMaterial(*Mesh, Slot);
            if (!Material)
                continue;

            const FString Name = Material->GetName();
            if (IsScalpMaterial(Material))
            {
                ApplyParameter(*Mesh, Slot, TEXT("hairMelanin"), Style.HairMelanin);
                ApplyParameter(*Mesh, Slot, TEXT("hairRedness"), Style.HairRedness);
            }
            else if (Name.Contains(TEXT("EyeL_Baked")) || Name.Contains(TEXT("EyeR_Baked")))
            {
                ApplyParameter(*Mesh, Slot, TEXT("Iris Primary Color Hue"), Style.IrisHue);
                ApplyParameter(*Mesh, Slot, TEXT("Iris Secondary Color Hue"), Style.IrisHue);
            }
            else if (Name.Contains(TEXT("Face_Skin_Baked")))
            {
                ApplyParameter(*Mesh, Slot, TEXT("Micro Skin Normal Strength"), Style.SkinDetail);
            }
        }
    }
}
