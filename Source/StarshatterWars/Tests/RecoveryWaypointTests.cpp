#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Ship.h"
#include "FighterAI.h"
#include "FlightDeck.h"
#include "ShipDesign.h"
#include "SimElement.h"
#include "SimRegion.h"
#include "Instruction.h"

namespace {
class FRecoveryWaypointShip : public Ship {
public:
    explicit FRecoveryWaypointShip(ShipDesign* Design) : Ship("Recovery waypoint fixture", "", Design, 1, 0, nullptr, false) { radius = 100; }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecoveryWaypointTest, "Starshatter.Carrier.Recovery.ProximityKeepsRecoveryOrder",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRecoveryWaypointTest::RunTest(const FString&)
{
    for (EInstruction Action : {EInstruction::RTB, EInstruction::Dock, EInstruction::Vector}) {
        ShipDesign Design;
        SimElement Element("Recovery waypoint fixture", 1);
        SimRegion Region(nullptr, "Recovery waypoint fixture", SimRegion::REAL_SPACE);
        auto* Unit = new FRecoveryWaypointShip(&Design);
        Region.InsertObject(Unit);
        Element.AddShip(Unit);
        Unit->SetElement(&Element);
        auto* Route = new Instruction(&Region, FVector::ZeroVector, Action);
        Element.AddNavPoint(Route, nullptr, false);
        Unit->MoveTo(FVector::ZeroVector);
        Unit->ExecNavFrame(0.1);
        if (Action == EInstruction::Vector)
            TestEqual(TEXT("An ordinary travel leg still completes at the waypoint"), Route->GetStatus(), INSTRUCTION_STATUS::COMPLETE);
        else {
            TestTrue(TEXT("Proximity cannot complete a recovery order"), Route->GetStatus() <= INSTRUCTION_STATUS::ACTIVE);
            TestEqual(TEXT("Recovery order remains available to the landing AI"), Unit->GetNextNavPoint(), Route);
        }
    }
    return true;
}
namespace
{
class FArrivalDeck : public FlightDeck
{
public:
    bool Dock(Ship*) override
    {
        ++DockCalls;
        return true;
    }
    int32 DockCalls = 0;
};

class FArrivalDirector : public FighterAI
{
public:
    FArrivalDirector(Ship& Fighter, InboundSlot& Arrival) : FighterAI(&Fighter)
    {
        inbound = &Arrival;
        time_to_dock = 5.0;
    }

    using FighterAI::FlyOrionFinalApproach;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionGuidedArrivalTest, "Starshatter.Carrier.Recovery.OrionGuidedFinal",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionGuidedArrivalTest::RunTest(const FString&)
{
    ShipDesign Design;
    FRecoveryWaypointShip Carrier(&Design);
    FRecoveryWaypointShip Fighter(&Design);
    FArrivalDeck Deck;
    Deck.SetCarrier(&Carrier);
    Deck.SetRecoveryDeck();
    Deck.SetStartPoint(FVector(0.0, 12.0, 100.0));
    Deck.SetEndPoint(FVector(0.0, 0.0, 400.0));
    Deck.Orient(&Carrier);

    const FVector Glide = Deck.StartPoint() - Deck.EndPoint();
    for (int32 Index = 0; Index < 4; ++Index)
    {
        FVector Corners[4];
        if (!TestTrue(TEXT("ILS gate available"), Deck.GetILSHoopCorners(Index, Corners))) return false;
        const FVector Center = (Corners[0]+Corners[1]+Corners[2]+Corners[3]) * .25;
        TestTrue(TEXT("Gate centered on slope"), Center.Equals(Deck.EndPoint()+Glide*((Index+1)*.25), .001));
        for (const FVector& Corner : Corners)
            TestTrue(TEXT("Gate normal follows the approach"), FMath::Abs((Corner-Center) | Glide.GetSafeNormal()) < .001);
    }

    InboundSlot Arrival(&Fighter, &Deck, 0, 0);
    Arrival.Clear();
    Arrival.SetFinal(true);
    Arrival.SetGuidedFinal(true);
    Fighter.SetInbound(&Arrival);
    ON_SCOPE_EXIT { Fighter.SetInbound(nullptr); };

    FlightDeck OtherDeck;
    OtherDeck.SetRecoveryDeck();
    TestTrue(TEXT("Assigned deck retains the guided fighter"), Deck.Recover(&Fighter));
    TestFalse(TEXT("Another deck does not take the guided fighter"), OtherDeck.Recover(&Fighter));

    const FVector Entry(60.0, 15.0, 320.0);
    Camera Pose;
    Pose.LookAt(Entry - Carrier.GetHeading(), Entry, Carrier.GetCam().vup());
    Fighter.CloneCam(Pose);
    const FVector InitialHeading = Fighter.GetHeading();
    FArrivalDirector Director(Fighter, Arrival);
    constexpr double Step = 0.05;
    Director.FlyOrionFinalApproach(Deck, Step);
    TestTrue(TEXT("First finals frame keeps the entry position"), Fighter.GetLocation().Equals(Entry, 0.001));
    TestTrue(TEXT("First finals frame keeps the entry heading"), Fighter.GetHeading().Equals(InitialHeading, 0.001));
    TestEqual(TEXT("No early dock at entry"), Deck.DockCalls, 0);

    double LargestTurn = 0.0;
    for (int32 Frame = 0; Frame < 600 && Deck.DockCalls == 0; ++Frame)
    {
        const FVector Previous = Fighter.GetHeading();
        if (Frame == 60)
        {
            Carrier.MoveTo(FVector(20.0, 10.0, 40.0));
            Deck.Orient(&Carrier);
        }
        Director.FlyOrionFinalApproach(Deck, Step);
        LargestTurn = FMath::Max(LargestTurn,
            FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Previous | Fighter.GetHeading(), -1.0, 1.0))));
    }

    TestTrue(TEXT("Heading remains within the twelve-degree-per-second turn rate"), LargestTurn <= 12.0 * Step + 0.01);
    TestEqual(TEXT("Guidance hands the fighter to the deck once"), Deck.DockCalls, 1);
    TestTrue(TEXT("Fighter reaches the moving deck's endpoint"), Fighter.GetLocation().Equals(Deck.EndPoint(), 0.001));
    TestFalse(TEXT("The deck owns the ship after guidance finishes"), Arrival.IsGuidedFinal());
    return true;
}
#endif
