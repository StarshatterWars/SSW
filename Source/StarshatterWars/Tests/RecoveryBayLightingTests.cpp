#include "RecoveryBayLighting.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CarrierFlightDeckComponent.h"
#include "DataLoader.h"
#include "Engine/World.h"
#include "FlightDeck.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "Ship.h"
#include "ShipDesign.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecoveryBayLightingTest, "Starshatter.Presentation.Orion.RecoveryLighting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRecoveryBayLightingTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    ARecoveryBayLighting* Lighting = World->SpawnActor<ARecoveryBayLighting>();
    if (!TestNotNull(TEXT("Recovery lighting actor"), Lighting))
        return false;

    const bool bOwnLoader = !DataLoader::GetLoader();
    if (bOwnLoader)
        DataLoader::Initialize();
    ON_SCOPE_EXIT { if (bOwnLoader) DataLoader::Close(); };

    ShipDesign CarrierDesign;
    CarrierDesign.type = static_cast<int>(CLASSIFICATION::CARRIER);
    CarrierDesign.integrity = 1000;
    ShipDesign AircraftDesign;
    AircraftDesign.type = static_cast<int>(CLASSIFICATION::LCA);
    AircraftDesign.integrity = 1000;
    Ship Carrier("Orion", "", &CarrierDesign, 1, 0, nullptr, false);
    Ship Aircraft("Shuttle", "", &AircraftDesign, 1, 0, nullptr, false);
    FlightDeck Deck;
    Deck.SetRecoveryDeck();
    Deck.SetCarrier(&Carrier);
    Deck.AddSlot(FVector::ZeroVector, static_cast<uint32>(CLASSIFICATION::LCA));

    UCarrierFlightDeckComponent* Component = NewObject<UCarrierFlightDeckComponent>(Lighting);
    Component->SetRecoveryLighting(Lighting);
    Component->BindFlightDeck(&Deck, 0);
    TestFalse(TEXT("Idle deck uses white lights"), Lighting->IsRecoveryActive());

    InboundSlot* Slot = new InboundSlot(&Aircraft, &Deck, 0, 0);
    Deck.Inbound(Slot);
    Component->BindFlightDeck(&Deck, 0);
    TestTrue(TEXT("Assigned inbound aircraft turns the assigned deck red"), Lighting->IsRecoveryActive());

    Aircraft.SetInbound(nullptr);
    Deck.Update(&Aircraft);
    Component->BindFlightDeck(&Deck, 0);
    TestFalse(TEXT("Empty queue restores white lights"), Lighting->IsRecoveryActive());
    Component->BindFlightDeck(nullptr, INDEX_NONE);
    return true;
}
#endif
