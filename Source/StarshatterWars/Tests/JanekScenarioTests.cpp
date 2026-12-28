#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "../Mission/JanekOperations.h"
#include "../Mission/JanekDeparture.h"
#include "ShipDesign.h"
#include "Computer.h"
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
#include "WeaponDesignRegistry.h"



namespace JanekOperations
{
template<class T> static T Reload(T Original)
{
    TArray<uint8> Bytes;
    FMemoryWriter Out(Bytes);
    Out << Original;
    Out.Close();
    FMemoryReader In(Bytes);
    T Loaded{};
    In << Loaded;
    return Loaded;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekRelayScenario,"Starshatter.Janek.Scenarios.Relay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJanekRelayScenario::RunTest(const FString&)
{
    using namespace JanekOperations;
    for (int32 Side : {1,2})
    {
        ShipDesign Hull;
        Hull.type=int(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
        Ship Scout("Scout","",&Hull,Side,0,nullptr,false);
        Computer Radio(EComputerType::COMMUNICATIONS,"Relay");
        Scout.GetComputers().append(&Radio);
        Scout.SetEMCON(1);
        const bool Silent=Scout.CanShareTracks();
        Scout.SetEMCON(3);
        const bool Online=Scout.CanShareTracks();
        Radio.SetPowerOff();
        const bool Offline=Scout.CanShareTracks();
        Scout.GetComputers().clear();
        TestTrue(TEXT("Actual ship link and emission state"),!Silent && Online && !Offline);
        FCoverage Coverage{Side};
        TestTrue(TEXT("Relay detects contact"),Coverage.Report(0,1.,true));
        Coverage.SetRelay(false);
        TestFalse(TEXT("Loss immediately stales reports"),Coverage.Fresh(1.,10.));
        FPatrol Flights[]={{1,3-Side,1,true,true,true},{2,Side,2,true,true,Silent},
            {3,Side,3,true,true,Offline},{4,Side,4,true,false,true},{5,Side,5,false,true,true},
            {7,Side,40,true,true,Online},{6,Side,20,true,true,Online}};
        Coverage.Assign(Flights);
        TestEqual(TEXT("Nearest eligible patrol"),Coverage.Assigned,6);
        TestFalse(TEXT("No coverage by assignment alone"),Coverage.Report(6,2.,false));
        TestFalse(TEXT("Silent reports rejected"),Coverage.Report(2,2.,true));
        TestTrue(TEXT("Patrol detects contact"),Coverage.Report(6,3.,true) && Coverage.Fresh(4.,5.));
        TestFalse(TEXT("Reports expire at deadline"),Coverage.Fresh(8.,5.));
        Flights[6].CanShare=false;
        Coverage.Assign(Flights);
        TestEqual(TEXT("Relief takes over"),Coverage.Assigned,7);
        TestFalse(TEXT("Old flight released"),Coverage.Report(6,9.,true));
        TestTrue(TEXT("Relief requires new detection"),!Coverage.Fresh(9.,10.) && Coverage.Report(7,9.,true));
        Coverage.SetRelay(true);
        TestTrue(TEXT("Relay return releases patrol"),!Coverage.Assigned && !Coverage.Fresh(10.,10.));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekEscortScenario,"Starshatter.Janek.Scenarios.Escort",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJanekEscortScenario::RunTest(const FString&)
{
    using namespace JanekOperations;
    for (int32 Side : {1,2})
    {
        FConsignment C{104,Side,TEXT("Janek Station"),1000,120.};
        TestEqual(TEXT("Reject other shipment"),C.Receive(105,Side,C.Destination,500,60.),0);
        TestEqual(TEXT("Reject other faction"),C.Receive(104,3-Side,C.Destination,500,60.),0);
        TestEqual(TEXT("Reject wrong port"),C.Receive(104,Side,TEXT("Orbit"),500,60.),0);
        int32 Stock=C.Receive(104,Side,C.Destination,250,60.);
        C=Reload(C);
        Stock+=C.Receive(104,Side,TEXT("Janek Station"),250,60.);
        Stock+=C.Receive(104,Side,C.Destination,1001,65.);
        TestTrue(TEXT("No repeat stock or score"),Stock==250 && C.CreditedKg==250);
        Stock+=C.Receive(104,Side,C.Destination,500,120.);
        Stock+=C.Receive(104,Side,C.Destination,700,121.);
        Stock+=C.Receive(104,Side,C.Destination,900,119.);
        TestTrue(TEXT("Late stock earns no credit"),Stock==700 && C.CreditedKg==500);
        auto Alternate=C;
        C.Close(false);
        Alternate.Close(true);
        C=Reload(C);
        TestTrue(TEXT("Separate lost and diverted cargo"),C.LostKg==300 && !C.DivertedKg &&
            Alternate.DivertedKg==300 && !Alternate.LostKg);
        TestEqual(TEXT("Closed shipment cannot unload again"),C.Receive(104,Side,C.Destination,1000,130.),0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekFieldScenario,"Starshatter.Janek.Scenarios.Capture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJanekFieldScenario::RunTest(const FString&)
{
    using namespace JanekOperations;
    for (int32 Side : {1,2})
    {
        FJanekAirfield Field{3-Side};
        for (auto Part : {EFacility::Runway,EFacility::Power,EFacility::Fuel,EFacility::Magazine}) Field.Disable(Part);
        Field.Capture(Side);
        Field.Repair(3-Side,EFacility::Runway);
        Field=Reload(Field);
        TestTrue(TEXT("Capture preserves all damage"),Field.Owner==Side && Field.Damage==15);
        Field.Repair(Side,EFacility::Runway);
        TestNotNull(TEXT("Power still required"),Field.Restriction(Side,false,false));
        Field.Repair(Side,EFacility::Power);
        TestNull(TEXT("Pre-serviced sortie allowed"),Field.Restriction(Side,false,false));
        TestNotNull(TEXT("Refuel blocked"),Field.Restriction(Side,true,false));
        Field.Repair(Side,EFacility::Fuel);
        Field=Reload(Field);
        TestNull(TEXT("Fuel restored independently"),Field.Restriction(Side,true,false));
        TestNotNull(TEXT("Magazine still closed"),Field.Restriction(Side,true,true));
        Field.Repair(Side,EFacility::Magazine);
        TestNull(TEXT("Fully serviced launch"),Field.Restriction(Side,true,true));
        TestNotNull(TEXT("Previous owner denied"),Field.Restriction(3-Side,false,false));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekTowSurvey,"Starshatter.Janek.Scenarios.Aircraft",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FJanekTowSurvey::RunTest(const FString&)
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
    for (const TCHAR* Design : {TEXT("Falcon"),TEXT("Eagle"),TEXT("Thunderbolt"),TEXT("Stormhawk"),
        TEXT("Zodiac"),TEXT("ZodiacAmbulance"),TEXT("Prospector"),TEXT("ZodiacCargo"),TEXT("ZodiacSWACS"),TEXT("CrewShuttle")})
    {
        auto* RuntimeDesign=ShipDesignRegistry::FindLegacy(FName(Design));
        const auto* Row=Designs->FindRow<FShipDesign>(FName(Design),TEXT("Hangar clearance"));
        if (!TestTrue(Design,RuntimeDesign && Row)) continue;
        auto* Class=ShipVisualCatalog::Resolve(Design,Row->Model);
        if (!TestNotNull(Design,Class)) continue;
        auto* Visual=World->SpawnActor<AShipActor>(Class);
        if (!TestTrue(Design,Visual && Visual->HullMesh && Visual->HullMesh->GetStaticMesh())) continue;
        Ship Craft("Tow survey","",RuntimeDesign,1,0,nullptr,false);
        Visual->BindRuntimeShip(&Craft);
        const FVector Dimensions=Visual->HullMesh->GetStaticMesh()->GetBoundingBox()
            .TransformBy(Visual->GetSimulationPartTransform(*Visual->HullMesh)).GetSize();
        Visual->BindRuntimeShip(nullptr);
        TestTrue(Design,!Dimensions.ContainsNaN() && Dimensions.GetMin()>0.);
        const auto Route=JanekOperations::FDepartureRoute::Select(Dimensions);
        if (TestTrue(Design,Route.IsSet()))
        {
            TestTrue(TEXT("Door width clears span"),Route->LaneWidth>Dimensions.Y);
            TestTrue(TEXT("Roof clears bare hull"),Route->Height>Dimensions.Z);
            TestTrue(TEXT("Starts in shelter"),Route->TowPosition(0.).Equals(Route->Stand));
            TestTrue(TEXT("Stops on tarmac"),Route->TowPosition(1.).Equals(Route->Boarding));
            for (double StripY:{-40.,120.})
            {
                JanekOperations::FTaxiLane Lane;
                const FVector Spot(-480.,StripY,0.);
                Lane.Build(Route->Boarding,Spot,{0.,-1.,0.});
                FVector P=Route->Boarding,H;
                bool Done=false,Continuous=true;
                for(int I=0;I<2500 && !Done;++I)
                {
                    const FVector Previous=P;
                    Done=Lane.Advance(.05,P,H);
                    Continuous &= (P-Previous).Size()<=.451 && H.IsNormalized();
                }
                TestTrue(TEXT("Auto taxi stays continuous"),Continuous);
                TestTrue(TEXT("Holds at original launch slot"),Done && P.Equals(Spot) && H.Equals(FVector(0.,-1.,0.)) && Lane.Speed==0.);
            }
            JanekOperations::FTaxiLane Return;
            FVector Home(-644.,-1720.,0.),Nose;
            Return.BuildReturn(Home,Route->Boarding);
            bool Stopped=false;
            for (int Tick=0; Tick<6500 && !Stopped; ++Tick)
                Stopped=Return.Advance(.05,Home,Nose);
            TestTrue(TEXT("Stops clear for pickup"),Stopped && Home.Equals(Route->Boarding) && Return.Speed==0.);
            TestTrue(TEXT("Tow ends inside original stand"),Route->TowPosition(0.).Equals(Route->Stand));
            AddInfo(FString::Printf(TEXT("Janek hull %s %s lane %.0f"),Design,*Dimensions.ToString(),Route->LaneWidth));
        }
        Visual->Destroy();
    }
    return true;
}
#endif
