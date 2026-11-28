#include "OrionShipActor.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "ShipVisualCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionBulkheadTest, "Starshatter.Presentation.Orion.Bulkhead",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionBulkheadTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    UClass* OrionClass = ShipVisualCatalog::Resolve(TEXT("Orion"), TEXT("Orion"));
    if (!TestNotNull(TEXT("Registered Orion class"), OrionClass))
        return false;
    AOrionShipActor* Orion = World->SpawnActor<AOrionShipActor>(OrionClass);
    if (!TestNotNull(TEXT("Orion visual actor"), Orion))
        return false;

    const auto FindMesh = [Orion](const TCHAR* Name)
    {
        return Cast<UStaticMeshComponent>(Orion->GetDefaultSubobjectByName(FName(Name)));
    };
    UStaticMeshComponent* Positive = FindMesh(TEXT("PositiveBulkheadDoor"));
    UStaticMeshComponent* Negative = FindMesh(TEXT("NegativeBulkheadDoor"));
    UStaticMeshComponent* Lift = FindMesh(TEXT("StarboardFighterElevator"));
    UStaticMeshComponent* Deck = FindMesh(TEXT("ReadyingThresholdDeck"));
    if (!TestNotNull(TEXT("Right door"), Positive) || !TestNotNull(TEXT("Left door"), Negative) ||
        !TestNotNull(TEXT("Lift"), Lift) || !TestNotNull(TEXT("Threshold deck"), Deck) ||
        !TestNotNull(TEXT("Right door slab mesh"), Positive->GetStaticMesh().Get()) ||
        !TestNotNull(TEXT("Threshold mesh"), Deck->GetStaticMesh().Get()) ||
        !TestNotNull(TEXT("Lift platform mesh"), Lift->GetStaticMesh().Get()))
        return false;

    TestTrue(TEXT("Door group follows the hull"), Orion->BulkheadDoorActor->GetAttachParent() == Orion->HullMesh);
    TestTrue(TEXT("Cut hull is active"), Orion->HullMesh->GetStaticMesh() &&
        Orion->HullMesh->GetStaticMesh()->GetFName() == FName(TEXT("SM_Orion_Hull_DoorCut")));
    TestTrue(TEXT("Room deck blocks walking pawns"), Deck->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
    const auto LocalTop = [](const UStaticMeshComponent* Mesh)
    {
        return Mesh->GetRelativeTransform().TransformPosition(Mesh->GetStaticMesh()->GetBoundingBox().Max).Z;
    };
    const double DeckZ = LocalTop(Deck);

    Orion->SetBulkheadDoorOpening(true, 1.0f);
    TestTrue(TEXT("Open bulkhead is flush with the deck"), FMath::IsNearlyEqual(LocalTop(Positive), DeckZ, 0.001));
    TestTrue(TEXT("Other door remains closed"), Negative->GetRelativeLocation().IsNearlyZero());
    Orion->SetBulkheadDoorOpening(true, 0.0f);
    TestTrue(TEXT("Door returns to the original wall"), Positive->GetRelativeLocation().IsNearlyZero());

    Orion->SetFighterElevatorHeight(true, 0.0f);
    TestTrue(TEXT("Lift moves below the readying deck"), LocalTop(Lift) < DeckZ);
    Orion->SetFighterElevatorHeight(true, 1.0f);
    TestTrue(TEXT("Raised lift is flush with the deck"), FMath::IsNearlyEqual(LocalTop(Lift), DeckZ, 0.001));
    return true;
}
#endif
