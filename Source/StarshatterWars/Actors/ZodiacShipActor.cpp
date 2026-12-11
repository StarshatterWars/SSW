#include "ZodiacShipActor.h"
#include "Components/ChildActorComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
namespace
{
    constexpr double ZodiacLegacyHullScale = 0.45;
    constexpr double ZodiacCarrierHullScale = ZodiacLegacyHullScale * SSWFighterScale::LegacyToCarrier;
    constexpr float ZodiacCarrierCockpitScale = 0.02f * SSWFighterScale::LegacyToCarrier;
}

AZodiacShipActor::AZodiacShipActor()
{

    SetActorScale3D(FVector(ZodiacCarrierHullScale));

    ApplyAuthoredAttachmentDefaults();
    InitializeNativeAuthoredAttachments(TEXT("Zodiac"));
    bUseAuthoredCockpitMount=true;
    FalconCockpitVisualOffset=FVector::ZeroVector;
    InitializeNativeFighterAttachments(TEXT("FalconPit"), ZodiacCarrierCockpitScale, FVector(145.000000f, 0.000000f, 22.000000f), {
        FFighterLandingGearDefinition(TEXT("ZGearRight"), FVector(-10.000000f, 44.000000f, -25.000000f), FVector(-10.000000f, 74.000000f, -60.000000f)),
        FFighterLandingGearDefinition(TEXT("ZGearLeft"), FVector(-10.000000f, -44.000000f, -25.000000f), FVector(-10.000000f, -74.000000f, -60.000000f)),
        FFighterLandingGearDefinition(TEXT("ZGearRight"), FVector(-128.000000f, 44.000000f, -25.000000f), FVector(-128.000000f, 74.000000f, -60.000000f)),
        FFighterLandingGearDefinition(TEXT("ZGearLeft"), FVector(-128.000000f, -44.000000f, -25.000000f), FVector(-128.000000f, -74.000000f, -60.000000f)),
    });

}

void AZodiacShipActor::ApplyAuthoredAttachmentDefaults()
{
    WeaponMountPointDefs.Reset();
    TurretBasePointDefs.Reset();
    { FShipPointDef Point; Point.PointName = TEXT("Main Cannon");
      Point.LocalOffset = FVector(110.000000f, 0.000000f, -10.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("Turret");
      Point.LocalOffset = FVector(-189.000000f, 0.000000f, 74.000000f);
      Point.LocalRotation = FRotator(0.000000f, 180.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("Turret_Base");
      Point.LocalOffset = FVector(-189.000000f, 0.000000f, 74.000000f);
      Point.LocalRotation = FRotator(0.000000f, 180.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    SyncShipAttachmentCounts();
}

void AZodiacShipActor::OnConstruction(const FTransform& Transform)
{
    if (GetActorScale3D().Equals(FVector(ZodiacLegacyHullScale), 0.0001))
        SetActorScale3D(FVector(ZodiacCarrierHullScale));
    if (FMath::IsNearlyEqual(AuthoredCockpitScale, 0.02f))
        AuthoredCockpitScale = ZodiacCarrierCockpitScale;
    // Migrate saved Zodiac BP defaults that explicitly serialized the old missing cockpit.
    bUseAuthoredCockpitMount=true;
    if(AuthoredCockpitModel.IsEmpty()){AuthoredCockpitModel=TEXT("FalconPit");AuthoredCockpitScale=ZodiacCarrierCockpitScale;}
    if(FighterCockpitRoot && (FighterCockpitRoot->GetRelativeLocation().IsNearlyZero() || FighterCockpitRoot->GetRelativeLocation().Equals(FVector(8,0,145))))
        FighterCockpitRoot->SetRelativeLocation(FVector(145,0,8));
    static const TSoftObjectPtr<UStaticMesh> TerellianCabin(FSoftObjectPath(
        TEXT("/Game/Models/Zodiac/Interior/SM_ZodiacTerellianCabin.SM_ZodiacTerellianCabin")));
    UStaticMesh* CabinMesh = TerellianCabin.LoadSynchronous();
    if (CabinMesh && CockpitComponent)
    {
        AuthoredCockpitModel = TEXT("ZodiacPit");
        CockpitComponent->SetChildActorClass(nullptr);
    }
    Super::OnConstruction(Transform);
    if (CabinMesh && HullMesh && FighterCockpitRoot && CockpitComponent && Cockpit)
    {
        // Cabin vertices are authored in the same local frame as SM_Zodiac.
        CockpitComponent->SetRelativeTransform(HullMesh->GetComponentTransform().GetRelativeTransform(
            FighterCockpitRoot->GetComponentTransform()));
        Cockpit->SetRelativeTransform(FTransform::Identity);
        Cockpit->SetStaticMesh(CabinMesh);
    }
}
