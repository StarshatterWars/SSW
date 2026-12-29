#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "../Mission/JanekOperations.h"
#include "../Mission/AirfieldOperations.h"
#include "CampaignSave.h"
#include "Sim.h"
#include "MissionEvent.h"
#include "Kismet/GameplayStatics.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "OrbitalRegion.h"
#include "../Mission/JanekDeparture.h"
#include "ShipDesign.h"
#include "Computer.h"
#include "Power.h"
#include "Sensor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DataTable.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "Ship.h"
#include "ShipActor.h"
#include "EagleShipActor.h"
#include "MissileActor.h"
#include "FlightDeck.h"
#include "FlightFacilityCatalog.h"
#include "FighterLandingGearComponent.h"
#include "ShipWeaponMountComponent.h"
#include "WeaponBlueprintResolver.h"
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

    auto* RelayDesign=ShipDesignRegistry::FindLegacy(FName(TEXT("Relay1")));
    if (!TestNotNull(TEXT("Relay1 loaded from flight catalog"),RelayDesign)) return false;
    for (int Side : {1,2})
    {
        Ship Relay("Network relay","",RelayDesign,Side,0,nullptr,false);
        if (!TestTrue(TEXT("Relay has one source, sensor and radio"),
            Relay.GetReactors().size()==1 && Relay.GetSensor() && Relay.GetComputers().size()==1)) return false;
        auto* Source=Relay.GetReactors()[0];
        auto* Radar=Relay.GetSensor();
        auto* Radio=Relay.GetComputers()[0];
        TestTrue(TEXT("Powered instruments on relay bus"),Source->Clients().contains(Radar) &&
            Source->Clients().contains(Radio) && Radio->GetComputerType()==EComputerType::COMMUNICATIONS);
        double Load=0.;
        for (int I=0; I<Source->Clients().size(); ++I) Load+=Source->Clients()[I]->GetRatedDemand();
        AddInfo(FString::Printf(TEXT("Relay1 side %d rated output %.2f demand %.2f range %.0f"),Side,
            Source->GetRatedOutput(),Load,Radar->GetBeamRange()));
        TestTrue(TEXT("Relay power budget and selected sensor range"),Source->GetRatedOutput()>0. &&
            Source->GetRatedOutput()>=Load && Radar->GetBeamRange()>0.);
        Relay.SetEMCON(3);
        TestTrue(TEXT("Operational relay shares at EMCON 3"),Relay.CanShareTracks());
        Radio->SetPowerOff();
        TestFalse(TEXT("Failed relay radio breaks link"),Relay.CanShareTracks());
        Radio->SetPowerOn();
        TestTrue(TEXT("Restored relay radio can share again"),Relay.CanShareTracks());
        Relay.SetEMCON(1);
        TestFalse(TEXT("Silent relay does not share"),Relay.CanShareTracks());
    }

    for (const TCHAR* Key : {TEXT("JanekStation"),TEXT("Airbase1"),TEXT("Airbase2"),
        TEXT("Airbase3"),TEXT("FoothillBase"),TEXT("RadixBase")})
    {
        auto* Design=ShipDesignRegistry::FindLegacy(FName(Key));
        if (!TestNotNull(Key,Design)) continue;
        Ship Base("Runway survey","",Design,2,0,nullptr,false);
        auto* Out=Base.GetFlightDeck(0);
        auto* In=Base.GetFlightDeck(1);
        if (!TestTrue(Key,Base.IsGroundUnit() && Out && In)) continue;
        if (FString(Key)==TEXT("JanekStation"))
        {
            using namespace AirfieldOperations;
            StarSystem System("Janus",FVector::ZeroVector);
            OrbitalRegion Sector(&System,"Janek",0,1,1);
            TUniquePtr<Sim> Owned;
            if (!Sim::GetSim()) Owned=MakeUnique<Sim>(nullptr);
            auto* WorldSim=Sim::GetSim();
            SimRegion Region(WorldSim,&Sector);
            WorldSim->GetRegions().append(&Region);
            Region.GetShips().append(&Base);
            ON_SCOPE_EXIT { Region.GetShips().remove(&Base); WorldSim->GetRegions().remove(&Region); };
            auto Dispatch=[&Base](int Type,int Value,int Side)
            {
                MissionEvent Event;
                Event.SetEvent(Type);
                Event.SetEventShip(Base.GetName());
                Event.SetEventMessage("Airfield");
                const int Params[]={Value,Side};
                Event.SetEventParams(Params,Type==MissionEvent::IFF ? 1 : 2);
                Event.Execute(true);
            };
            Base.SetRegion(&Region);
            ON_SCOPE_EXIT { Base.SetRegion(nullptr); };
            for (int32 Side : {1,2})
            {
                TestFalse(TEXT("Invalid facility mask"),Change(Base,16,0));
                const double HullBefore=Base.GetIntegrity();
                Dispatch(MissionEvent::DAMAGE,15,0);
                TestEqual(TEXT("Facility event preserves hull"),double(Base.GetIntegrity()),HullBefore);
                Dispatch(MissionEvent::IFF,Side,0);
                TestEqual(TEXT("Transfer station control"),Base.GetIFF(),Side);
                TestFalse(TEXT("Enemy repair rejected"),Change(Base,15,3-Side));
                TestNotNull(TEXT("New owner inherits closed strip"),Denial(Base,Side,false,false));
                Dispatch(MissionEvent::DAMAGE,1,Side);
                TestEqual(TEXT("Only runway restored"),int32(Out->FacilityDamage),14);
                TestNotNull(TEXT("Still needs power"),Denial(Base,Side,false,false));
                auto* State=NewObject<UCampaignSave>();
                AirfieldOperations::Save(State->Fleet,Base);
                TArray<uint8> Bytes;
                if(!UGameplayStatics::SaveGameToMemory(State,Bytes))return false;
                auto* Loaded=Cast<UCampaignSave>(UGameplayStatics::LoadGameFromMemory(Bytes));
                if(!TestNotNull(TEXT("Campaign reload"),Loaded))return false;
                Ship Copy("Runway survey","",Design,3-Side,0,nullptr,false);
                Copy.SetRegion(&Region);
                ON_SCOPE_EXIT { Copy.SetRegion(nullptr); };
                Restore(Loaded->Fleet,Copy);
                TestEqual(TEXT("Station owner persists"),Copy.GetIFF(),Side);
                TestTrue(TEXT("Restored power"),Change(Copy,2,Side));
                TestNull(TEXT("Ready aircraft may launch"),Denial(Copy,Side,false,false));
                TestNotNull(TEXT("Fuel still disabled"),Denial(Copy,Side,true,false));
                TestTrue(TEXT("Restore fuel"),Change(Copy,4,Side));
                TestNotNull(TEXT("Magazine still disabled"),Denial(Copy,Side,false,true));
                TestTrue(TEXT("Restore ammunition"),Change(Copy,8,Side));
                TestNull(TEXT("Full service"),Denial(Copy,Side,true,true));
                TestNotNull(TEXT("Former owner blocked"),Denial(Copy,3-Side,false,false));
                Change(Base,15,Side);
            }
        }
        Out->Orient(&Base);
        In->Orient(&Base);
        const auto WorldPoint=[&Base](double X,double Y,double Z) {
            return Base.GetLocation()+Base.GetCam().vrt().GetSafeNormal()*X+
                Base.GetCam().vup().GetSafeNormal()*Y+Base.GetCam().vpn().GetSafeNormal()*Z;
        };
        TestTrue(Key,Out->IsLaunchDeck() && Out->StartPoint().Equals(WorldPoint(0,16,-2320)));
        TestTrue(Key,In->IsRecoveryDeck() && In->EndPoint().Equals(WorldPoint(-44,16,-720)));
        // World runway points are populated only after entering a terrain region.
        const auto* BaseRow=Designs->FindRow<FShipDesign>(FName(Key),TEXT("Ground runway"));
        if (!TestTrue(Key,BaseRow && BaseRow->FlightDeck.Num()==2)) continue;
        auto Approach=BaseRow->FlightDeck[1];
        TestTrue(Key,FlightFacilityCatalog::ResolveDeck(FName(Key),1,Approach) &&
            Approach.RunwayPoints.Num()==2 &&
            Approach.RunwayPoints[0].Equals(FVector(1224,16,-1992)) &&
            Approach.RunwayPoints[1].Equals(FVector(-2764,16,1996)));
    }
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
        // Match the runtime presentation path, including variant catalog scale.
        Visual->SetActorScale3D(FVector(Row->Scale));
        Visual->BindRuntimeShip(&Craft);
        const FVector Dimensions=Visual->HullMesh->GetStaticMesh()->GetBoundingBox()
            .TransformBy(Visual->GetSimulationPartTransform(*Visual->HullMesh)).GetSize();
        if (auto* Eagle=Cast<AEagleShipActor>(Visual))
        {
            TestEqual(TEXT("Eagle cockpit catalog conversion"),Row->CockpitScale,.005f);
            TestEqual(TEXT("Eagle Blueprint cockpit matches catalog"),Eagle->AuthoredCockpitScale,Row->CockpitScale);
            TestTrue(TEXT("Eagle span in flight metres"),FMath::IsNearlyEqual(Dimensions.Y,17.269,.02));
            TestTrue(TEXT("Eagle length in flight metres"),FMath::IsNearlyEqual(Dimensions.X,27.126,.02));
            TArray<FBox> GearSweep;
            for (auto* Gear : TInlineComponentArray<UFighterLandingGearComponent*>(Eagle))
            {
                FBox Sweep(ForceInit);
                for (float Extension : {0.f,1.f})
                {
                    Gear->ApplyDeployment(Extension,true,true);
                    if (auto* Wheel=Gear->GetChildActor())
                        for (auto* Part : TInlineComponentArray<UStaticMeshComponent*>(Wheel))
                            if (Part->GetStaticMesh())
                                Sweep+=Part->GetStaticMesh()->GetBoundingBox().TransformBy(Eagle->GetSimulationPartTransform(*Part));
                }
                AddInfo(FString::Printf(TEXT("Eagle gear %s %s"),*Gear->GetName(),*Sweep.ToString()));
                if (Sweep.IsValid) GearSweep.Add(Sweep);
            }
            TestEqual(TEXT("Eagle animated gear assemblies"),GearSweep.Num(),3);
            TArray<FVector> Rails;
            for (auto* Mount : TInlineComponentArray<UShipWeaponMountComponent*>(Eagle))
            {
                if (!Mount->bLoadoutHardpoint) continue;
                const FVector Center=Eagle->GetSimulationPartTransform(*Mount).GetLocation();
                Rails.Add(Center);
                const FVector Release=Eagle->GetActorTransform().InverseTransformPositionNoScale(Mount->GetMuzzleWorldLocation())
                    /Eagle->GetPresentationUnitsPerMeter();
                AddInfo(FString::Printf(TEXT("Eagle rail %s release %s"),*Center.ToString(),*Release.ToString()));
                TestTrue(TEXT("Release just ahead of rail"),Release.Equals(Center+FVector(2.*Row->Scale,0,0),0.01));
                for (const TCHAR* Type : {TEXT("Javelin"),TEXT("Vector"),TEXT("Harpoon"),TEXT("Hammer")})
                {
                    auto* BP=WeaponBlueprintResolver::Resolve(Type,Type);
                    if (!TestNotNull(Type,BP)) continue;
                    auto* Store=World->SpawnActor<AActor>(BP);
                    if (!TestNotNull(Type,Store)) continue;
                    Store->AttachToComponent(Mount,FAttachmentTransformRules::SnapToTargetIncludingScale);
                    Eagle->FitCarriedStore(*Mount,*Store);
                    bool bFound=false;
                    for (auto* Body : TInlineComponentArray<UStaticMeshComponent*>(Store))
                    {
                        UStaticMesh* Mesh=Body->GetStaticMesh();
                        if (!Mesh || !Mesh->GetName().StartsWith(TEXT("SM_Eagle_"))) continue;
                        bFound=true;
                        const FBox Box=Mesh->GetBoundingBox().TransformBy(Eagle->GetSimulationPartTransform(*Body));
                        const FVector Size=Box.GetSize();
                        if (Rails.Num()==1) AddInfo(FString::Printf(TEXT("Eagle fitted %s %s"),Type,*Size.ToString()));
                        TestTrue(TEXT("Centered along aircraft"),Box.GetCenter().Equals(Center,.01) && Size.X>Size.Y && Size.X>Size.Z);
                        TestTrue(TEXT("Within station limits"),FMath::IsNearlyEqual(Size.X,2.75,.01) && Size.Y<=.47 && Size.Z<=.47);
                        for (const FBox& Sweep : GearSweep)
                            TestFalse(FString::Printf(TEXT("%s gear conflict %s"),Type,*Box.ToString()),Sweep.ExpandBy(.1).Intersect(Box));
                    }
                    TestTrue(Type,bFound);
                    if (Rails.Num()==1)
                    {
                        auto* Flight=World->SpawnActor<AMissileActor>(BP);
                        if (TestNotNull(Type,Flight))
                        {
                            Flight->SelectFlightBody(Eagle,1.);
                            Flight->BeginSimulationFlight(false);
                            bool bMatched=false;
                            for (auto* Part:TInlineComponentArray<UStaticMeshComponent*>(Flight))
                            {
                                UStaticMesh* Model=Part->GetStaticMesh();
                                if (!Model || !Model->GetName().StartsWith(TEXT("SM_Eagle_"))) continue;
                                for (auto* Carried:TInlineComponentArray<UStaticMeshComponent*>(Store))
                                    if (Carried->GetStaticMesh()==Model)
                                        bMatched=Part->GetComponentScale().Equals(Eagle->GetSimulationPartTransform(*Carried).GetScale3D(),.001);
                            }
                            TestTrue(TEXT("Flight and rack sizes match"),bMatched);
                            Flight->SelectFlightBody(nullptr,1.);
                            for (auto* Part:TInlineComponentArray<UStaticMeshComponent*>(Flight))
                                if (Part->GetStaticMesh()) TestFalse(TEXT("Pool restores standard body"),
                                    Part->GetStaticMesh()->GetName().StartsWith(TEXT("SM_Eagle_")));
                            Flight->Destroy();
                        }
                    }
                    Store->Destroy();
                }
            }
            TestEqual(TEXT("Eagle missile stations"),Rails.Num(),8);
            for (const FVector& Point : Rails)
                TestTrue(TEXT("Mirrored pair"),Rails.ContainsByPredicate([&](const FVector& Other){
                    return Other.Equals(FVector(Point.X,-Point.Y,Point.Z),.01) && FMath::Abs(Point.Y)>1.;
                }));
        }
        Visual->BindRuntimeShip(nullptr);
        TestTrue(Design,!Dimensions.ContainsNaN() && Dimensions.GetMin()>0.);
        const auto Route=JanekOperations::FDepartureRoute::Select(Dimensions);
        if (TestTrue(Design,Route.IsSet()))
        {
            const auto Opening=JanekOperations::FHangarOpening::ForLane(Route->Stand.Y);
            TestEqual(TEXT("Lane matches shutter width"),Opening.Width,Route->LaneWidth);
            TestEqual(TEXT("Shutter clears header"),Opening.Lift(1.),Route->Height);
            TestEqual(TEXT("Closed shutter meets slab"),Opening.Lift(0.),0.);
            TestTrue(TEXT("Hull entirely inside before tow"),Route->Stand.X+Dimensions.X*.5<Opening.X);
            TestTrue(TEXT("Hull clear after tow"),Route->Boarding.X-Dimensions.X*.5>Opening.X);
            for (double Sign:{-1.,1.})
            {
                const FVector Offset=Opening.ConstrainView({35.,Sign*90.,Sign*40.},{0.,.25,0.},3.);
                TestTrue(TEXT("Lens inside opening"),FMath::Abs(Offset.Y-.25)<Opening.Width*.5 &&
                    Offset.Z+3.>0. && Offset.Z+3.<Opening.Height);
            }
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
