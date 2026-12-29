#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "Misc/ScopeExit.h"
#include "ShipDesignRegistry.h"
#include "StarshatterShipDesignSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/DataTable.h"
#include "Misc/Paths.h"
#include "ShipVisualCatalog.h"
#include "ShipActor.h"
#include "NavLightComponent.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "Game.h"
#include "Sim.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "TerrainRegion.h"
#include "OrbitalRegion.h"
#include "QuantumDrive.h"
#include "Ship.h"
#include "Mission.h"
#include "Hangar.h"
#include "FlightDeck.h"
#include "Skin.h"
#include "WorldScapeRoot.h"
#include "HeightMapVolume.h"
#include "HeightMapVolumeData.h"
#include "JanekSurfaceGrade.h"
#include "../Mission/JanekOperations.h"
#include "HyperForest.h"
#include "PlanetSettlements.h"
#include "JanekStationShipActor.h"
#include "Components/SpotLightComponent.h"
#include "WeatherController.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "StaticMeshResources.h"
#include "HyperPlanetClimate.h"
#include "SurfaceFlightRoute.h"
#include "StarshatterGameDataSubsystem.h"
#include "Terrain.h"
#include "Materials/MaterialInterface.h"
namespace {class FTransitFixture : public Sim {public:FTransitFixture():Sim(nullptr){}using Sim::mission;using Sim::active_region;using Sim::star_system;using Sim::regions;};class FPointDrive : public QuantumDrive {public:FPointDrive():QuantumDrive(QUANTUM,100,10){}using QuantumDrive::Jump;};}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSurfaceTrainingTransitTest,"Starshatter.Travel.LiveCarrierSurfaceRoundTrip",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSurfaceTrainingTransitTest::RunTest(const FString&)
{
 const auto OldDesigns=ShipDesignRegistry::GetAll();ON_SCOPE_EXIT{ShipDesignRegistry::Clear();for(const auto& P:OldDesigns)ShipDesignRegistry::RegisterDesign(P.Key,P.Value);};

