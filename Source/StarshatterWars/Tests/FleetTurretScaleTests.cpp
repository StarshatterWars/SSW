#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Components/ChildActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DataTable.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "Ship.h"
#include "ShipActor.h"
#include "ShipDesignRegistry.h"
#include "ShipVisualCatalog.h"
#include "StarshatterShipDesignSubsystem.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "TurretActor.h"
#include "TurretBaseActor.h"
#include "WeaponDesignRegistry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFleetTurretScaleTest, "Starshatter.Weapons.FleetTurretScale",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFleetTurretScaleTest::RunTest(const FString&)
{
    const auto Existing = ShipDesignRegistry::GetAll();
    const auto ExistingWeapons = WeaponDesignRegistry::GetAll();
    ON_SCOPE_EXIT
    {
        ShipDesignRegistry::Clear();
        WeaponDesignRegistry::Clear();
        for (const auto& Pair : ExistingWeapons) WeaponDesignRegistry::RegisterDesign(Pair.Key, Pair.Value);
        for (const auto& Pair : Existing) ShipDesignRegistry::RegisterDesign(Pair.Key, Pair.Value);
    };
    auto* Weapons = NewObject<UDataTable>();
    if (!TestTrue(TEXT("Runtime weapon catalog loads"), UStarshatterWeaponDesignSubsystem::ImportJsonCatalog(
        *Weapons, FPaths::ProjectContentDir() / TEXT("GameData/Weapons/wep.json"))))
        return false;
    for (const auto& Pair : Weapons->GetRowMap())
        WeaponDesignRegistry::RegisterDesign(Pair.Key, *reinterpret_cast<const FWeaponDesign*>(Pair.Value));

    auto* Designs = NewObject<UDataTable>();
    Designs->RowStruct = FShipDesign::StaticStruct();
    if (!TestTrue(TEXT("Runtime ship catalog loads"), UStarshatterShipDesignSubsystem::ImportJsonCatalog(
        *Designs, FPaths::ProjectContentDir() / TEXT("GameData/Ships/ships.json"))))
        return false;
    for (const auto& Pair : Designs->GetRowMap())
        ShipDesignRegistry::RegisterDesign(Pair.Key, *reinterpret_cast<const FShipDesign*>(Pair.Value));

    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    int32 CheckedParts = 0;
    int32 AdjustedParts = 0;
    for (const TCHAR* Design : {TEXT("Imperial"), TEXT("Vendetta"), TEXT("Broadsword"), TEXT("Volnaris"),
             TEXT("QShip"), TEXT("Wolf"), TEXT("Baikal"), TEXT("Marauder"), TEXT("Tiger"),
             TEXT("SpectreEW"), TEXT("Orion"), TEXT("Zodiac"), TEXT("ZZCA"), TEXT("ZZCS"), TEXT("ZZFF")})
    {
        auto* RuntimeDesign = ShipDesignRegistry::FindLegacy(FName(Design));
        auto* Class = ShipVisualCatalog::Resolve(Design);
        if (!TestTrue(Design, RuntimeDesign && Class)) continue;
        auto* Visual = World->SpawnActor<AShipActor>(Class);
        if (!TestTrue(Design, Visual && Visual->HullMesh && Visual->HullMesh->GetStaticMesh())) continue;
        Ship Runtime("Turret scale fixture", "", RuntimeDesign, 1, 0, nullptr, false);
        Visual->BindRuntimeShip(&Runtime);
        Visual->RebuildTurretActors();
        const auto CheckPart = [&](const UStaticMeshComponent* Mesh)
        {
            if (!Mesh || !Mesh->GetStaticMesh()) return;
            const auto Hull = Visual->HullMesh;
            const FVector Size = Hull->GetStaticMesh()->GetBoundingBox().TransformBy(
                Hull->GetComponentTransform().GetRelativeTransform(FTransform(Visual->GetActorQuat(), Visual->GetActorLocation()))).GetSize();
            const double Length = FMath::Max(Size.X, Size.Y);
            const double Beam = FMath::Min(Size.X, Size.Y);
            const double Limit = FName(Design) == TEXT("Imperial")
                ? FMath::Min(.04 * Length, .13 * Beam)
                : FMath::Min(.07 * Length, .22 * Beam);
            const double PartSize = (Mesh->GetStaticMesh()->GetBoundingBox().GetSize() * Mesh->GetComponentScale().GetAbs()).GetMax();
            TestTrue(*FString::Printf(TEXT("%s mounted part fits its hull"), Design), PartSize <= Limit + .01);
            ++CheckedParts;
        };
        for (const auto* Component : TInlineComponentArray<UChildActorComponent*>(Visual))
        {
            if (const auto* Gun = Cast<ATurretActor>(Component->GetChildActor()))
            {
                CheckPart(Gun->GunMesh);
                if (Gun->BaseMesh && Gun->BaseMesh->IsVisible()) CheckPart(Gun->BaseMesh);
                if (Gun->GetMountedVisualScale() < .99) ++AdjustedParts;
                if (FName(Design) == TEXT("Zodiac"))
                    TestEqual(TEXT("Existing Zodiac turret keeps its size"), Gun->GetMountedVisualScale(), 1.0);
            }
            else if (const auto* Base = Cast<ATurretBaseActor>(Component->GetChildActor()))
                CheckPart(Base->BaseMesh);
        }
        Visual->BindRuntimeShip(nullptr);
        Visual->Destroy();
    }
    TestTrue(TEXT("The runtime audit measures mounted parts and exercises a downscale"), CheckedParts > 20 && AdjustedParts > 0);
    return true;
}
#endif
