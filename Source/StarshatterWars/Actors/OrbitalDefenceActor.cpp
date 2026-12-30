#include "OrbitalDefenceActor.h"
#include "ShipWeaponMountComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

AOrbitalDefenceActor::AOrbitalDefenceActor()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Platform(TEXT("/Game/Models/GOD/SM_GOD.SM_GOD"));
    HullMesh->SetStaticMesh(Platform.Object);
    SetActorScale3D(FVector::OneVector);
    TArray<FNativeWeaponMountDef> Mounts;
    ShipWeaponMountCatalog::Get(TEXT("GOD"), Mounts);
    WeaponMountPointDefs.Reset();
    TurretBasePointDefs.Reset();
    for (const auto& Mount : Mounts)
    {
        auto& Point = WeaponMountPointDefs.AddDefaulted_GetRef();
        Point.PointName = Mount.Name;
        Point.LocalOffset = FVector(Mount.Location.Z, Mount.Location.X, Mount.Location.Y);
        Point.LocalRotation = FRotator(FMath::RadiansToDegrees(Mount.Elevation),
            FMath::RadiansToDegrees(Mount.Azimuth), 0.);
    }
    InitializeNativeAuthoredAttachments(TEXT("GOD"));
}
