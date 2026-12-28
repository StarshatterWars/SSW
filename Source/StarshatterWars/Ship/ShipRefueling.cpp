#include "ShipRefueling.h"
#include "../Mission/AirfieldOperations.h"
#include "EconomyRuntime.h"
#include "Engine/GameInstance.h"
#include "FlightDeck.h"
#include "Power.h"
#include "Ship.h"
#include "ShipActor.h"
#include "ShipDesign.h"
#include "Sim.h"
#include "SimDataEvents.h"
#include "StarshatterPlayerSubsystem.h"

namespace
{
constexpr double HoseReach = 120.0;
constexpr double MaxRelativeSpeed = 2.0;

FName DesignId(const Ship& Craft)
{
    return Craft.Design() ? FName(UTF8_TO_TCHAR(Craft.Design()->name)) : NAME_None;
}

EShipFuelService ServiceFor(const Ship& Craft)
{
    return Craft.IsDropship() || Craft.GetClassification() == CLASSIFICATION::SWACS ?
        EShipFuelService::Aviation : EShipFuelService::Propulsion;
}

double BunkerCapacity(const Ship& Supplier, EShipFuelService Service)
{
    const FName Design = DesignId(Supplier);
    if (Service == EShipFuelService::Aviation)
    {
        if (Design == TEXT("Orion")) return 180.0;
        if (Design == TEXT("IM1906")) return 6000.0;
    }
    return Service == EShipFuelService::Propulsion && Design == TEXT("IM1912") ? 7200.0 : 0.0;
}

FName Bunker(FEconomyState& State, const Ship& Supplier, EShipFuelService Service)
{
    const double Capacity = BunkerCapacity(Supplier, Service);
    if (Capacity <= 0.0) return NAME_None;
    // Flight-deck service stock has its own inventory, like the ordnance magazine.
    // Key by named hull so transit and a fresh mission instance keep the same stock.
    const FName Key(*FString::Printf(TEXT("Fuel/Service/%d/%d/%s"), int32(Service), Supplier.GetIFF(), UTF8_TO_TCHAR(Supplier.GetName())));
    if (State.Inventories.Contains(Key)) return Key;
    if (State.InitializedMarkets.Contains(Key)) return NAME_None;
    if (!FEconomyLedger::CreateInventory(State, Key, FEconomyRuntime::IndustryOwner(), NAME_None, Capacity))
        return NAME_None;
    const double Initial = DesignId(Supplier) == TEXT("Orion") ? .8 * Capacity : Capacity;
    if (!FEconomyLedger::Deposit(State, Key, AShipActor::FuelPortCargoItem(Service), Initial, 1.0))
    {
        State.Inventories.Remove(Key);
        return NAME_None;
    }
    State.InitializedMarkets.Add(Key);
    return Key;
}

bool FriendlyPair(const Ship& Supplier, const Ship& Craft)
{
    return &Supplier != &Craft && Supplier.GetRegion() && Supplier.GetRegion() == Craft.GetRegion() &&
        Supplier.GetIFF() == Craft.GetIFF() && !Supplier.IsHostileTo(&Craft) && !Craft.IsHostileTo(&Supplier) &&
        !Supplier.IsDead() && !Supplier.IsDying() && !Craft.IsDead() && !Craft.IsDying() &&
        !Supplier.InTransition() && !Craft.InTransition() && !Supplier.HasNetworkPilot() && !Craft.HasNetworkPilot();
}

bool OnDeck(const Ship& Craft, const Ship& Base)
{
    return Craft.GetDock() && Craft.GetDock()->GetCarrier() == &Base &&
        Craft.GetFlightPhase() >= EOPSMode::DOCKED && Craft.GetFlightPhase() <= EOPSMode::LOCKED;
}

FText CouplingError(const Ship& Supplier, const Ship& Craft, EShipFuelService Service)
{
    if (Supplier.GetFlightPhase() != EOPSMode::ACTIVE || Craft.GetFlightPhase() != EOPSMode::ACTIVE ||
        Supplier.IsAirborne() || Craft.IsAirborne())
        return INVTEXT("Both ships must be underway in space.");
    if ((Supplier.GetVelocity() - Craft.GetVelocity()).SizeSquared() > FMath::Square(MaxRelativeSpeed))
        return INVTEXT("Match the other ship's velocity before connecting the fuel hose.");
    const auto* Source = Supplier.GetNativePresentation();
    const auto* Target = Craft.GetNativePresentation();
    FVector From, To, FromAxis, ToAxis;
    if (!Source || !Target || !Source->GetFuelPort(Service, Supplier.GetCam(), From, FromAxis) ||
        !Target->GetFuelPort(Service, Craft.GetCam(), To, ToAxis))
        return INVTEXT("Compatible fuel ports are unavailable on these hulls.");
    const FVector Span = To - From;
    const FVector Hose = Span.GetSafeNormal();
    if (Span.SizeSquared() > FMath::Square(HoseReach) || FVector::DotProduct(Hose, FromAxis) < .5 ||
        FVector::DotProduct(-Hose, ToAxis) < .5)
        return FText::Format(INVTEXT("Face the ports toward each other within {0} m. Current separation: {1} m."),
            FText::AsNumber(HoseReach), FText::AsNumber(FMath::RoundToInt(Span.Size())));
    return FText::GetEmpty();
}

double Refuel(FEconomyState& State, const Ship& Supplier, Ship& Craft)
{
    auto* Tank = Craft.GetPrimaryFuelSource();
    if (!Tank || Tank->GetCapacity() >= 100.0) return 0.0;
    const auto Service = ServiceFor(Craft);
    const FName Source = Bunker(State, Supplier, Service);
    if (Source.IsNone()) return 0.0;
    double Percent = Tank->GetCapacity();
    const double Tonnes = ShipRefueling::FillTank(State, Source, AShipActor::FuelPortCargoItem(Service), ShipRefueling::TankTonnes(Craft), Percent);
    if (Tonnes > 0.0) Tank->SetCapacity(Percent);
    return Tonnes;
}

}

