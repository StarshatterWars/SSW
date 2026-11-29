#include "OrionLaunchBayComponent.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "OrionShipActor.h"
#include "ScopedTestWorldContext.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionBlastDeflectorsTest, "Starshatter.Presentation.Orion.BlastDeflectors",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionBlastDeflectorsTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    auto* Orion = World->SpawnActor<AOrionShipActor>();
    auto* Bay = Orion->FindComponentByClass<UOrionLaunchBayComponent>();
    if (!TestNotNull(TEXT("Launch bay presentation"), Bay) ||
        !TestTrue(TEXT("Launch layout loads"), Bay->LoadLayout(*Orion->HullMesh)))
        return false;
    Orion->SetPresentationUnitsPerMeter(100.0);

    TArray<USceneComponent*> Hinges;
    for (auto* Plate : TInlineComponentArray<UStaticMeshComponent*>(Orion))
    {
        const auto* Material = Plate->GetMaterial(0);
        if (!Material || Material->GetFName() != TEXT("M_OrionBlastDeflector"))
            continue;
        TestEqual(TEXT("Deflector is visual only"), Plate->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
        Hinges.Add(Plate->GetAttachParent());
    }
    if (!TestEqual(TEXT("One separate deflector per lane"), Hinges.Num(), 4))
        return false;

    Hinges.Sort([](const USceneComponent& A, const USceneComponent& B)
        { return A.GetRelativeLocation().Y < B.GetRelativeLocation().Y; });
    for (int32 Lane = 0; Lane < Hinges.Num(); ++Lane)
    {
        const FVector Hinge = Hinges[Lane]->GetRelativeLocation();
        const FVector Fighter = Bay->GetComponentTransform().TransformPosition(FVector(82061.0, Hinge.Y, Hinge.Z));
        const uint8 Powered = Bay->GetPoweredDeflector(Fighter);
        TestEqual(TEXT("A fighter powers only its own lane"), static_cast<int32>(Powered), 1 << Lane);
        Bay->UpdateBlastDeflectors(Powered, 1.f);
        TestEqual(TEXT("Powered deflector passes through 30 degrees halfway through deployment"),
            Hinges[Lane]->GetRelativeRotation().Pitch, -30.0);
        Bay->UpdateBlastDeflectors(Powered, 1.f);
        for (int32 Index = 0; Index < Hinges.Num(); ++Index)
            TestEqual(TEXT("Powered deflector is 60 degrees, others are flush"),
                Hinges[Index]->GetRelativeRotation().Pitch, Index == Lane ? -60.0 : 0.0);
    }
    Bay->UpdateBlastDeflectors(0, 1.f);
    TestEqual(TEXT("Deflector passes through 30 degrees halfway through retraction"),
        Hinges.Last()->GetRelativeRotation().Pitch, -30.0);
    Bay->UpdateBlastDeflectors(0, 1.f);
    for (const auto* Hinge : Hinges)
        TestTrue(TEXT("Deflector returns flush"), Hinge->GetRelativeRotation().IsNearlyZero());
    return true;
}
#endif