 if(Sim::GetSim()){AddError(TEXT("Travel integration test requires an idle simulation"));return false;}
 auto Owned=MakeUnique<FTransitFixture>();
 auto& S=*Owned;auto* OldMission=S.mission;auto* OldRegion=S.active_region;auto* OldSystem=S.star_system;
 FShipDesign D;D.ShipName=TEXT("Surface Test");D.ShipType=2;D.Category=EShipCategory::Fighter;D.Integrity=100;D.Mass=20;D.Scale=1;
 ShipDesignRegistry::RegisterDesign(FName(TEXT("Surface Test")),D);auto* Design=ShipDesignRegistry::FindLegacy(FName(TEXT("Surface Test")));
 StarSystem System("Transit Fixture",FVector::ZeroVector);auto* Planet=new OrbitalBody(&System,"Planet",Orbital::PLANET,6e24,6e6,0);System.AddBody(Planet);
 auto* Orbital=new OrbitalRegion(&System,"Space",0,1000000,6300000,Planet);System.GetRegions().append(Orbital);
 auto* Site=new TerrainRegion(&System,"Surface",100000,Planet);Site->SetSurfaceSiteOffset(FVector(6000000,100000,200000));System.GetRegions().append(Site);
 auto* Space=new SimRegion(&S,Orbital);auto* Ground=new SimRegion(&S,Site);S.regions.append(Space);S.regions.append(Ground);S.star_system=&System;S.active_region=Space;Mission Free(Mission::FreeFlightId);S.mission=&Free;
 ON_SCOPE_EXIT{S.regions.remove(Space);S.regions.remove(Ground);S.active_region=OldRegion;S.star_system=OldSystem;S.mission=OldMission;delete Space;delete Ground;};
 auto* Carrier=S.CreateShip("Carrier","",Design,"Space",FVector(100,200,300),1);auto* Pilot=S.CreateShip("Pilot","",Design,"Space",FVector(110,250,330),1);
 if(!Carrier||!Pilot)return false;Space->SetPlayerShip(Pilot);Pilot->SetFlightPhase(EOPSMode::ACTIVE);
 const FVector Offset=Pilot->GetLocation()-Carrier->GetLocation();const FVector Stop=Site->Location()+Site->SurfaceVectorToOrbital(FVector(0,45000,0))-Space->GetLocation();
 Carrier->SetVelocity(FVector(10,20,30));FPointDrive Drive;Drive.SetShip(Carrier);Drive.SetPointDestination(Space,Stop);Drive.Jump();S.ResolveHyperList();
 TestTrue(TEXT("Precise carrier arrival honors the supplied map point"),Carrier->GetLocation().Equals(OtherHand(Stop),.01));
 TestTrue(TEXT("Carrier stops without a forced 500 m/s departure"),Carrier->GetVelocity().IsNearlyZero());
 TestTrue(TEXT("Nearby fighter stays with its carrier at the original offset"),(Pilot->GetLocation()-Carrier->GetLocation()).Equals(Offset,.01));
 const FVector Local(230,34000,780),LocalVelocity(17,-140,28);
 const FVector EntryMap=Site->Location()+Site->SurfaceVectorToOrbital(Local)-Space->GetLocation();Pilot->MoveTo(OtherHand(EntryMap));Pilot->SetVelocity(OtherHand(Site->SurfaceVectorToOrbital(LocalVelocity)));
 Pilot->DropOrbit();TestTrue(TEXT("Georeferenced descent does not impose the old 10 second blackout"),Pilot->GetTransitionTimeRemaining()<.01);
 Pilot->CompleteTransition();S.ResolveHyperList();
 TestTrue(TEXT("Descent transfers the actual pilot to the surface"),Pilot->GetRegion()==Ground && Ground->GetPlayerShip()==Pilot);
 TestTrue(TEXT("Surface position is continuous at the station tangent origin"),Pilot->GetLocation().Equals(TerrainRegion::JanekStationLocalPosition()+Local,.01));
 TestTrue(TEXT("Descent preserves transformed velocity"),Pilot->GetVelocity().Equals(LocalVelocity,.01));
 Pilot->MoveTo(TerrainRegion::JanekStationLocalPosition()+FVector(230,36000,780));Pilot->SetVelocity(FVector(17,140,28));
 const FVector ExitMap=Site->Location()+Site->SurfaceVectorToOrbital(Pilot->GetLocation()-TerrainRegion::JanekStationLocalPosition())-Space->GetLocation();
 const FVector ExitVelocity=OtherHand(Site->SurfaceVectorToOrbital(Pilot->GetVelocity()));Pilot->MakeOrbit();TestTrue(TEXT("Ascent has no old 5 second blackout"),Pilot->GetTransitionTimeRemaining()<.01);
 Pilot->CompleteTransition();S.ResolveHyperList();
 TestTrue(TEXT("Climb-out restores the same pilot to orbit"),Pilot->GetRegion()==Space && Space->GetPlayerShip()==Pilot);
 TestTrue(TEXT("Climb-out keeps the exact globe-relative position"),Pilot->GetLocation().Equals(OtherHand(ExitMap),.01));
 TestTrue(TEXT("Climb-out preserves transformed velocity"),Pilot->GetVelocity().Equals(ExitVelocity,.01));
 FText Why;TestFalse(TEXT("Unaccepted ground travel cannot bypass clearance"),S.BeginSurfaceTrainingTransit(103,Why));
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekRunwayCycleTest,"Starshatter.Travel.JanekRunwayCycle",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FJanekRunwayCycleTest::RunTest(const FString&)
{
    if (Sim::GetSim()) return false;
    const auto Saved=ShipDesignRegistry::GetAll();
    ON_SCOPE_EXIT { ShipDesignRegistry::Clear(); for (const auto& P:Saved) ShipDesignRegistry::RegisterDesign(P.Key,P.Value); };
    auto* Table=NewObject<UDataTable>();
    if (!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Table,FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json"))) return false;
    auto* Row=Table->FindRow<FShipDesign>(TEXT("JanekStation"),TEXT("Runway cycle"),false);
    if (!Row) return false;
    FShipDesign Site=*Row;
    Site.Weapon.Reset();
    Site.Hardpoint.Reset();
    ShipDesignRegistry::RegisterDesign(FName(TEXT("JanekStation")),Site);
    FShipDesign D;
    D.ShipName=TEXT("Surface Test"); D.ShipType=2; D.Category=EShipCategory::Fighter;
    D.Integrity=100; D.Mass=20; D.Scale=1;
    ShipDesignRegistry::RegisterDesign(FName(TEXT("Surface Test")),D);
    FTransitFixture S;
    StarSystem System("Janus",FVector::ZeroVector);
    auto* Planet=new OrbitalBody(&System,"Janek",Orbital::PLANET,6e24,6e6,0);
    System.AddBody(Planet);
    auto* Surface=System.LoadTerrainRegion(FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/terrain_regions.json"),"Janek Station",Planet);
    if (!TestNotNull(TEXT("Authored Janek terrain"),Surface)) return false;
    auto* Region=new SimRegion(&S,Surface);
    Mission Free(Mission::FreeFlightId);
    auto* OldMission=S.mission;
    auto* OldSystem=S.star_system;
    auto* OldRegion=S.active_region;
    S.regions.append(Region); S.active_region=Region; S.star_system=&System; S.mission=&Free;
    ON_SCOPE_EXIT { S.regions.remove(Region); S.active_region=OldRegion; S.star_system=OldSystem; S.mission=OldMission; delete Region; };
    const FVector Origin=TerrainRegion::JanekStationLocalPosition();
    auto* Base=S.CreateShip("Janek Station","",ShipDesignRegistry::FindLegacy(FName(TEXT("JanekStation"))),"Janek Station",Origin,1);
    auto* Jet=S.CreateShip("Test One","",ShipDesignRegistry::FindLegacy(FName(TEXT("Surface Test"))),"Janek Station",Origin+FVector(0,500,0),1);
    if (!Base || !Jet || !TestTrue(TEXT("Ground facility"),Base->IsGroundUnit())) return false;
    auto* Out=Base->GetFlightDeck(0);
    auto* In=Base->GetFlightDeck(1);
    if (!Out || !In || !Out->IsLaunchDeck() || !In->IsRecoveryDeck()) return false;
    int Slot=-1;
    if (!TestTrue(TEXT("Runway 27 accepts fighter"),Out->Spot(Jet,Slot))) return false;
    using namespace JanekOperations;
    FJanekAirfield Field{2};
    Field.Disable(EFacility::Magazine);
    Field.Capture(Base->GetIFF());
    FString Denial;
    auto Queue=[&]{ return Field.QueueSortie(*Out,Slot,true,true,Denial); };
    TestFalse(TEXT("Capture cannot launch a sortie needing ammunition"),Queue());
    TestEqual(TEXT("Specific repair reason"),Denial,FString(TEXT("Magazine unavailable")));
    TestTrue(TEXT("Refusal leaves slot ready"),Out->State(Slot)==FlightDeck::READY);
    Field.Repair(Base->GetIFF(),EFacility::Magazine);
    if (!TestTrue(TEXT("Repaired runway queues departure"),Queue())) return false;
    for (int I=0; I<2400 && Out->GetShip(Slot); ++I) Out->ExecFrame(.05);
    if (!TestNull(TEXT("Runway 27 clears after departure"),Out->GetShip(Slot))) return false;
    TestTrue(TEXT("Launch enters flight"),Jet->GetFlightPhase()==EOPSMode::TAKEOFF || Jet->GetFlightPhase()==EOPSMode::LAUNCH);
    // The fixture supplies the return leg and touchdown. Exercise actual clearance and slot turnover.
    In->Orient(Base);
    Jet->MoveTo(In->EndPoint());
    Jet->SetVelocity(FVector::ZeroVector);
    Jet->SetFlightPhase(EOPSMode::ACTIVE);
    TestFalse(TEXT("Runway 31 rejects unassigned arrivals"),In->Dock(Jet));
    auto* Clearance=new InboundSlot(Jet,In,0,0);
    In->Inbound(Clearance);
    Clearance->Clear();
    if (!TestTrue(TEXT("Runway 31 accepts cleared arrival"),In->Dock(Jet))) return false;
    for (int I=0; I<2400 && Jet->GetFlightPhase()==EOPSMode::DOCKING; ++I) In->ExecFrame(.05);
    TestTrue(TEXT("Recovered fighter stowed"),Jet->GetFlightPhase()==EOPSMode::DOCKED);
    TestNull(TEXT("Runway 31 available for next arrival"),In->GetShip(0));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionNavLightsTest,"Starshatter.Ships.OrionExteriorNavLights",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FOrionNavLightsTest::RunTest(const FString&)
{
 auto* Table=NewObject<UDataTable>();if(!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Table,FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json")))return false;
 auto* Row=Table->FindRow<FShipDesign>(TEXT("Orion"),TEXT("Nav beacon audit"),false);if(!Row)return false;
 const auto Old=ShipDesignRegistry::GetAll();ON_SCOPE_EXIT{ShipDesignRegistry::Clear();for(const auto& P:Old)ShipDesignRegistry::RegisterDesign(P.Key,P.Value);};FShipDesign NavOnly=*Row;NavOnly.Weapon.Reset();NavOnly.Hardpoint.Reset();ShipDesignRegistry::RegisterDesign(FName(TEXT("Orion")),NavOnly);
 const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
 auto* World=UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    FScopedSSWTestWorldContext TestWorldContext1(World);ON_SCOPE_EXIT{World->DestroyWorld(false);};
 auto* Class=ShipVisualCatalog::Resolve(TEXT("Orion"),TEXT("Orion"));if(!TestNotNull(TEXT("Orion Blueprint"),Class))return false;
 auto* Actor=World->SpawnActor<AShipActor>(Class);Actor->InitializeSnapshotPropulsion(ShipDesignRegistry::FindLegacy(FName(TEXT("Orion"))));
 TArray<UNavLightComponent*> Lights;Actor->GetComponents(Lights);int32 Red=0,Green=0;
 for(const auto* Lamp:Lights){const auto& Def=Lamp->GetDefinition();const bool R=Def.Color.R>Def.Color.G*2,G=Def.Color.G>Def.Color.R*2;if(!R&&!G)continue;
  Red+=R;Green+=G;TestTrue(TEXT("Exterior colored beacons cast hull-occluded light"),Def.bHullOccluded&&Lamp->CastShadows);TestTrue(TEXT("Beacon illumination stays local to the exterior fixture"),Lamp->AttenuationRadius<=60);
  AddInfo(FString::Printf(TEXT("Orion %s beacon local=%s radius=%.1f"),R?TEXT("RED"):TEXT("GREEN"),*Def.LocalOffset.ToString(),Lamp->AttenuationRadius));
 }
 TestEqual(TEXT("One red port lamp"),Red,1);TestEqual(TEXT("One green starboard lamp"),Green,1);return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekApronTest,"Starshatter.Terrain.JanekApron",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FJanekApronTest::RunTest(const FString&)
{
    const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Base=World->SpawnActor<AJanekStationShipActor>();
    if (!TestNotNull(TEXT("Janek station"),Base) || !TestTrue(TEXT("Install apron"),Base->InstallGroundAirbase())) return false;
    Base->InstallGroundAirbase();
    using GroundAirfield::EMark;
    struct FSite { const TCHAR* Station; const TCHAR* Design; EMark Mark; const TCHAR* Paint; };
    const FSite Sites[]={
        {TEXT("Janek Station"),TEXT("Airbase1"),EMark::Alliance,TEXT("Janek")},
        {TEXT("Foothill Base"),TEXT("Airbase2"),EMark::Dantari,TEXT("Dantari")},
        {TEXT("Tanis Base"),TEXT("Airbase3"),EMark::Dantari,TEXT("Dantari")},
        {TEXT("Lovo Base"),TEXT("Airbase2"),EMark::Marakan,TEXT("Marakan")},
        {TEXT("Tiger Base"),TEXT("Airbase2"),EMark::Marakan,TEXT("Marakan")},
        {TEXT("Radix Base"),TEXT("Airbase2"),EMark::Marakan,TEXT("Marakan")},
        {TEXT("Telmera Starport"),TEXT("Airbase1"),EMark::Civilian,TEXT("Civilian")}
    };
    TSet<int32> RoofCounts;
    for (const auto& Site:Sites)
    {
        const auto Mark=GroundAirfield::DefaultMark(FName(Site.Station),FName(Site.Design));
        TestTrue(Site.Station,GroundAirfield::UsesApron(FName(Site.Design)) && Mark==Site.Mark);
        auto* Field=World->SpawnActor<AJanekStationShipActor>();
        if (!TestNotNull(Site.Station,Field) || !TestTrue(Site.Station,Field->InstallGroundAirbase(Mark,FName(Site.Station)))) continue;
        const auto Beacons=Field->GetComponentsByTag(USceneComponent::StaticClass(),TEXT("AirfieldBeacon"));
        TestEqual(Site.Station,Beacons.Num(),1);
        if (Beacons.Num()==1)
        {
            auto* Rotor=CastChecked<USceneComponent>(Beacons[0]);
            TestEqual(TEXT("Two opposing beacon beams"),Rotor->GetNumChildrenComponents(),2);
            TestTrue(TEXT("Beacon above tower base"),Rotor->GetRelativeLocation().Z>0.);
        }
        bool bMarked=false,bGenerator=false;
        for (auto* Part:TInlineComponentArray<UInstancedStaticMeshComponent*>(Field))
        {
            if (!Part->GetStaticMesh() || !Part->GetMaterial(0)) continue;
            const FName Mesh=Part->GetStaticMesh()->GetFName();
            if (Mesh==TEXT("SM_Roof_A_4x4m"))
            {
                RoofCounts.Add(Part->GetInstanceCount());
                for (int32 I=0; I<Part->GetInstanceCount(); ++I)
                {
                    FTransform Tile;
                    Part->GetInstanceTransform(I,Tile);
                    const FVector Centre=Tile.GetLocation()/100.;
                    if (Centre.Y>70.)
                        TestTrue(TEXT("Service precinct inside apron beyond taxi lanes"),
                            Centre.X > -480. && Centre.X < -20. && Centre.Y < 390.);
                }
            }
            if (Mesh==TEXT("SM_JanekAllianceMark"))
            {
                bMarked=true;
                const FString Expected=Mark==EMark::Alliance ? TEXT("M_JanekAllianceMark") :
                    FString::Printf(TEXT("M_%sMark"),Site.Paint);
                TestEqual(Site.Station,Part->GetMaterial(0)->GetName(),Expected);
            }
            if (Mesh==TEXT("SM_JanekGenerator"))
                bGenerator=Part->GetMaterial(0)->GetName()==FString::Printf(TEXT("M_%sGenerator"),Site.Paint);
        }
        TestTrue(Site.Station,bGenerator && bMarked==(Mark!=EMark::Civilian));
        Field->Destroy();
    }
    TestEqual(TEXT("Seven distinct airfield footprints"),RoofCounts.Num(),7);
    TMap<FName,int32> Counts;
    TArray<FBox> Equipment;
    for (auto* Component:Base->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("JanekAirbaseBuildings")))
    {
        auto* Batch=CastChecked<UInstancedStaticMeshComponent>(Component);
        UStaticMesh* Mesh=Batch->GetStaticMesh();
        if (!TestNotNull(TEXT("Loaded apron mesh"),Mesh)) continue;
        const FName Name=Mesh->GetFName();
        Counts.FindOrAdd(Name)+=Batch->GetInstanceCount();
        for (int32 Slot=0;Slot<Batch->GetNumMaterials();++Slot)
            TestNotNull(TEXT("Assigned surface"),Batch->GetMaterial(Slot));
        if (Name==TEXT("SM_JanekAllianceMark"))
        {
            if (!TestTrue(TEXT("Seal has render geometry"),Mesh->GetRenderData() &&
                !Mesh->GetRenderData()->LODResources.IsEmpty() && Mesh->GetRenderData()->LODResources[0].GetNumVertices()>0)) continue;
            const auto& LOD=Mesh->GetRenderData()->LODResources[0];
            const auto Normal=LOD.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(0);
            TestTrue(TEXT("Seal faces out along footing slope"),Normal.Y<-.96 && Normal.Z>.22 && Normal.Z<.26);
        }
        if (Name==TEXT("SM_JanekGenerator"))
            TestEqual(TEXT("Local Alliance livery"),Batch->GetMaterial(0)->GetFName(),FName(TEXT("M_JanekGenerator")));
        for (int32 I=0;I<Batch->GetInstanceCount();++I)
        {
            FTransform Transform;
            Batch->GetInstanceTransform(I,Transform);
            const FBox Box=Mesh->GetBoundingBox().TransformBy(Transform);
            // Full-size Falcon (24 x 18 x 4.5 m), with room for gear and clearance.
            // The uncrewed tow remains straight. Reserve a separate turning circle on the apron.
            if (Name!=TEXT("SM_Floor_A_4x4m"))
            {
                const FBox ReadyEntry(FVector(-19500,-16700,10),FVector(-19300,-15680,280));
                const FBox BayEntry(FVector(-20900,-15900,10),FVector(-19300,-15700,280));
                TestFalse(FString::Printf(TEXT("%s clears ready room access"),*Name.ToString()),
                    Box.Intersect(ReadyEntry) || Box.Intersect(BayEntry));
                for (double X:{-264.,-224.})
                {
                    const FBox Lane(FVector(X-12.,-170.,.1)*100.,FVector(X+12.,-130.,7.)*100.);
                    TestFalse(FString::Printf(TEXT("%s clears repair bay"),*Name.ToString()),Box.Intersect(Lane));
                }
                const FBox WideTow(FVector(-29300,-25400,10),FVector(-2500,-17000,2200));
                const FBox WideTurn(FVector(-15500,-28200,10),FVector(-1500,-14200,2200));
                TestFalse(FString::Printf(TEXT("%s clears large aircraft path"),*Name.ToString()),
                    Box.Intersect(WideTow) || Box.Intersect(WideTurn));
                const FBox TowEnvelope(FVector(-3300,-8450,10),FVector(2500,-6550,700));
                const FBox TurnEnvelope(FVector(-350,-9050,10),FVector(2750,-5950,700));
                TestFalse(FString::Printf(TEXT("%s clears heavy hangar tow lane"),*Name.ToString()),Box.Intersect(TowEnvelope));
                TestFalse(FString::Printf(TEXT("%s clears taxi turn"),*Name.ToString()),Box.Intersect(TurnEnvelope));
            }
            // Base1 apron extends from -488 m to +80 m along local X.
            TestTrue(TEXT("Apron boundaries"),Box.Min.X>=-48800. && Box.Max.X<=8000. &&
                     Box.Min.Y>=-37900. && Box.Max.Y<=40000.);
            const bool InBay=Box.Max.X<0. && Box.Max.Y<0.;
            if (Name!=TEXT("SM_CONTROL_DESK") && Name!=TEXT("SM_BATTERY") &&
                Name!=TEXT("SM_CAPACITY") && Name!=TEXT("SM_JanekGenerator") &&
                !(InBay && Name==TEXT("SM_Container"))) continue;
            if (Name==TEXT("SM_CONTROL_DESK"))
            {
                // Keyboard extends along local +Y. Operators face opposite directions in the bays and plant.
                const double Facing=Transform.GetUnitAxis(EAxis::Y).X;
                TestTrue(TEXT("Operator side faces aisle"),InBay ? Facing>.99 : Facing<-.99);
            }
            if (InBay)
            {
                const bool Heavy=Box.GetCenter().Y < -5000.;
                const double Wall=Heavy ? -3600. : -3200.;
                TestTrue(TEXT("Service bank stays within rear three metres"),Box.Min.X>Wall+30. && Box.Max.X<Wall+300.);
                TestTrue(TEXT("Service bank stays clear of side walls"),Box.Min.Y>(Heavy ? -8700. : -3200.) && Box.Max.Y<(Heavy ? -6300. : -1200.));
            }
            const double Floor=InBay ? .5 : (Box.Min.Y<0. ? 0. : 10.);
            TestTrue(TEXT("Equipment feet at pavement or pad"),FMath::Abs(Box.Min.Z-Floor)<.1);
            TestTrue(TEXT("Service aisle remains clear"),Box.Min.X>5600. || Box.Max.Y<=750. || Box.Min.Y>=1250.);
            for (const FBox& Other:Equipment) TestFalse(TEXT("Equipment footprints separate"),Other.Intersect(Box));
            Equipment.Add(Box);
        }
    }
    Base->SetActorHiddenInGame(false);
    Base->SetActorLocationAndRotation(FVector(9000,18000,350),FRotator(0,73,0));
    auto* Weather=World->GetSubsystem<UWeatherController>();
    if (!TestNotNull(TEXT("Station weather subsystem"),Weather)) return false;
    const auto Lights=Base->GetComponentsByTag(USpotLightComponent::StaticClass(),TEXT("JanekWorkLight"));
    TestEqual(TEXT("Single set of control and bay lights after repeat installation"),Lights.Num(),41);
    for (auto* Component:Lights)
    {
        auto* Light=CastChecked<USpotLightComponent>(Component);
        TestTrue(TEXT("Light mounted inside a roof"),Weather->At(Light->GetComponentLocation()).bSheltered);
        TestTrue(TEXT("Work lights face deck"),Light->GetForwardVector().Z<-.99);
        TestTrue(TEXT("Local unshadowed work lights"),!Light->CastShadows && Light->MaxDrawDistance>0.f);
    }
    int RoofCount=0;
    for (auto* Part:Base->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("JanekAirbaseBuildings")))
    {
        auto* Batch=CastChecked<UInstancedStaticMeshComponent>(Part);
        if (Batch->GetStaticMesh()->GetFName()!=TEXT("SM_Roof_A_4x4m")) continue;
        const auto Sheltered=[&](FVector P){return Weather->At(Batch->GetComponentTransform().TransformPosition(P*100.)).bSheltered;};
        for (int I=0; I<Batch->GetInstanceCount(); ++I)
        {
            FTransform Tile;
            Batch->GetInstanceTransform(I,Tile);
            auto P=Tile.GetLocation()/100.;
            P.Z=1.72;
            TestTrue(TEXT("Occupied height sheltered below every roof"),Sheltered(P));
            ++RoofCount;
        }
        for (double X=51; X<=62; X+=.25)
            TestEqual(TEXT("Control aisle crosses weather boundary at doorway"),Sheltered({X,10,1.72}),X>=60.);
        TestTrue(TEXT("Heavy hangar sheltered at tile seam"),Sheltered({-24,-75,1.72}));
        TestTrue(TEXT("Light hangar sheltered"),Sheltered({-20,-22,1.72}));
        TestTrue(TEXT("Large aircraft covered at tail height"),Sheltered({-236,-212,21.}));
        TestFalse(TEXT("Large aircraft boarding apron exposed"),Sheltered({-85,-212,1.72}));
        TestFalse(TEXT("Apron remains exposed"),Sheltered({18,29,1.72}));
        TestFalse(TEXT("Above hangar remains exposed"),Sheltered({-24,-75,14}));
    }
    TestEqual(TEXT("Every roof tile tested including large shelter"),RoofCount,108+192+212);
    TestEqual(TEXT("Ready room seats"),Counts.FindRef(TEXT("SM_OrionTransitBench")),16);
    TestEqual(TEXT("Two repair stations"),Counts.FindRef(TEXT("SM_OrionFlightMaintenanceBench")),18);
    TestNotNull(TEXT("Ground director standby animation"),LoadObject<UObject>(nullptr,
        TEXT("/Game/Aircraft_Marshalling_Animation/Animations/AS_MarshallAircraft_StandBy_Loop")));
    TestEqual(TEXT("One Proxima tower"),Counts.FindRef(TEXT("SM_GrandTower1")),1);
    TestEqual(TEXT("Four Alliance markings"),Counts.FindRef(TEXT("SM_JanekAllianceMark")),4);
    TestEqual(TEXT("Two four-generator banks"),Counts.FindRef(TEXT("SM_JanekGenerator")),8);
    TestEqual(TEXT("Complete plant and control stations"),Equipment.Num(),31);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekFullMaterialTest,"Starshatter.Planets.JanekFullWorldScapeMaterial",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FJanekFullMaterialTest::RunTest(const FString&)
{
 auto* Class=LoadClass<AWorldScapeRoot>(nullptr,TEXT("/Game/Models/Universe/BP_Janek.BP_Janek_C"));if(!TestNotNull(TEXT("Live Janek globe Blueprint"),Class))return false;
 const auto* Default=Class->GetDefaultObject<AWorldScapeRoot>();
 const auto* SurfaceMaterial=Default->TerrainMaterial.DefaultMaterial;
 if(TestNotNull(TEXT("Full terrain material available"),SurfaceMaterial))TestTrue(TEXT("Janek uses the original WorldScape surface material"),SurfaceMaterial->GetPathName().StartsWith(TEXT("/WorldScape/")));
 TestTrue(TEXT("Original ocean remains available with the full material"),Default->bOcean);
 TestNotNull(TEXT("Runway grade heightmap is retained"),LoadObject<UObject>(nullptr,TEXT("/Game/Models/Universe/Planets/Janek/HM_Janek.HM_Janek")));
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWFoliageWindowTest,"Starshatter.Terrain.FoliageWindow",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWFoliageWindowTest::RunTest(const FString&)
{
    FWSFoliageWindow Window;
    constexpr double LayerSize[]={48,100,42,380,75,380,210,210,210};
    int32 Stationary=0, Moving=0, Jobs=0;
    for (int32 Frame=0;Frame<1200;++Frame)
    {
        const double X=Frame<600 ? 0. : (Frame-599)*.5;
        int32 Work=0;
        for (int32 I=0;I<UE_ARRAY_COUNT(LayerSize);++I)
            Work+=Window.Visit(I,FVector(X,0,5400000),5.,LayerSize[I]);
        if (Frame<600) Stationary+=Work;
        else { Moving+=Work; Jobs+=Work>0; }
    }
    AddInfo(FString::Printf(TEXT("Window 600 stationary steps: %d layer visits. 300 m traversal: %d layer visits in %d jobs."),Stationary,Moving,Jobs));
    TestEqual(TEXT("One visit per layer while stationary"),Stationary,9);
    TestTrue(TEXT("Only crossed cells rescan"),Moving>0 && Moving<45 && Jobs<=Moving);
    TestFalse(TEXT("Above foliage threshold"),Window.Visit(0,FVector::ZeroVector,96.,48.));
    TestTrue(TEXT("Descend into same layer"),Window.Visit(0,FVector::ZeroVector,95.,48.));
    TestTrue(TEXT("Negative tie matches WorldScape round"),Window.Visit(0,FVector(-24,0,0),5.,48.));
    TestFalse(TEXT("Negative cell reused"),Window.Visit(0,FVector(-25,0,0),5.,48.));
    Window.Reset();
    TestTrue(TEXT("Regeneration invalidates empty cells"),Window.Visit(0,FVector(-25,0,0),5.,48.));
    for (const FVector& Axis:{FVector::UpVector,FVector::DownVector,FVector::RightVector,FVector::LeftVector,FVector::ForwardVector,FVector::BackwardVector})
    {
        const auto Address=FWSPlanetSector::Locate(Axis,5400000.);
        TestTrue(TEXT("Six face centres agree at every altitude"),Address.Face!=0 && Address.U==1024 && Address.V==1024 &&
            Address==FWSPlanetSector::Locate(Axis*6000000.,5400000.));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekWaterClearanceTest,"Starshatter.Terrain.JanekGradeWaterClearance",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FJanekWaterClearanceTest::RunTest(const FString&)
{
 const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
 auto* World=UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
 FScopedSSWTestWorldContext Context(World);ON_SCOPE_EXIT{World->DestroyWorld(false);};
 auto* Class=LoadClass<AWorldScapeRoot>(nullptr,TEXT("/Game/Models/Universe/BP_Janek.BP_Janek_C"));
 auto* Globe=Class?World->SpawnActor<AWorldScapeRoot>(Class):nullptr;
 if(!TestNotNull(TEXT("Janek WorldScape instance"),Globe))return false;
 Globe->bGenerateWorldScape=false;Globe->bEnableVolumes=true;Globe->PlanetScale=5400000;Globe->PlanetScaleCode=5400000;Globe->OceanHeight=0;
 Globe->SurfaceClimateTable=HyperPlanetClimate::BuildSurfaceTable(TEXT("Janus"),TEXT("Janek"));
 const int32 Before=Globe->Foliages.Num();
 TestTrue(TEXT("All Hyper forest meshes resolve"),HyperForest::Install(*Globe));
 HyperForest::Install(*Globe);
 if (TestEqual(TEXT("One forest collection after reentry"),Globe->Foliages.Num(),Before+1))
 {
     TestEqual(TEXT("Five Hyper spawners, Hornbeam and three independent Fab scans"),Globe->Foliages.Last()->FoliageList.Num(),9);
     for (auto* Entry:Globe->Foliages.Last()->FoliageList)
     {
         const auto* Layer=Cast<UWorldScapeFoliagesAsset>(Entry);
         TestTrue(TEXT("Each Hyper layer has a habitat rule"),Layer && Globe->SurfaceClimateTable->Rules.Species.Contains(Layer->GetFName()));
         TestTrue(TEXT("Visual scatter stays off flight collision and underwater terrain"),
             Layer && !Layer->bCollision && !Layer->bGenerateOnServer && Layer->SpawnInWater==EFoliageWaterSpawn::OutsideWater);
     }
 }
 TestTrue(TEXT("Perimeter beyond pavement"),JanekSurfaceGrade::BaseExclusionHalfWidth>JanekSurfaceGrade::HalfWidth);
 const FVector Site(0,0,5400542);
 auto* Data=NewObject<UHeightMapVolumeData>(Globe);Data->BaseWidth=Data->BaseHeight=2;
 Data->StoredHeightMapData.Init(0,4);Data->StoredWaterHeightMapData.Init(0,4);Data->bIgnoreHeightMap=false;Data->bIgnoreOceanHeightMap=false;
 auto* Grade=World->SpawnActor<AHeightMapVolume>();Grade->SetActorLocation(Site);Grade->SetActorScale3D(FVector(240));
 Grade->HeightMapData=Data;Grade->Height=true;Grade->HeightAlpha=false;Grade->OverrideHeight=true;Grade->Altitude=540;Grade->MapHeight=0;
 Grade->OceanHeight=true;Grade->OceanHeightAlpha=false;Grade->MinOceanHeight=Grade->MaxOceanHeight=520;
 Grade->UseBlending=false;Grade->Priority=JanekSurfaceGrade::RunwayPriority;Grade->WS_ForceRefresh();
 auto* Lake=World->SpawnActor<AHeightMapVolume>();Lake->SetActorLocation(Site+FVector(8000,0,0));Lake->SetActorScale3D(FVector(180));
 Lake->HeightMapData=Data;Lake->Height=false;Lake->OceanHeight=true;Lake->OceanHeightAlpha=false;
 Lake->MinOceanHeight=Lake->MaxOceanHeight=542;Lake->UseBlending=false;Lake->Priority=JanekSurfaceGrade::LakePriority;Lake->WS_ForceRefresh();
 Globe->HeightMapVolumeList={Lake,Grade};
 for(const FVector Offset:{FVector::ZeroVector,FVector(2000,0,0),FVector(-2000,0,0)})
 {
  const FVector Sample=Site+Offset;
  const double Soil=Globe->GetGroundHeight(Sample,false),Water=Globe->GetGroundHeight(Sample,true);
  AddInfo(FString::Printf(TEXT("Janek site %s soil %.2f ocean %.2f"),*Offset.ToString(),Soil,Water));
  TestTrue(TEXT("Live ground respects the runway grade"),FMath::IsNearlyEqual(Soil,540.0,1.0));
  TestTrue(TEXT("Lake cannot override airport water clearance"),Water<=Soil-15.0);
 }
 // Test T4's authored route against the live planet, not only an analytic hill.
 const auto* Defaults=Class->GetDefaultObject<AWorldScapeRoot>();
 Globe->NoiseIntensity=Defaults->NoiseIntensity * Globe->PlanetScale / Defaults->PlanetScale;
 const float OriginalScale=Globe->NoiseScale,OriginalIntensity=Globe->NoiseIntensity;
 Globe->NoiseScale=800.25f;
 Globe->NoiseIntensity=12500.5f;
 const bool InitialShadows=Globe->bContactShadow;
 Globe->bContactShadow=true;
 Globe->GenerateBaseMesh();
 TestFalse(TEXT("First mesh primes settings including contact shadows"),Globe->CheckForRegenerate(false));
 Globe->bContactShadow=false;
 TestTrue(TEXT("Contact shadow edit detected"),Globe->CheckForRegenerate());
 TestFalse(TEXT("Contact shadow change is consumed once"),Globe->CheckForRegenerate());
 Globe->bContactShadow=InitialShadows;
 Globe->CheckForRegenerate();
 TestFalse(TEXT("Stable fractional terrain settings reuse the surface"),Globe->CheckForRegenerate());
 Globe->NoiseIntensity+=.125f;
 TestTrue(TEXT("Fractional intensity edits rebuild once"),Globe->CheckForRegenerate());
 TestFalse(TEXT("No further rebuild after intensity edit"),Globe->CheckForRegenerate());
 Globe->NoiseScale=OriginalScale;
 Globe->NoiseIntensity=OriginalIntensity;
 Globe->CheckForRegenerate();
 FString CacheReport;
 TestTrue(TEXT("Moving WorldScape mesh preserves positions and colours with reuse"),WSCompareTerrainReuse(*Globe,CacheReport));
 AddInfo(CacheReport);
 // Exercise the actual scene placement on the Janek asset using its authored port and station.
 FNamedBodyLocation Port;
 Port.Name=TEXT("Janek Port"); Port.Type=ELocationType::City; Port.Population=13142857;
 Port.Position=FVector(-4400602.,-2609351.75,1728000.);
 FNamedBodyLocation Station;
 Station.Name=TEXT("Janek Station"); Station.Type=ELocationType::Airbase;
 Station.Position=FVector(93734.4140625,-158240.203125,5397410.);
 const TArray<FNamedBodyLocation> Sites={Port,Station};
 const FVector Runway=PlanetSettlements::ToLocal(Station.Position).GetSafeNormal()*5400000.;
 const PlanetSettlements::FAirfieldClearance CatalogAirfields(Sites,5400000.,FVector::ZeroVector);
 TestFalse(TEXT("Inactive airbase blocks satellite lots"),CatalogAirfields.Allows(Runway,460.));
 TestTrue(TEXT("City core does not reserve an airfield"),CatalogAirfields.Allows(PlanetSettlements::ToLocal(Port.Position).GetSafeNormal()*5400000.,460.));
 FVector Along,Across;
 Runway.GetSafeNormal().FindBestAxisVectors(Along,Across);
 const FVector Edge=(Runway+Along*18500.).GetSafeNormal()*5400000.;
 TestFalse(TEXT("District corner would overlap airfield"),CatalogAirfields.Allows(Edge,1900.));
 TestTrue(TEXT("Small lot clears the same airfield"),CatalogAirfields.Allows(Edge,460.));
 const PlanetSettlements::FAirfieldClearance WithActive(Sites,5400000.,-Runway);
 TestFalse(TEXT("Explicit runway also protected"),WithActive.Allows(-Runway,460.));
 TestFalse(TEXT("Active runway retains other bases"),WithActive.Allows(Runway,460.));
 PlanetSettlements::Reserve(*Globe,Sites,5400000.);
 const auto& Table=*Globe->SurfaceClimateTable;
 TestTrue(TEXT("Island anchored to Janek Port"),Table.PortCentre.Equals(PlanetSettlements::ToLocal(Port.Position).GetSafeNormal()*5400000.,1.));
 const double Land=Globe->GetGroundNoise(Table.PortCentre).Height;
 const double Sea=Globe->GetGroundNoise(Table.PortCentre,true).Height;
 AddInfo(FString::Printf(TEXT("Janek Port land %.2f sea %.2f"),Land,Sea));
 TestTrue(TEXT("Janek Port is on dry land"),Land>Sea+3.);
 TestTrue(TEXT("Height-only sampling follows port island"),FMath::Abs(Globe->GetGroundNoise_HOnly(DVector(Table.PortCentre)).Height-Land)<.1);
 TestEqual(TEXT("Port grades high relief to the same shelf as low terrain"),Table.PortHeight(Table.PortCentre,260.9,0.),Table.PortHeight(Table.PortCentre,-250.,0.),.001);
 TestEqual(TEXT("Island leaves distant terrain unchanged"),Table.PortHeight(Runway,-250.,0.),-250.);
 TestEqual(TEXT("Janek Port spans four sector rings"),PlanetSettlements::CityRings(Port.Population),4);
 TestTrue(TEXT("Janek Station protected"),Table.IsProtected(Runway));
 for (int32 Pass=0;Pass<2;++Pass)
    PlanetSettlements::Place(*Globe,Sites,5400000.,Runway);
 int32 CityCount=0,TownCount=0,CoreCount=0,PortCount=0;
 for (auto* Item:Globe->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("SurfaceSettlements")))
 {
    auto* Group=CastChecked<UInstancedStaticMeshComponent>(Item);
    const bool bTown=Group->ComponentHasTag(TEXT("SatelliteTown"));
    if (Group->GetStaticMesh()->GetName().StartsWith(TEXT("SM_ThraleTile")))
        TestTrue(TEXT("District blocks share the Thrale finish"),Group->GetMaterial(0) && Group->GetMaterial(0)->GetName()==TEXT("M_ThralePort"));
    for (int32 Instance=0;Instance<Group->GetInstanceCount();++Instance)
    {
        FTransform Pose;
        Group->GetInstanceTransform(Instance,Pose);
        TestTrue(TEXT("District instances use local coordinates"),Pose.GetLocation().GetAbsMax()<2000000.);
        const FVector Point=Group->GetRelativeTransform().TransformPosition(Pose.GetLocation()).GetSafeNormal()*5400000.;
        TestTrue(TEXT("Placement in protected clearing"),Table.IsProtected(Point));
        TestTrue(TEXT("Placement outside runway perimeter"),FVector::Distance(Point,Runway)>18000.);
        if (bTown) ++TownCount;
        else
        {
            ++CityCount;
            if (Group->GetStaticMesh()->GetName()==TEXT("SM_ThralePort"))
            {
                ++PortCount;
                TestTrue(TEXT("Thrale district maintains metre scale"),Pose.GetScale3D().Equals(FVector::OneVector));
                TestTrue(TEXT("Thrale district uses full colour finish"),Group->GetMaterial(0) && Group->GetMaterial(0)->GetName()==TEXT("M_ThralePort"));
            }
            CoreCount+=FVector::Distance(Point,PlanetSettlements::ToLocal(Port.Position).GetSafeNormal()*5400000.)<350.;
        }
    }
 }
 TestEqual(TEXT("One port after repeated setup"),CoreCount,1);
 TestEqual(TEXT("One detailed freight district"),PortCount,1);
 TestEqual(TEXT("Each urban district has 25 blocks"),(CityCount-1-PortCount)%25,0);
 TestEqual(TEXT("Each satellite has four blocks"),TownCount%4,0);
 CityCount=1+PortCount+(CityCount-1-PortCount)/25;
 TownCount/=4;
 TestTrue(TEXT("Janek has outer districts"),CityCount>4);
 TSet<FString> Plans;
 for (int32 Address=0;Address<289;++Address)
 {
    const PlanetSettlements::FDistrictPlan Plan{HashCombine(FCrc::StrCrc32(*Port.Name)^Table.Rules.Seed,GetTypeHash(Address)),false};
    FString Pattern;
    for (int32 I=0;I<25;++I) Pattern.AppendChar(TCHAR('A'+4*Plan.Tile(I)+Plan.Turn(I)));
    Plans.Add(Pattern);
 }
 TestEqual(TEXT("Distinct urban layouts at all candidate addresses"),Plans.Num(),289);
 TestTrue(TEXT("Janek has a satellite town"),TownCount>1);
 AddInfo(FString::Printf(TEXT("Janek preview placed %d city districts and %d town districts"),CityCount,TownCount));
 const auto PortSector=FWSPlanetSector::Locate(Table.PortCentre,5400000.);
 TestTrue(TEXT("Stable Janek Port address"),PortSector==FWSPlanetSector{2,11,326,1511});
 const auto StationSector=FWSPlanetSector::Locate(Runway,5400000.);
 TestTrue(TEXT("Stable runway address"),StationSector==FWSPlanetSector{3,11,985,1001});
 const auto DistrictComponents=Globe->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("SurfaceSettlements"));
 // Launch the actual worker over protected terrain. A completed empty
 // sector is still a result and should not start a new task every tick.
 Globe->bGenerateFoliages=true;
 Globe->PlayerPos=Table.PortCentre;
 Globe->PlayerDistanceToGround=5.f;
 Globe->UpdateFoliageData();
 Globe->FoliageHandleTick();
 TestTrue(TEXT("Initial surface demand launches a worker"),Globe->FoliageGenerationInProgress);
 const double Deadline=FPlatformTime::Seconds()+8.;
 while (Globe->FoliageGenerationInProgress && FPlatformTime::Seconds()<Deadline)
 {
    FPlatformProcess::Sleep(.001f);
    Globe->FoliageHandleTick();
 }
 TestFalse(TEXT("Finished sector worker retired"),Globe->FoliageGenerationInProgress);
 for (int32 Frame=0;Frame<60;++Frame) Globe->FoliageHandleTick();
 TestFalse(TEXT("Idle sector does not redispatch"),Globe->FoliageGenerationInProgress);
 Globe->PlayerPos+=FVector(520,0,0);
 Globe->FoliageHandleTick();
 TestTrue(TEXT("Crossing a streaming cell schedules new work"),Globe->FoliageGenerationInProgress);
 Globe->CleanFoliage();
 for (auto* District:DistrictComponents)
    TestTrue(TEXT("Vegetation teardown preserves city instances"),IsValid(District) && District->IsRegistered());
 auto* Catalog=NewObject<UStarshatterGameDataSubsystem>(NewObject<UGameInstance>());
 FS_CampaignMission T4;
 if(!TestTrue(TEXT("T4 JSON loads for live-planet route check"),Catalog->ReadLooseMission(FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/01/Scenes/T4.json"),T4)))return false;
 const auto* Player=T4.Element.FindByPredicate([](const auto& E){return E.Player==1;});
 if(!TestNotNull(TEXT("T4 route available"),Player))return false;
 Terrain Ground(nullptr);
 Terrain Elevated(nullptr);
 const FVector Field(56000.,10517.5,-49000.);
 Elevated.RegisterRunway(Field);
 Elevated.RegisterRunway(Field+FVector(0.,600.,0.));
 for (double D : {-6000.,-2400.,0.,2400.,6000.})
    TestEqual(TEXT("Runway approach and departure keep the original datum"),Elevated.Height(Field.X+D,Field.Z-D),Field.Y);
 TestEqual(TEXT("Native terrain resumes outside the runway"),Elevated.Height(Field.X+13000.,Field.Z),0.);
 TestTrue(TEXT("Runway shoulder blends to native terrain"),FMath::IsNearlyEqual(Elevated.Height(Field.X+10200.,Field.Z),Field.Y*.5,.01));
 Ground.SetLiveSurface(Globe,Site+FVector(0,25000,0));
 SimRegion Region(nullptr,"Janek Station",SimRegion::REAL_SPACE);
 FVector Previous(25000,0,24);
 for(const auto& Source:Player->Navpoint)
 {
  Instruction Point(TCHAR_TO_UTF8(*Source.OrderRegionName),Source.ObjectiveLocation,Source.Action);
  TestTrue(TEXT("Live T4 waypoint prepared before Autonav"),SurfaceFlightRoute::PrepareWaypoint(Point,&Region,Region.GetName(),Previous,
      [&Ground](double X,double Y){return Ground.Height(-X,Y);}));
  const FVector P=Point.GetLocation();
  const double Height=Ground.Height(-P.X,P.Y);
  AddInfo(FString::Printf(TEXT("T4 %hs ground %.1f waypoint %.1f clearance %.1f"),Instruction::ActionName(Source.Action),Height,P.Z,P.Z-Height));
  TestTrue(TEXT("T4 marker and simulation waypoint clear the live planet"),P.Z>=Height+SurfaceFlightRoute::CruiseClearance-1.0);
 }
 return true;
}
#endif