double ShipRefueling::TankTonnes(const Ship& Craft)
{
    if (!Craft.GetPrimaryFuelSource() || !Craft.Design() || !FMath::IsFinite(Craft.Design()->mass) || Craft.Design()->mass <= 0.0)
        return 0.0;
    // Starting balance until hull-specific tank sizes are authored.
    return FMath::Max(.05, Craft.Design()->mass * (ServiceFor(Craft) == EShipFuelService::Aviation ? .02 : .01));
}

FText ShipRefueling::FuelUse(const Ship& Craft)
{
    const auto* Tank = Craft.GetPrimaryFuelSource();
    if (!Tank) return FText::GetEmpty();
    const double Tonnes = TankTonnes(Craft);
    const FText Fuel = ServiceFor(Craft) == EShipFuelService::Aviation ? INVTEXT("Thruster propellant") : INVTEXT("Fusion propellant");
    return FText::Format(INVTEXT("{0}   {1}%\n{2} t/h"), Fuel, FText::AsNumber(Tank->GetCharge()),
        FText::AsNumber(Tonnes * Tank->GetFuelUsePerHour() / 100.0));
}

double ShipRefueling::FillTank(FEconomyState& State, FName Store, FName Item, double Capacity, double& Percent)
{
    if (!FMath::IsFinite(Capacity) || Capacity <= 0.0 || !FMath::IsFinite(Percent) || Percent < 0.0 || Percent >= 100.0)
        return 0.0;
    const double Need = Capacity * (100.0 - Percent) / 100.0;
    const double Tonnes = FMath::Min(Need, FEconomyLedger::Available(State, Store, Item));
    if (Tonnes <= UE_SMALL_NUMBER || !FEconomyLedger::Withdraw(State, FEconomyRuntime::IndustryOwner(), Store, Item, Tonnes))
        return 0.0;
    Percent = Tonnes >= Need ? 100.0 : Percent + Tonnes * 100.0 / Capacity;
    return Tonnes;
}

double ShipRefueling::PrepareFighter(Ship& Carrier, Ship& Fighter)
{
    auto* Simulation = Sim::GetSim();
    if (!Simulation || !Simulation->HasSimulationAuthority() || ServiceFor(Fighter) != EShipFuelService::Aviation ||
        AirfieldOperations::Denial(Carrier,Fighter.GetIFF(),true,false) ||
        !FriendlyPair(Carrier, Fighter) || !OnDeck(Fighter, Carrier))
        return 0.0;
    auto& State = Simulation->GetEconomy();
    FScopedSimDataChangeBatch Batch(State);
    auto* Tank = Fighter.GetPrimaryFuelSource();
    const bool bWasDry = Tank && Tank->GetCapacity() <= UE_SMALL_NUMBER;
    const double FuelTaken = Refuel(State, Carrier, Fighter);
    if (FuelTaken > 0.0 && bWasDry) Tank->SetPowerOn();
    return FuelTaken;
}

