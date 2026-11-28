#include "OrionShipActor.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "ShipVisualCatalog.h"
#include "GameFramework/Character.h"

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
    // Exercise the real Blueprint capsule in a physics world. The ship game mode
    // does not need to spawn or possess a default pawn for this isolated test.
    Orion->SetPresentationUnitsPerMeter(100.0);
    const FTransform HullFrame = Orion->HullMesh->GetComponentTransform();
    const double HullLengthCm = Orion->HullMesh->GetStaticMesh()->GetBoundingBox().GetSize().Y * HullFrame.GetScale3D().Y;
    TestTrue(TEXT("Orion is 2.23 km long at UE scale"), FMath::IsNearlyEqual(HullLengthCm, 223000.0, 2.0));
    const FVector StagedTarget(47.0, 664.0, -45.0);
    const FVector UnconstrainedEye(47.0, 640.0, -30.0);
    const FVector StagedEye = HullFrame.InverseTransformPosition(Orion->FitLaunchCameraToReadyingRoom(
        HullFrame.TransformPosition(StagedTarget), HullFrame.TransformPosition(UnconstrainedEye)));
    TestTrue(TEXT("Staged camera stays inside the lift lane"),
        StagedEye.Y > 580.0 && StagedEye.Y < StagedTarget.Y && StagedEye.Z > StagedTarget.Z);
    const FVector DeckTarget = HullFrame.TransformPosition(FVector(47, 800, 0));
    const FVector DeckEye = HullFrame.TransformPosition(FVector(47, 780, 10));
    TestTrue(TEXT("Deck camera retains its original framing"), Orion->FitLaunchCameraToReadyingRoom(DeckTarget, DeckEye).Equals(DeckEye));

    UClass* MannyClass = LoadClass<ACharacter>(nullptr,
        TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C"));
    if (!TestNotNull(TEXT("Third-person character Blueprint"), MannyClass))
        return false;

    ACharacter* Manny = World->SpawnActor<ACharacter>(MannyClass);
    if (!TestNotNull(TEXT("Manny"), Manny))
        return false;
    const double CapsuleHalfHeight = Manny->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const auto WalkPosition = [&](double Y)
    {
        return HullFrame.TransformPosition(FVector(47, Y, DeckZ)) + FVector(0, 0, CapsuleHalfHeight + 2);
    };
    const FVector Inside = WalkPosition(733.0);
    const FVector Outside = WalkPosition(742.0);
    Manny->SetActorLocation(Outside);
    FHitResult Hit;
    Manny->SetActorLocation(Inside, true, &Hit);
    TestTrue(TEXT("Closed door blocks Manny's capsule"), Hit.bBlockingHit);

    Orion->SetBulkheadDoorOpening(true, 1.0f);
    Manny->SetActorLocation(Outside);
    Manny->SetActorLocation(Inside, true, &Hit);
    TestTrue(TEXT("Manny clears the open bulkhead"), !Hit.bBlockingHit && Manny->GetActorLocation().Equals(Inside, 1.0));

    UClass* FalconClass = ShipVisualCatalog::Resolve(TEXT("Falcon"), TEXT("Falcon"));
    if (!TestNotNull(TEXT("Registered Falcon class"), FalconClass))
        return false;
    AShipActor* Falcon = World->SpawnActor<AShipActor>(FalconClass);
    if (!TestNotNull(TEXT("Falcon visual actor"), Falcon) || !Falcon->HullMesh->GetStaticMesh())
        return false;
    Falcon->SetPresentationUnitsPerMeter(100.0);
    Falcon->SetActorRotation(HullFrame.TransformVectorNoScale(FVector(0, 1, 0)).Rotation());

    const FTransform FalconFrame = Falcon->HullMesh->GetComponentTransform().GetRelativeTransform(HullFrame);
    const FVector LiftCenter = Lift->GetRelativeLocation();
    const FBox LiftBounds = Lift->GetStaticMesh()->GetBoundingBox().TransformBy(Lift->GetRelativeTransform());
    const FBox FalconBounds = Falcon->HullMesh->GetStaticMesh()->GetBoundingBox().TransformBy(FalconFrame);
    const FVector FalconSize = FalconBounds.GetSize();
    TestTrue(FString::Printf(TEXT("Falcon fits platform footprint, Falcon %s vs lift %s"),
        *FalconSize.ToString(), *LiftBounds.GetSize().ToString()),
        FalconSize.X < LiftBounds.GetSize().X && FalconSize.Y < LiftBounds.GetSize().Y);
    const UStaticMeshComponent* Ceiling = FindMesh(TEXT("ReadyingCeiling"));
    if (!TestNotNull(TEXT("Readying room ceiling"), Ceiling))
        return false;
    const double CeilingZ = Ceiling->GetRelativeTransform().TransformPosition(Ceiling->GetStaticMesh()->GetBoundingBox().Min).Z;
    TestTrue(TEXT("Falcon clears the ceiling at the upper stop"), DeckZ + FalconSize.Z < CeilingZ);

    Orion->SetFighterElevatorHeight(true, 0.0f);
    const FVector FighterToPlatform(LiftCenter.X - FalconBounds.GetCenter().X,
        LiftCenter.Y - FalconBounds.GetCenter().Y, LocalTop(Lift) - FalconBounds.Min.Z);
    Falcon->SetActorLocation(Falcon->GetActorLocation() + HullFrame.TransformVector(FighterToPlatform));
    Falcon->AttachToComponent(Lift, FAttachmentTransformRules::KeepWorldTransform);
    const FVector Before = Falcon->GetActorLocation();
    for (int32 Step = 1; Step <= 10; ++Step)
        Orion->SetFighterElevatorHeight(true, Step / 10.0f);
    TestTrue(TEXT("The platform carries its Falcon to the upper stop"),
        FMath::IsNearlyEqual(Falcon->GetActorLocation().Z - Before.Z, HullFrame.GetScale3D().Z * 44.0, 1.0));
    return true;
}
#endif
