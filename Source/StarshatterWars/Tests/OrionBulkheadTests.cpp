#include "OrionShipActor.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "ShipVisualCatalog.h"
#include "Camera.h"
#include "StarshatterShipDesignSubsystem.h"
#include "Engine/DataTable.h"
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
    TestTrue(TEXT("Starboard recovery hull is active"), Orion->HasRecoveryBay(3));
    UStaticMeshComponent* RecoveryDoor = FindMesh(TEXT("StarboardTransferShutter"));
    if (!TestNotNull(TEXT("Recovery shutter"), RecoveryDoor) ||
        !TestNotNull(TEXT("Recovery shutter mesh"), RecoveryDoor->GetStaticMesh().Get()))
        return false;
    TestEqual(TEXT("Starboard uses the launch shutter mesh"), RecoveryDoor->GetStaticMesh()->GetFName(),
        FName(TEXT("SM_OrionLaunchTransfer_Starboard")));
    TestTrue(TEXT("Recovery door follows hull pivot"), RecoveryDoor->GetAttachParent() == Orion->HullMesh);
    const FBox ClosedDoorBounds = RecoveryDoor->GetStaticMesh()->GetBoundingBox().TransformBy(
        Orion->GetSimulationPartTransform(*RecoveryDoor));
    const FVector RecoveryStop = Orion->GetRecoveryDoorStop(3);
    const FVector RecoveryElevator = Orion->GetRecoveryElevatorStop(3);
    TestTrue(TEXT("Recovery holding point leaves 30 m before the closed shutter"),
        ClosedDoorBounds.Min.X - RecoveryStop.X > 30.0);
    TestTrue(TEXT("The down elevator is past the shutter and on the recovery centerline"),
        RecoveryElevator.X - ClosedDoorBounds.Max.X > 30.0 &&
        FMath::IsNearlyEqual(RecoveryElevator.Y, RecoveryStop.Y) &&
        FMath::IsNearlyEqual(RecoveryElevator.Z, RecoveryStop.Z));
    TestTrue(TEXT("Recovery stop is on the starboard deck"),
        RecoveryStop.Y < 0.0);
    const FVector ClosedRecoveryDoor = RecoveryDoor->GetRelativeLocation();
    Orion->SetRecoveryTransferDoors(3, 1.0f);
    const FBox ShutterLocalBounds = RecoveryDoor->GetStaticMesh()->GetBoundingBox();
    const double ClosedThreshold = ClosedRecoveryDoor.Z +
        ShutterLocalBounds.Min.Z * RecoveryDoor->GetRelativeScale3D().Z;
    TestTrue(TEXT("Open recovery shutter retracts below the threshold"),
        ShutterLocalBounds.TransformBy(RecoveryDoor->GetRelativeTransform()).Max.Z < ClosedThreshold);
    Orion->SetRecoveryTransferDoors(3, 0.0f);
    TestEqual(TEXT("Recovery door returns to the bulkhead"), RecoveryDoor->GetRelativeLocation(), ClosedRecoveryDoor);
    TestTrue(TEXT("Port recovery hull is active"), Orion->HasRecoveryBay(2));
    UStaticMeshComponent* PortDoor = FindMesh(TEXT("PortTransferShutter"));
    UStaticMeshComponent* PortBay = FindMesh(TEXT("PortRecoveryBay"));
    if (!TestNotNull(TEXT("Port transfer door"), PortDoor) ||
        !TestNotNull(TEXT("Port door mesh"), PortDoor->GetStaticMesh().Get()) ||
        !TestNotNull(TEXT("Port bay shell"), PortBay))
        return false;
    TestEqual(TEXT("Port uses the launch shutter mesh"), PortDoor->GetStaticMesh()->GetFName(),
        FName(TEXT("SM_OrionLaunchTransfer_Port")));
    const FVector PortStop = Orion->GetRecoveryDoorStop(2);
    const FBox PortDoorBounds = PortDoor->GetStaticMesh()->GetBoundingBox().TransformBy(
        Orion->GetSimulationPartTransform(*PortDoor));
    TestTrue(TEXT("Port stop mirrors starboard"), PortStop.Equals(
        FVector(RecoveryStop.X, -RecoveryStop.Y, RecoveryStop.Z), 0.01));
    TestTrue(TEXT("Port stop clears the closed shutter"), PortDoorBounds.Min.X - PortStop.X > 30.0);
    TestTrue(TEXT("Port elevator mirrors starboard"), Orion->GetRecoveryElevatorStop(2).Equals(
        FVector(RecoveryElevator.X, -RecoveryElevator.Y, RecoveryElevator.Z), 0.01));
    bool bHasWhiteLens = false;
    bool bHasLandingFloor = false;
    for (int32 Slot = 0; Slot < PortBay->GetNumMaterials(); ++Slot)
    {
        if (const auto* Material = PortBay->GetMaterial(Slot))
        {
            bHasWhiteLens |= Material->GetFName() == FName(TEXT("M_RecoveryCeilingWhiteLens"));
            bHasLandingFloor |= Material->GetFName() == FName(TEXT("M_RecoveryLandingGraphite"));
        }
    }
    TestTrue(TEXT("Port shell retains the ceiling lights and landing floor"), bHasWhiteLens && bHasLandingFloor);
    for (const TCHAR* Side : {TEXT("Port"), TEXT("Starboard")})
    {
        UStaticMeshComponent* Frame = FindMesh(*(FString(Side) + TEXT("RecoveryShutterFrame")));
        UStaticMeshComponent* Leaf = FCString::Strcmp(Side, TEXT("Port")) == 0 ? PortDoor : RecoveryDoor;
        if (!TestNotNull(TEXT("Recovery shutter has a fixed frame"), Frame) ||
            !TestNotNull(TEXT("Recovery frame mesh"), Frame->GetStaticMesh().Get()))
            return false;
        TestTrue(TEXT("Frame and shutter share the hull pivot"), Frame->GetAttachParent() == Leaf->GetAttachParent());
        TestTrue(TEXT("Recovery frame has walking collision"), Frame->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
        const FBox Bounds = Leaf->GetStaticMesh()->GetBoundingBox().TransformBy(Leaf->GetRelativeTransform());
        const FVector Origin = Frame->GetRelativeLocation();
        const FVector Scale = Frame->GetRelativeScale3D();
        TestTrue(TEXT("Closed leaf covers both jambs and the header"),
            Bounds.Min.X < Origin.X - 3000.0 * Scale.X && Bounds.Max.X > Origin.X + 3000.0 * Scale.X &&
            Bounds.Min.Z < Origin.Z && Bounds.Max.Z > Origin.Z + 1920.0 * Scale.Z);
    }
    const FVector ClosedPortDoor = PortDoor->GetRelativeLocation();
    Orion->SetRecoveryTransferDoors(2, 1.0f);
    TestTrue(TEXT("Port door opens independently"), PortDoor->GetRelativeLocation().Z < ClosedPortDoor.Z &&
        RecoveryDoor->GetRelativeLocation().Equals(ClosedRecoveryDoor));
    Orion->SetRecoveryTransferDoors(2, 0.0f);
    TestEqual(TEXT("Port door returns to its closed position"), PortDoor->GetRelativeLocation(), ClosedPortDoor);
    FVector PortEye, PortTarget, PortUp;
    FVector StarboardEye, StarboardTarget, StarboardUp;
    TestTrue(TEXT("Both recovery cameras are available"),
        Orion->GetRecoveryCamera(2, PortEye, PortTarget, PortUp) &&
        Orion->GetRecoveryCamera(3, StarboardEye, StarboardTarget, StarboardUp));
    for (const FVector Offset : {PortEye - PortTarget, StarboardEye - StarboardTarget})
    {
        const FVector Local = Orion->GetActorQuat().UnrotateVector(Offset) / Orion->GetPresentationUnitsPerMeter();
        TestTrue(TEXT("Recovery chase stays on axis and clears shutter before closure"),
            Local.Equals(FVector(-24., 0., 5.), .01));
    }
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
        StagedEye.Y > 606.0 && StagedEye.Y < StagedTarget.Y && StagedEye.Z > StagedTarget.Z);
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
    const auto* Table = LoadObject<UDataTable>(nullptr, TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
    if (!TestNotNull(TEXT("Ship table"),Table)) return false;
    const auto* Hull = Table->FindRow<FShipDesign>(TEXT("Orion"),TEXT("Recovery"));
    if (!TestTrue(TEXT("Orion recovery lanes exist"), Hull && Hull->FlightDeck.Num()>=4)) return false;
    Camera CarrierFrame;
    for (int32 Lane : {2,3})
    {
        const auto& RecoveryDeck = Hull->FlightDeck[Lane];
        const FVector Hold = Orion->GetRecoveryDoorStop(Lane);
        TestTrue(TEXT("Final on shutter axis"), FMath::IsNearlyEqual(RecoveryDeck.EndPoint.X, Hold.Y, .01));
        TestTrue(TEXT("Stop before tug hold"), RecoveryDeck.EndPoint.Z < Hold.X - 30.);
        for (int32 Metres=0; Metres<=450; ++Metres)
        {
            const FVector Local = FMath::Lerp(RecoveryDeck.EndPoint, RecoveryDeck.StartPoint,
                double(Metres)/(RecoveryDeck.EndPoint.Z-RecoveryDeck.StartPoint.Z));
            Camera Pose;
            Pose.Clone(CarrierFrame);
            Pose.MoveTo(CarrierFrame.Pos()+CarrierFrame.vrt()*Local.X+CarrierFrame.vup()*Local.Y+CarrierFrame.vpn()*Local.Z);
            const int32 RecoveryHit = Orion->QueryNativeHullOverlap(CarrierFrame,*Falcon,Pose);
            if (RecoveryHit!=0)
            {
                AddError(FString::Printf(TEXT("Lane %d overlap query %d at %s"),Lane,RecoveryHit,*Local.ToString()));
                break;
            }
        }
    }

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