FText ShipRefueling::Request(UGameInstance* Instance, bool bReplenishAviation)
{
    auto* Simulation = Sim::GetSim();
    auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    auto* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!Players || !Pilot || !Simulation->HasSimulationAuthority() || Simulation->IsNetworked())
        return INVTEXT("Refueling requires an active solo flight.");
    auto* Base = Pilot->GetCarrier();
    const bool bDocked = !bReplenishAviation && Base && OnDeck(*Pilot, *Base);
    SimObject* Contact = Pilot->GetTarget();
    auto* Other = bDocked ? Base : Contact && Contact->GetType() == ESimObject::SHIP ? static_cast<Ship*>(Contact) : nullptr;
    if (!Other || !FriendlyPair(*Pilot, *Other))
        return INVTEXT("Dock at a fuel supplier or select a friendly ship in the same sector.");
    const auto Requested = bReplenishAviation ? EShipFuelService::Aviation : ServiceFor(*Pilot);
    const bool bSupplying = !bDocked && (bReplenishAviation ? DesignId(*Pilot) == TEXT("IM1906") :
        BunkerCapacity(*Other, Requested) <= 0.0);
    auto* Supplier = bSupplying ? Pilot : Other;
    auto* Craft = bSupplying ? Other : Pilot;
    if (const auto* Reason=AirfieldOperations::Denial(*Supplier,Craft->GetIFF(),true,false))
        return FText::FromString(Reason);
    const auto Service = bReplenishAviation ? Requested : ServiceFor(*Craft);
    if (BunkerCapacity(*Supplier, Service) <= 0.0 || (bReplenishAviation && DesignId(*Craft) != TEXT("Orion")))
        return INVTEXT("These ships have no compatible supply for the requested service.");
    if (!bDocked)
        if (const FText Error = CouplingError(*Supplier, *Craft, Service); !Error.IsEmpty()) return Error;
    auto* Tank = Craft->GetPrimaryFuelSource();
    if (!bReplenishAviation && (!Tank || Tank->GetCapacity() >= 100.0))
        return Tank ? INVTEXT("The receiving tank is full.") : INVTEXT("There is no compatible receiving tank.");
    const double OldCharge = Tank ? Tank->GetCapacity() : 0.0;
    auto& Player = Players->GetMutablePlayerInfo();
    const auto Before = Player;
    auto& State = Player.Economy;
    FScopedSimDataChangeBatch Batch(State);
    double Tonnes = 0.0;
    if (bReplenishAviation)
    {
        const FName From = Bunker(State, *Supplier, Service);
        const FName To = Bunker(State, *Craft, Service);
        const FName Item = AShipActor::FuelPortCargoItem(Service);
        if (const auto* Store = State.Inventories.Find(To); Store && !From.IsNone())
        {
            const double Amount = FMath::Min(FEconomyLedger::Available(State, From, Item), Store->CapacityTonnes - FEconomyLedger::Used(*Store));
            if (Amount > UE_SMALL_NUMBER && FEconomyLedger::Transfer(State, FEconomyRuntime::IndustryOwner(), From, To, Item, Amount))
                Tonnes = Amount;
        }
    }
    else Tonnes = Refuel(State, *Supplier, *Craft);

    if (Tonnes > 0.0 && Players->SaveActivePlayerProgress())
        return FText::Format(INVTEXT("{0} t transferred to {1}."), FText::AsNumber(Tonnes), FText::FromString(UTF8_TO_TCHAR(Craft->GetName())));
    Player = Before;
    if (Tank) Tank->SetCapacity(OldCharge);
    return Tonnes > 0.0 ? INVTEXT("Refueling could not be saved. Fuel and stock were restored.") :
        INVTEXT("No fuel transferred. Check unreserved stock and receiving tank space.");
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShipFuelLedgerTest, "Starshatter.Ships.Refueling.ReservedAndPartialStock",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FShipFuelLedgerTest::RunTest(const FString&)
{
    FEconomyState State;
    const FName BunkerId(TEXT("Test fuel bunker"));
    const FName Owner = FEconomyRuntime::IndustryOwner();
    const FName Aviation = AShipActor::FuelPortCargoItem(EShipFuelService::Aviation);
    const FName Propulsion = AShipActor::FuelPortCargoItem(EShipFuelService::Propulsion);
    FEconomyLedger::CreateInventory(State, BunkerId, Owner, NAME_None, 25.0);
    FEconomyLedger::Deposit(State, BunkerId, Aviation, 6.0, 1.0);
    FEconomyLedger::Deposit(State, BunkerId, Propulsion, 9.0, 1.0);
    const FGuid Reserved = FEconomyLedger::Reserve(State, Owner, BunkerId, Aviation, 2.0);
    TestTrue(TEXT("Protected stock booked"), Reserved.IsValid());
    double Percent = 20.0;
    TestEqual(TEXT("Partial refuel uses only unreserved fuel"), ShipRefueling::FillTank(State, BunkerId, Aviation, 10.0, Percent), 4.0);
    TestEqual(TEXT("Tank gains only the transferred mass"), Percent, 60.0);
    TestEqual(TEXT("Retry cannot use reserved fuel"), ShipRefueling::FillTank(State, BunkerId, Aviation, 10.0, Percent), 0.0);
    TestEqual(TEXT("Aviation transfer leaves fusion reserves intact"), FEconomyLedger::Quantity(State, BunkerId, Propulsion), 9.0);
    FEconomyLedger::Release(State, Owner, Reserved);
    FEconomyLedger::Deposit(State, BunkerId, Aviation, 8.0, 1.0);
    TestEqual(TEXT("Top-off caps the tank"), ShipRefueling::FillTank(State, BunkerId, Aviation, 10.0, Percent), 4.0);
    TestEqual(TEXT("Full tank stays at one hundred percent"), Percent, 100.0);
    TestEqual(TEXT("Full tank retry does not debit stock"), ShipRefueling::FillTank(State, BunkerId, Aviation, 10.0, Percent), 0.0);
    TestEqual(TEXT("Remaining cargo matches both debits"), FEconomyLedger::Quantity(State, BunkerId, Aviation), 6.0);
    return true;
}
#endif
