#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DragonShipActor.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FlightDeck.h"
#include "FlightFacilityCatalog.h"
#include "GameStructs_System.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "ShipVisualCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonRecoveryBayTest, "Starshatter.Presentation.Dragon.AngledRecoveryBay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonRecoveryBayTest::RunTest(const FString&)
{
    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    UClass* DragonClass = ShipVisualCatalog::Resolve(TEXT("Dragon"), TEXT("Dragon"));
    if (!TestNotNull(TEXT("Dragon-class carrier Blueprint"), DragonClass))
        return false;

    auto* Dragon = World->SpawnActor<ADragonShipActor>(DragonClass, FVector(2000.0, 1000.0, -300.0),
        FRotator(18.0, 75.0, 11.0));
    if (!TestNotNull(TEXT("Dragon-class carrier"), Dragon))
        return false;
    TestFalse(TEXT("Bow deck remains launch-only"), Dragon->HasRecoveryBay(0));
    TestFalse(TEXT("Second deck remains launch-only"), Dragon->HasRecoveryBay(1));
    TestTrue(TEXT("Deck 3 owns the angled recovery bay"), Dragon->HasRecoveryBay(2));

    const auto FindPart = [Dragon](FName Name)
    {
        return Cast<UStaticMeshComponent>(Dragon->GetDefaultSubobjectByName(Name));
    };
    auto* Shutter = FindPart(TEXT("RecoveryShutter"));
    auto* Frame = FindPart(TEXT("RecoveryShutterFrame"));
    auto* Elevator = FindPart(TEXT("FlightElevator"));
    const auto* Light = Cast<UPointLightComponent>(Dragon->GetDefaultSubobjectByName(TEXT("RecoveryLight0")));
    if (!TestNotNull(TEXT("Shutter"), Shutter) || !TestNotNull(TEXT("Frame"), Frame) ||
        !TestNotNull(TEXT("Elevator"), Elevator) || !TestNotNull(TEXT("Recovery light"), Light) ||
        !TestNotNull(TEXT("Shutter mesh"), Shutter->GetStaticMesh().Get()) ||
        !TestNotNull(TEXT("Frame mesh"), Frame->GetStaticMesh().Get()) ||
        !TestNotNull(TEXT("Elevator mesh"), Elevator->GetStaticMesh().Get()))
        return false;

    TestEqual(TEXT("Uses Orion's recovery frame"), Frame->GetStaticMesh()->GetFName(),
        FName(TEXT("SM_OrionRecoveryShutterBulkhead")));
    TestEqual(TEXT("Uses Orion's starboard shutter"), Shutter->GetStaticMesh()->GetFName(),
        FName(TEXT("SM_OrionLaunchTransfer_Starboard")));
    const FVector Hold = Dragon->GetRecoveryDoorStop(2);
    const FVector Park = Dragon->GetRecoveryElevatorStop(2);
    const FVector TaxiHeading = (Park - Hold).GetSafeNormal();
    FShipFlightDeck Deck;
    if (!TestTrue(TEXT("Native Dragon recovery route is configured"),
        FlightFacilityCatalog::ResolveDeck(TEXT("Dragon"), 2, Deck) && Deck.bRecoveryDeck))
        return false;
    const FVector End(Deck.EndPoint.Z, Deck.EndPoint.X, Deck.EndPoint.Y);
    const FVector Start(Deck.StartPoint.Z, Deck.StartPoint.X, Deck.StartPoint.Y);
    TestTrue(TEXT("The shutter stop is aligned to the authored runway"),
        FVector::Dist2D(Hold, End + TaxiHeading * 12.0) < 0.1);
    const FVector FinalApproach = (End - Start).GetSafeNormal2D();
    TestTrue(TEXT("Taxi follows the angled recovery runway"),
        TaxiHeading.Equals(FinalApproach, 0.001));

    const FVector FrameCenter = Dragon->GetSimulationPartTransform(*Frame).GetLocation();
    TestTrue(TEXT("Hold and elevator bracket the shutter"), ((FrameCenter - Hold) | TaxiHeading) > 70.0 &&
        ((Park - FrameCenter) | TaxiHeading) > 70.0);
    const FTransform Platform = Dragon->GetSimulationPartTransform(*Elevator);
    const FVector LiftSurface = Platform.TransformPosition(FVector(0.0, 0.0,
        Elevator->GetStaticMesh()->GetBoundingBox().Max.Z));
    TestTrue(TEXT("Taxi parks at the center of the flight elevator"), Park.Equals(LiftSurface, 0.02));

    const FVector Closed = Shutter->GetRelativeLocation();
    TestFalse(TEXT("Recovery light starts inactive"), Light->IsVisible());
    Dragon->SetRecoveryTransferDoors(2, 1.0f);
    const FBox OpenBounds = Shutter->GetStaticMesh()->GetBoundingBox().TransformBy(Shutter->GetRelativeTransform());
    TestTrue(TEXT("Open shutter retracts below the runway"), OpenBounds.Max.Z < 0.0);
    TestTrue(TEXT("Recovery transfer activates the light"), Light->IsVisible());
    Dragon->CloseRecoveryTransferDoor(2);
    TestTrue(TEXT("Clearing the slot closes the shutter"), Shutter->GetRelativeLocation().Equals(Closed, 0.001));
    TestFalse(TEXT("Clearing the slot disables the light"), Light->IsVisible());

    ShipDesign FighterDesign;
    FighterDesign.type = static_cast<int>(CLASSIFICATION::FIGHTER);
    FighterDesign.integrity = 100.0f;
    FighterDesign.scale = 1.0f;
    Ship Carrier("Manticore", "", &FighterDesign, 2, 0, nullptr, false);
    Ship Fighter("Iron One", "", &FighterDesign, 2, 0, nullptr, false);
    ON_SCOPE_EXIT { Carrier.BindNativePresentation(nullptr); };
    Carrier.BindNativePresentation(Dragon);
    FlightDeck Recovery;
    Recovery.SetCarrier(&Carrier);
    Recovery.SetIndex(2);
    Recovery.SetRecoveryDeck();
    Recovery.SetStartPoint(Deck.StartPoint);
    Recovery.SetEndPoint(Deck.EndPoint);
    Recovery.SetAzimuth(Deck.AzimuthRadians);
    Recovery.AddSlot(Deck.EndPoint, static_cast<uint32>(CLASSIFICATION::FIGHTER));
    Recovery.Orient(&Carrier);
    Fighter.MoveTo(Recovery.EndPoint());
    Fighter.SetFlightPhase(EOPSMode::ACTIVE);
    auto* Clearance = new InboundSlot(&Fighter, &Recovery, 0, 0);
    Recovery.Inbound(Clearance);
    Clearance->Clear();
    if (!TestTrue(TEXT("Raptor enters the normal recovery transfer"), Recovery.Dock(&Fighter)))
        return false;

    const Camera& CarrierFrame = Carrier.GetCam();
    const FVector ParkWorld = Carrier.GetLocation() +
        CarrierFrame.vpn() * Park.X + CarrierFrame.vrt() * Park.Y + CarrierFrame.vup() * Park.Z;
    bool bDoorOpened = false;
    bool bParkedBeforeStow = false;
    for (int32 Tick = 0; Tick < 1000 && Fighter.GetFlightPhase() == EOPSMode::DOCKING; ++Tick)
    {
        Recovery.ExecFrame(0.05);
        bDoorOpened |= Shutter->GetRelativeLocation().Z < Closed.Z - 60.0;
        bParkedBeforeStow |= Fighter.GetFlightPhase() == EOPSMode::DOCKING &&
            Fighter.GetLocation().Equals(ParkWorld, 0.1);
    }
    TestTrue(TEXT("Recovery opens the shutter before taxi"), bDoorOpened);
    TestTrue(TEXT("Fighter waits on the elevator before stow"), bParkedBeforeStow);
    TestTrue(TEXT("Recovery releases the slot after cycling the shutter"),
        Fighter.GetFlightPhase() == EOPSMode::DOCKED && Recovery.GetShip(0) == nullptr && !Light->IsVisible());
    return true;
}

#endif
