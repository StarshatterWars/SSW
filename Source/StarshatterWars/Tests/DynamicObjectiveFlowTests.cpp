#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "DynamicMissionAI.h"
#include "PatrolRoute.h"
#include "EscortTactics.h"
#include "Instruction.h"
#include "AgentAI.h"
#include "ShipyardAI.h"
#include "ShipDesignRegistry.h"
#include "Sim.h"
#include "SimEvent.h"
#include "Kismet/GameplayStatics.h"
#include "LocalGameStateSave.h"
#include "Ship.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "OrbitalRegion.h"
#include "Mission.h"
#include "EconomyRuntime.h"
#include "TransactionAI.h"
#include "Serialization/JsonSerializer.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScreenTacticsTest,"Starshatter.Agents.ScreenTactics",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FScreenTacticsTest::RunTest(const FString&)
{
    using namespace SSWEscort;
    for (int32 I=1; I<=12; ++I)
    {
        const FVector Slot=Station(I,3000.);
        TestTrue(TEXT("Screen clears hull"),Slot.Size()>3000.);
        for(int32 K=1; K<I; ++K)
            TestTrue(TEXT("Stations separated"), FVector::Dist(Slot,Station(K,3000.))>800.);
    }
    TestTrue(TEXT("Ward attacker outranks nearby dogfight"), Threat(12000,11000,20000,true,false,false,false)>
        Threat(100,100,20000,false,true,true,true));
    TestTrue(TEXT("Closing threat intercepted"), Threat(5000,4500,20000,false,false,true,false)>0);
    TestEqual(TEXT("Passing contact ignored"), Threat(5000,4500,20000,false,false,false,false),0.);
    TestEqual(TEXT("Avoid chase away from ward"), Threat(5000,21000,20000,true,false,true,false),0.);
    TestTrue(TEXT("Keep similar current target"), Threat(5000,4500,20000,true,false,true,true)>
        Threat(4900,4400,20000,true,false,true,false));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicFactionGateTest,"Starshatter.Agents.DynamicFactionIsolation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDynamicFactionGateTest::RunTest(const FString&)
{
 const auto Old=ShipDesignRegistry::GetAll();ON_SCOPE_EXIT{ShipDesignRegistry::Clear();for(const auto& Pair:Old)ShipDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);};
 FShipDesign D;D.ShipName=TEXT("Faction fixture");D.ShipType=2;D.Category=EShipCategory::Fighter;D.ShipEmpire=EShipEmpire::All;D.BaseCost=100;D.CargoCapacity.Tonnes=1;ShipDesignRegistry::RegisterDesign(FName(TEXT("Faction fixture")),D);
 for(auto Empire:{EEMPIRE_NAME::Marakan,EEMPIRE_NAME::Dantari})
 {
  FS_PlayerGameInfo P;P.Rank=1;P.Empire=int32(Empire);
  FText Access;auto Commercial=D;Commercial.ShipEmpire=EShipEmpire::Neutral;
  TestTrue(TEXT("Neutral commercial hulls remain available across empire boundaries"),ShipyardAI::Eligible(P,Commercial,Access));
  Commercial.ShipEmpire=EShipEmpire::Terellian;TestFalse(TEXT("Neutral access does not unlock foreign military hulls"),ShipyardAI::Eligible(P,Commercial,Access));auto& H=P.HangarShips.AddDefaulted_GetRef();H.HullId=FGuid::NewGuid();H.Design=TEXT("Faction fixture");P.SelectedHangarHull=H.HullId;
  FDynamicAgentContext A;A.Empire=Empire;A.Id=FName(*StaticEnum<EEMPIRE_NAME>()->GetNameStringByValue(int64(Empire)));A.Level=5;A.System=TEXT("Solus");A.Region=TEXT("Jalah");A.Station=TEXT("Goliath");A.Pools={FName(*(A.Id.ToString()+TEXT("Security")))};FText Why;
  if(!TestTrue(TEXT("Own empire generates a faction-only assignment"),DynamicMissionAI::Generate(P,A,100000,Why)))return false;
  auto Offers=DynamicMissionAI::Offers(P,A.Id,100001);if(!TestEqual(TEXT("Faction offer visible"),Offers.Num(),1))return false;
  const int32 Id=Offers[0];TestTrue(TEXT("Faction job pays credits and promotion points"),DynamicMissionAI::Reward(P,Id)>0 && DynamicMissionAI::Points(P,Id)>0);
  P.Empire=int32(EEMPIRE_NAME::Terellian);TestFalse(TEXT("Copied offer cannot be accepted by rival empire"),DynamicMissionAI::CanUse(P,Id,Why));TestTrue(TEXT("Rival cannot see saved faction offer"),DynamicMissionAI::Offers(P,A.Id,100001).IsEmpty());
  TestFalse(TEXT("Rival cannot generate from officer"),DynamicMissionAI::Generate(P,A,100002,Why));
  A.Empire=EEMPIRE_NAME::Neutral;P.DynamicAssignmentsJson.Empty();TestFalse(TEXT("Neutral officer cannot launder faction-only policy"),DynamicMissionAI::Generate(P,A,100002,Why));
 }
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalRelayOffers,"Starshatter.Agents.LocalRelayOffers",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FLocalRelayOffers::RunTest(const FString&)
{
    const auto Old=ShipDesignRegistry::GetAll();
    ON_SCOPE_EXIT { ShipDesignRegistry::Clear(); for(const auto& Pair:Old) ShipDesignRegistry::RegisterDesign(Pair.Key,Pair.Value); };
    FShipDesign Fighter;
    Fighter.ShipName=TEXT("Relay test fighter");
    Fighter.BaseCost=100;
    Fighter.ShipType=2;
    Fighter.Category=EShipCategory::Fighter;
    Fighter.ShipEmpire=EShipEmpire::All;
    ShipDesignRegistry::RegisterDesign(FName(*Fighter.ShipName),Fighter);
    for (auto Empire : {EEMPIRE_NAME::Terellian,EEMPIRE_NAME::Marakan,EEMPIRE_NAME::Dantari})
    {
        FS_PlayerGameInfo Pilot;
        Pilot.Rank=1;
        Pilot.Empire=int32(Empire);
        auto& Hull=Pilot.HangarShips.AddDefaulted_GetRef();
        Hull.HullId=FGuid::NewGuid();
        Hull.Design=FName(*Fighter.ShipName);
        Pilot.SelectedHangarHull=Hull.HullId;
        FDynamicAgentContext Agent;
        Agent.Empire=Empire;
        Agent.Level=5;
        Agent.System=TEXT("Janus");
        Agent.Region=TEXT("Janek");
        Agent.Station=TEXT("Janek Station");
        Agent.Id=FName(Empire==EEMPIRE_NAME::Terellian ? TEXT("Security") :
            Empire==EEMPIRE_NAME::Marakan ? TEXT("MarakanSecurity") : TEXT("DantariSecurity"));
        Agent.Pools={Agent.Id};
        bool Found=false;
        for (int64 Now=300000; Now<300000+300*256 && !Found; Now+=300)
        {
            Pilot.DynamicAssignmentsJson.Empty();
            FText Why;
            if (!DynamicMissionAI::Generate(Pilot,Agent,Now,Why) ||
                !Pilot.DynamicAssignmentsJson.Contains(TEXT("CommsSatelliteRepair"))) continue;
            const auto Offers=DynamicMissionAI::Offers(Pilot,Agent.Id,Now+1);
            FS_CampaignMission Preview;
            Found=Offers.Num()==1 && DynamicMissionAI::Preview(Pilot,Offers[0],Preview) &&
                Preview.BriefingVoiceOver.Contains(TEXT("1 km")) && Preview.BriefingVoiceOver.Contains(TEXT("3 s")) &&
                !Preview.BriefingVoiceOver.Contains(TEXT("Meridian"));
        }
        TestTrue(Agent.Id.ToString(),Found);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIndependentObjectiveFlowTest,"Starshatter.Agents.IndependentObjectivesEndToEnd",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FIndependentObjectiveFlowTest::RunTest(const FString&)
{
 const auto Old=ShipDesignRegistry::GetAll();ON_SCOPE_EXIT{ShipDesignRegistry::Clear();for(const auto& Pair:Old)ShipDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);};
 for(const auto& Pair:TArray<TPair<FName,int32>>{{TEXT("Falcon"),2},{TEXT("Zodiac"),8},{TEXT("Prospector"),8},{TEXT("Cutlass"),2},{TEXT("Courier"),16},{TEXT("Fixture base"),32768}})
 {FShipDesign D;D.ShipName=Pair.Key.ToString();D.ShipType=Pair.Value;D.Category=Pair.Value==16?EShipCategory::Transport:Pair.Value==32768?EShipCategory::Station:Pair.Value==8?EShipCategory::Shuttle:EShipCategory::Fighter;D.ShipEmpire=EShipEmpire::All;D.BaseCost=100;D.NavSys.AddDefaulted();D.NavSys.Last().DesignName=TEXT("Flight");D.CargoCapacity.Tonnes=100;D.Mass=20;D.Scale=1;D.Integrity=1000;ShipDesignRegistry::RegisterDesign(Pair.Key,D);}

    TUniquePtr<Sim> Owned;
 if(!Sim::GetSim()){Owned=MakeUnique<Sim>(nullptr);}
 auto& S=*Sim::GetSim();auto* OldMission=S.mission;auto* OldRegion=S.active_region;auto* OldSystem=S.star_system;Mission Free(Mission::FreeFlightId);StarSystem System("Objective Janus",FVector::ZeroVector);OrbitalRegion Orbit(&System,"Objective Janek",0,1,1);auto* Region=new SimRegion(&S,&Orbit);S.regions.append(Region);S.mission=&Free;S.active_region=Region;S.star_system=&System;
 ON_SCOPE_EXIT{S.regions.remove(Region);S.mission=OldMission;S.active_region=OldRegion;S.star_system=OldSystem;delete Region;};
 auto* Pickup=S.CreateShip("Pickup","",ShipDesignRegistry::FindLegacy(FName(TEXT("Fixture base"))),"Objective Janek",FVector::ZeroVector,1);auto* Drop=S.CreateShip("Drop","",ShipDesignRegistry::FindLegacy(FName(TEXT("Fixture base"))),"Objective Janek",FVector(40000,0,0),1);
 if(!TestNotNull(TEXT("Pickup base"),Pickup) || !TestNotNull(TEXT("Delivery base"),Drop))return false;
 FString Text;FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("GameData/Agents/dynamic_jobs.json")));TSharedPtr<FJsonObject> Rules;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Rules);
 int32 Sequence=1000;
 for(const TCHAR* Key:{TEXT("LocalPatrol"),TEXT("RouteSweep"),TEXT("RaiderIntercept"),TEXT("ConvoyEscort"),TEXT("MiningCover"),TEXT("ConvoyScreen"),TEXT("StrikeLeader"),TEXT("DispatchCourier"),TEXT("PassengerRecovery"),TEXT("OreSupply"),TEXT("ConcentrateRun"),
    TEXT("Bounty"),TEXT("Salvage"),TEXT("MarakanBounty"),TEXT("MarakanSalvage"),
    TEXT("DantariBounty"),TEXT("DantariSalvage")})
 {
  const auto* V=Rules->GetArrayField(TEXT("Jobs")).FindByPredicate([&](const auto& Value){return Value->AsObject()->GetStringField(TEXT("Id"))==Key;});if(!V)return false;auto R=(*V)->AsObject();const FString Kind=R->GetStringField(TEXT("Kind"));
  const bool Freight=Kind==TEXT("Freight"),Ore=Kind==TEXT("OreDelivery"),Courier=Kind==TEXT("Courier"),Rescue=Kind==TEXT("Rescue");
  const bool Salvage=Kind==TEXT("Salvage"),Bounty=Kind==TEXT("Bounty");
  const bool Marakan=FString(Key).StartsWith(TEXT("Marakan"));
  const bool Dantari=FString(Key).StartsWith(TEXT("Dantari"));
  const FName Design=Courier?FName(TEXT("Courier")):Ore?FName(TEXT("Prospector")):(Freight || Rescue || Salvage)?FName(TEXT("Zodiac")):FName(TEXT("Falcon"));
  auto* Craft=S.CreateShip("Objective pilot","",ShipDesignRegistry::FindLegacy(Design),"Objective Janek",FVector::ZeroVector,Marakan?2:Dantari?3:1);if(!Craft)return false;Region->SetPlayerShip(Craft);
  ON_SCOPE_EXIT{Craft->SetCarrier(nullptr,nullptr);Region->SetPlayerShip(nullptr);S.DestroyShip(Craft);};
  FS_PlayerGameInfo P;P.Rank=1;P.Empire=int32(Marakan?EEMPIRE_NAME::Marakan:Dantari?EEMPIRE_NAME::Dantari:EEMPIRE_NAME::Terellian);P.Economy.Wallets.Add(FEconomyLedger::Pilot(),1000000);auto& H=P.HangarShips.AddDefaulted_GetRef();H.HullId=FGuid::NewGuid();H.Design=Design;P.SelectedHangarHull=H.HullId;
  const int32 Id=950000+(++Sequence);auto J=MakeShared<FJsonObject>();
  J->SetNumberField(TEXT("id"),Id);J->SetNumberField(TEXT("empire"),P.Empire);J->SetStringField(TEXT("agent"),TEXT("Objective officer"));J->SetStringField(TEXT("rule"),Key);J->SetStringField(TEXT("kind"),Kind);J->SetStringField(TEXT("title"),Key);J->SetStringField(TEXT("system"),TEXT("Objective Janus"));J->SetStringField(TEXT("region"),TEXT("Objective Janek"));J->SetStringField(TEXT("station"),TEXT("Drop"));
  for(const auto& N:TArray<TPair<FString,double>>{{TEXT("state"),0},{TEXT("elapsed"),0},{TEXT("stage"),0},{TEXT("credits"),5000},{TEXT("score"),25},{TEXT("seed"),1234},{TEXT("expires"),double(FDateTime::UtcNow().ToUnixTimestamp()+7200)}})J->SetNumberField(N.Key,N.Value);
  auto Root=MakeShared<FJsonObject>();Root->SetNumberField(TEXT("sequence"),Sequence);Root->SetArrayField(TEXT("jobs"),{MakeShared<FJsonValueObject>(J)});FJsonSerializer::Serialize(Root,TJsonWriterFactory<>::Create(&P.DynamicAssignmentsJson));
  AgentAI Journal;const FName Pilot(TEXT("Objective pilot"));const int32 Offer[]={Id};Journal.Request(Pilot,Offer,TEXT("Objective officer"));if(!TestTrue(FString(Key)+TEXT(" accepts"),Journal.Accept(Pilot,Id)))continue;
  FText Why;Craft->SetFlightPhase(EOPSMode::ACTIVE);Craft->SetCarrier(nullptr,nullptr);
  if(Courier || Freight){TestFalse(TEXT("Cargo cannot start from an empty in-flight pickup"),DynamicMissionAI::Start(S,P,Journal,Pilot,Id,Why));Craft->SetCarrier(Pickup,nullptr);Craft->SetFlightPhase(EOPSMode::DOCKED);}
  if(!TestTrue(FString(Key)+TEXT(" starts through real journal"),DynamicMissionAI::Start(S,P,Journal,Pilot,Id,Why))){AddError(Why.ToString());continue;}
  if (Kind==TEXT("ConvoyWatch"))
  {
   Craft->SetFlightPhase(EOPSMode::ACTIVE);
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   const FString Name=FString::Printf(TEXT("Job%d-Transport0"),Id);
   auto* LostShip=S.FindShip(TCHAR_TO_UTF8(*Name));
   if (!TestNotNull(TEXT("Convoy present"),LostShip)) return false;
   DynamicMissionAI::RecordLoss(P,Name);
   S.DestroyShip(LostShip);
   DynamicMissionAI::Advance(S,P,Journal,Pilot,179.);
   TestFalse(TEXT("Window still open"),Journal.IsCompleted(Pilot,Id));
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1.);
   TestEqual(TEXT("Two survivors paid"),int64(TransactionAI::Balance(P.Economy)),int64(1003333));
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1.);
   TestEqual(TEXT("No second payout"),int64(TransactionAI::Balance(P.Economy)),int64(1003333));
  }
  else if(Salvage || Bounty)
  {
   FS_CampaignMission Brief;
   TestTrue(TEXT("Contract route, risk and reward"),DynamicMissionAI::Preview(P,Id,Brief) &&
      Brief.Objective.Contains(TEXT("Risk")) && Brief.Objective.Contains(TEXT("5000 cr base")));
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   if(Salvage)
   {
    const FVector Wreck(18000,2000,0);
    const FName Box(*FString::Printf(TEXT("Dynamic courier %d"),Id));
    Craft->MoveTo(Wreck);
    DynamicMissionAI::Advance(S,P,Journal,Pilot,4);
    Craft->MoveTo(FVector::ZeroVector);
    DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
    Craft->MoveTo(Wreck);
    DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
    TestFalse(TEXT("Interrupted pickup resets"),Craft->HasCourierPackage(Box));
    DynamicMissionAI::Advance(S,P,Journal,Pilot,4);
    TestTrue(TEXT("Recovered recorder in hold"),Craft->HasCourierPackage(Box));
   }
   else
   {
    const FString Name=FString::Printf(TEXT("Job%d-Outlaw-%08X"),Id,1234u);
    auto* Outlaw=S.FindShip(TCHAR_TO_UTF8(*Name));
    if(!TestNotNull(TEXT("Named warrant target"),Outlaw))return false;
    TestTrue(TEXT("Opponent IFF"),Outlaw->GetIFF()!=Craft->GetIFF());
    S.DestroyShip(Outlaw);
    DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
    TestFalse(TEXT("Despawn cannot pay"),Journal.IsCompleted(Pilot,Id));
    Craft->MoveTo(FVector(18000,2000,10000));
    auto* Stats=ShipStats::Find(Craft->GetName());
    Stats->AddEvent(ESimEvent::GUNS_KILL,"Different ship");
    DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
    TestFalse(TEXT("Wrong target does not confirm"),P.DynamicAssignmentsJson.Contains(TEXT("Kill confirmed")));
    Stats->AddEvent(ESimEvent::MISSILE_KILL,TCHAR_TO_UTF8(*Name));
    DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
    TestTrue(TEXT("Correct target confirmed"),P.DynamicAssignmentsJson.Contains(TEXT("Kill confirmed")));
   }
   TestEqual(TEXT("No pay before return"),TransactionAI::Balance(P.Economy),int64(1000000));
   auto* State=NewObject<ULocalPilotState>();
   State->Pilot=P;
   State->Pilot.AgentJournalJson=Journal.SaveJournal();
   TArray<uint8> Bytes;
   if(!TestTrue(TEXT("Save before return"),UGameplayStatics::SaveGameToMemory(State,Bytes)))return false;
   auto* Reload=Cast<ULocalPilotState>(UGameplayStatics::LoadGameFromMemory(Bytes));
   if(!TestNotNull(TEXT("Reload before return"),Reload))return false;
   P=Reload->Pilot;
   if(!TestTrue(TEXT("Restore contract"),Journal.RestoreJournal(P.AgentJournalJson)))return false;
   Craft->ApplyCargoInventoryToManifest(P.Economy);
   Craft->MoveTo(FVector::ZeroVector);
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   TestEqual(TEXT("Base and time bonus only"),TransactionAI::Balance(P.Economy),
       int64(1005000)+R->GetIntegerField(TEXT("TimeBonusCredits")));
   TestTrue(TEXT("Return debrief"),DynamicMissionAI::Preview(P,Id,Brief) && Brief.Objective.Contains(TEXT("Completed.")));
   TestFalse(TEXT("Recorder removed"),Craft->HasCourierPackage(FName(*FString::Printf(TEXT("Dynamic courier %d"),Id))));
  }
  else if(Freight || Ore)
  {
   const FName Item=DataTableUtils::MakeValidName(Ore?TEXT("magnetite"):TEXT("industrial concentrate"));const FName Source(TEXT("Objective Janus/Pickup/Output")),Dest(TEXT("Objective Janus/Drop/Input"));
   auto* I=FEconomyLedger::CreateInventory(P.Economy,Source,FEconomyRuntime::IndustryOwner(),TEXT("Objective Janus"),1000);I->AskPrices.Add(Item,10);
   I=FEconomyLedger::CreateInventory(P.Economy,Dest,FEconomyRuntime::IndustryOwner(),TEXT("Objective Janus"),1000);I->DesiredStock.Add(Item,100);
   if(Freight)FEconomyLedger::Deposit(P.Economy,Source,Item,100,.5);
   else {Craft->SyncCargoInventory(P.Economy);FEconomyLedger::Deposit(P.Economy,Craft->GetCargoInventoryKey(),Item,R->GetNumberField(TEXT("CargoTonnes")),1);}
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   TestEqual(TEXT("Source pickup cannot credit destination"),FEconomyLedger::Quantity(P.Economy,Dest,Item),0.0);
   if(Freight){TestEqual(TEXT("Correct mass loaded for half-tonne units"),FEconomyLedger::Quantity(P.Economy,Craft->GetCargoInventoryKey(),Item),40.0);TestTrue(TEXT("Freight collateral held until delivery"),TransactionAI::Balance(P.Economy)<1000000);}
   Craft->SetCarrier(Drop,nullptr);Craft->SetFlightPhase(EOPSMode::DOCKED);DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   TestEqual(TEXT("Unload credits exactly contracted mass"),FEconomyLedger::Quantity(P.Economy,Dest,Item),Freight?40.:10.);
  }
  else if(Courier || Rescue)
  {
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   if(Rescue){auto* Survivor=S.FindShip(TCHAR_TO_UTF8(*FString::Printf(TEXT("Job%d-Survivors"),Id)));if(TestNotNull(TEXT("Real rescue shuttle spawns"),Survivor)){Craft->MoveTo(Survivor->GetLocation());DynamicMissionAI::Advance(S,P,Journal,Pilot,1);}}
   if (Rescue) TestTrue(TEXT("Saved rescue source and pickup"), DynamicMissionAI::RescueReport(P,Id).Contains(TEXT("Pickup confirmed")));
   TestTrue(TEXT("Package occupies physical cargo hold"),Craft->HasCourierPackage(FName(*FString::Printf(TEXT("Dynamic courier %d"),Id))));
   Craft->SetCarrier(nullptr,nullptr);Craft->SetFlightPhase(EOPSMode::ACTIVE);DynamicMissionAI::Advance(S,P,Journal,Pilot,1);TestFalse(TEXT("Travel alone is not delivery"),Journal.IsCompleted(Pilot,Id));
   Craft->SetCarrier(Drop,nullptr);Craft->SetFlightPhase(EOPSMode::DOCKED);DynamicMissionAI::Advance(S,P,Journal,Pilot,1);TestFalse(TEXT("Delivered sealed package is removed"),Craft->HasCourierPackage(FName(*FString::Printf(TEXT("Dynamic courier %d"),Id))));
  }
  else
  {
   Craft->SetFlightPhase(EOPSMode::ACTIVE);DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   const FString Prefix=FString::Printf(TEXT("Job%d-"),Id);TArray<Ship*> Enemies;Ship* Ward=nullptr;
   for(ListIter<Ship> Ships=Region->GetShips();++Ships;)if(FString(UTF8_TO_TCHAR(Ships->GetName())).StartsWith(Prefix)){if(Ships->GetIFF()!=Craft->GetIFF())Enemies.Add(Ships.value());else Ward=Ships.value();}
   TestTrue(TEXT("Combat objectives create actual hostiles"),Enemies.Num()>=2);
   if (Kind==TEXT("Escort") || Kind==TEXT("Defend"))
   {
    TestNotNull(TEXT("Transport spawned before raiders"),Ward);
    bool ThreatensWard=false, ThreatensPilot=false;
    for (Ship* Enemy:Enemies)
    {
     Instruction* Order=Enemy->GetNextNavPoint();
     ThreatensWard |= Order && Ward && Order->GetTarget()==Ward;
     ThreatensPilot |= Order && Order->GetTarget()==Craft;
    }
    TestTrue(TEXT("Raid splits between transport and pilot"), ThreatensWard && ThreatensPilot);
    if (Ward && Kind==TEXT("Escort"))
    {
     Ward->MoveTo(FVector(25000,1000,7000));
     DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
     Ward->MoveTo(FVector(32000,1000,7000));
    }
   }
   // A streaming gap is not a kill. This fixture runs without the world subsystem,
   // so replay its verified death notification explicitly before retiring the hull.
   if (Ward && Kind==TEXT("Escort"))
   {
    Region->GetShips().remove(Ward);
    DynamicMissionAI::Advance(S,P,Journal,Pilot,1.);
    TestTrue(TEXT("Unloaded escort waits"),P.DynamicAssignmentsJson.Contains(TEXT("restoreWait")));
    Region->GetShips().append(Ward);
   }
   for(auto* Enemy:Enemies) Region->GetShips().remove(Enemy);
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1.);
   TestFalse(TEXT("Missing raiders are not kills"),Journal.IsCompleted(Pilot,Id));
   TestTrue(TEXT("Pending roster stays in the journal"),P.DynamicAssignmentsJson.Contains(TEXT("restoreWait")));
   for(auto* Enemy:Enemies)
   {
    Region->GetShips().append(Enemy);
    TestTrue(TEXT("Confirmed death persisted"),DynamicMissionAI::RecordLoss(P,UTF8_TO_TCHAR(Enemy->GetName())));
    S.DestroyShip(Enemy);
   }
   DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   if (Kind==TEXT("Patrol"))
   {
    const SSWPatrol::FRoute Route(1234);
    TestFalse(TEXT("Raiders alone cannot complete CAP"),Journal.IsCompleted(Pilot,Id));
    Craft->MoveTo(Route.Offset[3]);
    DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
    TestFalse(TEXT("Out of order point ignored"),P.DynamicAssignmentsJson.Contains(TEXT("patrolFix")));
    for (int32 I=0; I<4; ++I)
    {
     Craft->MoveTo(Route.Offset[I]);
     DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
     TestFalse(TEXT("No payment before RTB"),Journal.IsCompleted(Pilot,Id));
    }
    Craft->MoveTo(Route.Offset[4]);
    DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
   }
  }
  TestTrue(FString(Key)+TEXT(" completes through simulation objective handler"),Journal.IsCompleted(Pilot,Id));const int64 Paid=TransactionAI::Balance(P.Economy);TestTrue(TEXT("Completion credits paid and bond refunded"),Paid>1000000);TestEqual(TEXT("Promotion points awarded"),P.PlayerPoints,25);
  if (Rescue)
  {
   FS_PlayerGameInfo Restored;
   Restored.DynamicAssignmentsJson = P.DynamicAssignmentsJson;
   const FString Report = DynamicMissionAI::RescueReport(Restored,Id);
   TestTrue(TEXT("Rescue delivery survives journal reload without a guessed count"),
       Report.Contains(TEXT("Delivered to")) && Report.Contains(TEXT("Headcount unknown")));
  }
  DynamicMissionAI::Advance(S,P,Journal,Pilot,100);TestEqual(TEXT("Repeated tick cannot duplicate payment"),TransactionAI::Balance(P.Economy),Paid);TestEqual(TEXT("Repeated tick cannot duplicate points"),P.PlayerPoints,25);
 }
 return true;
}
#endif
