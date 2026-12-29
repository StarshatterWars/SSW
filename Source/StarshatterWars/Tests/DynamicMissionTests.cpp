#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "DynamicMissionAI.h"
#include "Sensor.h"
#include "Engine/DataTable.h"
#include "StarshatterShipDesignSubsystem.h"
#include "ShipDesignRegistry.h"
#include "WeaponDesignRegistry.h"
#include "Kismet/GameplayStatics.h"
#include "LocalGameStateSave.h"
#include "PlayerSaveGame.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicMissionOfferTest,"Starshatter.Agents.IndependentJobsHangarAndPersistence",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDynamicMissionOfferTest::RunTest(const FString&)
{
 const auto Old=ShipDesignRegistry::GetAll();ON_SCOPE_EXIT{ShipDesignRegistry::Clear();for(const auto& Pair:Old)ShipDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);};
 FShipDesign Fighter;Fighter.ShipName=TEXT("Falcon");Fighter.ShipType=2;Fighter.Category=EShipCategory::Fighter;Fighter.ShipEmpire=EShipEmpire::All;Fighter.BaseCost=100;Fighter.CargoCapacity.Tonnes=1;ShipDesignRegistry::RegisterDesign(FName(TEXT("Falcon")),Fighter);
 FShipDesign Miner=Fighter;Miner.ShipName=TEXT("Prospector");Miner.ShipType=8;Miner.CargoCapacity.Tonnes=100;ShipDesignRegistry::RegisterDesign(FName(TEXT("Prospector")),Miner);
 auto* Save=NewObject<ULocalPilotState>();auto& P=Save->Pilot;P.Rank=1;P.Campaign=0;P.Empire=int32(EEMPIRE_NAME::Terellian);
 FDynamicAgentContext A;A.Id=TEXT("IndependentFixture");A.Name=TEXT("Agent");A.System=TEXT("Janus");A.Region=TEXT("Janek");A.Station=TEXT("Janus Transfer Station");A.Pools={TEXT("Security"),TEXT("Civil"),TEXT("Industry"),TEXT("Exploration")};A.Level=5;FText Reason;
 TestFalse(TEXT("No hangar craft means no independent job"),DynamicMissionAI::Generate(P,A,100000,Reason));TestTrue(TEXT("Missing craft is explained"),!Reason.IsEmpty());
 auto& H=P.HangarShips.AddDefaulted_GetRef();H.HullId=FGuid::NewGuid();H.Design=TEXT("Falcon");P.SelectedHangarHull=H.HullId;
 TestTrue(TEXT("Commissioned pilot gets work without a campaign"),DynamicMissionAI::Generate(P,A,100000,Reason));auto First=DynamicMissionAI::Offers(P,A.Id,100000);if(!TestEqual(TEXT("One stable offer per agent request"),First.Num(),1))return false;
 const int32 Id=First[0];TestTrue(TEXT("Reserved dynamic identity"),DynamicMissionAI::IsDynamic(Id));TestTrue(TEXT("Owned craft qualifies"),DynamicMissionAI::CanUse(P,Id,Reason));TestTrue(TEXT("Payout authored in JSON"),DynamicMissionAI::Reward(P,Id)>0);
 TestTrue(TEXT("Repeated request retains same outstanding job"),DynamicMissionAI::Generate(P,A,100001,Reason));TestEqual(TEXT("No duplicate generated job"),DynamicMissionAI::Offers(P,A.Id,100001)[0],Id);
 TArray<uint8> Bytes;TestTrue(TEXT("Offers serialize with player"),UGameplayStatics::SaveGameToMemory(Save,Bytes));auto* Reload=Cast<ULocalPilotState>(UGameplayStatics::LoadGameFromMemory(Bytes));if(!TestNotNull(TEXT("Offers reload"),Reload))return false;TestEqual(TEXT("Offer ID survives reload"),DynamicMissionAI::Offers(Reload->Pilot,A.Id,100001)[0],Id);
 H.bLost=true;TestFalse(TEXT("Destroyed hull invalidates acceptance"),DynamicMissionAI::CanUse(P,Id,Reason));H.bLost=false;
 P.Rank=0;TestFalse(TEXT("Saved job cannot bypass a reduced rank"),DynamicMissionAI::CanUse(P,Id,Reason));A.Id=TEXT("CadetFixture");TestFalse(TEXT("Independent work cannot bypass training rank gate"),DynamicMissionAI::Generate(P,A,100002,Reason));
 P.Rank=1;auto& M=P.HangarShips.AddDefaulted_GetRef();M.HullId=FGuid::NewGuid();M.Design=TEXT("Prospector");P.SelectedHangarHull=M.HullId;TSet<int32> Ids;
 for(int32 I=0;I<64;++I){A.Id=FName(*FString::Printf(TEXT("IndependentAgent%d"),I));if(DynamicMissionAI::Generate(P,A,200000+I,Reason)){const auto Offers=DynamicMissionAI::Offers(P,A.Id,200000+I);if(Offers.Num()){TestFalse(TEXT("Distinct jobs cannot reuse a payout identity"),Ids.Contains(Offers[0]));Ids.Add(Offers[0]);}}}
 TestTrue(TEXT("Jobs spread across distinct agents"),Ids.Num()>40);return true;
}

#include "AgentAI.h"
#include "Campaign.h"
#include "Sim.h"
#include "Ship.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "OrbitalRegion.h"
#include "Mission.h"
#include "Game.h"
#include "TransactionAI.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIndependentSurveyFlowTest,"Starshatter.Agents.IndependentSurveyAcceptRestartComplete",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FIndependentSurveyFlowTest::RunTest(const FString&)
{
    const auto PriorWeapons=WeaponDesignRegistry::GetAll();
    ON_SCOPE_EXIT
    {
        WeaponDesignRegistry::Clear();
        for(const auto& Pair:PriorWeapons)WeaponDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);
    };
    auto* Weapons=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_WeaponDesign.DT_WeaponDesign"));
    if(!TestNotNull(TEXT("Weapons for flight participants"),Weapons))return false;
    for(const auto& Pair:Weapons->GetRowMap())
        WeaponDesignRegistry::RegisterDesign(Pair.Key,*reinterpret_cast<const FWeaponDesign*>(Pair.Value));
 const auto Old=ShipDesignRegistry::GetAll();ON_SCOPE_EXIT{ShipDesignRegistry::Clear();for(const auto& Pair:Old)ShipDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);};
 FShipDesign D;D.ShipName=TEXT("Falcon");D.ShipType=2;D.Category=EShipCategory::Fighter;D.ShipEmpire=EShipEmpire::All;D.BaseCost=100;D.CargoCapacity.Tonnes=1;D.Integrity=1000;D.Mass=20;D.Scale=1;ShipDesignRegistry::RegisterDesign(FName(TEXT("Falcon")),D);

 auto* Rows=NewObject<UDataTable>();
 Rows->RowStruct=FShipDesign::StaticStruct();
 if(!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Rows,FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json")))return false;
 auto* Satellite=Rows->FindRow<FShipDesign>(TEXT("Relay1"),TEXT("Relay contract"));
 if(!TestNotNull(TEXT("Relay ship definition"),Satellite))return false;
 ShipDesignRegistry::RegisterDesign(FName(TEXT("Relay1")),*Satellite);
 for(const FName Key:{FName(TEXT("Courier")),FName(TEXT("Cutlass")),FName(TEXT("IM4300"))})
 {
  auto* Design=Rows->FindRow<FShipDesign>(Key,TEXT("Escort participant"));
  if(!TestNotNull(TEXT("Escort participant"),Design))return false;
  ShipDesignRegistry::RegisterDesign(Key,*Design);
 }
    TUniquePtr<Sim> Owned;
 if(!Sim::GetSim()){Owned=MakeUnique<Sim>(nullptr);}
 // Check the chapter pools and their faction-specific unlocks.
 struct FChapter { int32 Chapter; const char* System; const char* Region; EEMPIRE_NAME Faction=EEMPIRE_NAME::Terellian; int32 Unlock=0; };
 for (const auto& Case : TArray<FChapter>{{2,"Solus","Meridian"},{3,"Borova","Borova"},
                                           {4,"Jarnell","Adonis"},{5,"Jarnell","Adonis"},
    {2,"Solus","Jalah",EEMPIRE_NAME::Dantari},
    {3,"Borova","Borova",EEMPIRE_NAME::Marakan,910210},
    {4,"Loris","Loris",EEMPIRE_NAME::Marakan,910218},
    {5,"Garrison","Garrison",EEMPIRE_NAME::Marakan,910223}})
 {
  auto& Universe=*Sim::GetSim();
  auto* PriorMission=Universe.mission;
  auto* PriorRegion=Universe.active_region;
  auto* PriorSystem=Universe.star_system;
  Mission Scenario(Mission::FreeFlightId);
  Scenario.SetName("Watch route");
  StarSystem LocalSystem(Case.System,FVector::ZeroVector);
  OrbitalRegion Sector(&LocalSystem,Case.Region,0,1,1);
  auto* Local=new SimRegion(&Universe,&Sector);
  Universe.regions.append(Local);
  Universe.mission=&Scenario;
  Universe.active_region=Local;
  Universe.star_system=&LocalSystem;
  ON_SCOPE_EXIT{Universe.regions.remove(Local); Universe.mission=PriorMission;
      Universe.active_region=PriorRegion; Universe.star_system=PriorSystem; delete Local;};
  auto* Fighter=Universe.CreateShip("Watch pilot","",ShipDesignRegistry::FindLegacy(FName(TEXT("Falcon"))),
      Case.Region,FVector::ZeroVector,Case.Unlock ? 2 : 1);
  if(!TestNotNull(TEXT("Watch fighter"),Fighter))return false;
  Local->SetPlayerShip(Fighter);
  Fighter->SetFlightPhase(EOPSMode::ACTIVE);
  const int32 Expected=Case.Faction==EEMPIRE_NAME::Terellian && Case.Chapter==2 ? 7 : 2;
  int32 SupplyTrial=0;
  TSet<FString> Seen;
  for(int32 Trial=0; Trial<256 && Seen.Num()<Expected; ++Trial)
  {
   auto* State=NewObject<ULocalPilotState>();
   auto& PilotInfo=State->Pilot;
   PilotInfo.Empire=int32(Case.Faction);
   if(Case.Unlock)PilotInfo.MarkMissionCompleted(Campaign::SINGLE_MISSIONS,Case.Unlock);
   PilotInfo.Rank=1;
   auto& Hull=PilotInfo.HangarShips.AddDefaulted_GetRef();
   Hull.HullId=FGuid::NewGuid();
   Hull.Design=TEXT("Falcon");
   PilotInfo.SelectedHangarHull=Hull.HullId;
   PilotInfo.Economy.Wallets.Add(FEconomyLedger::Pilot(),50000);
   FDynamicAgentContext Desk;
   Desk.Id=FName(*FString::Printf(TEXT("Watch%d"),Trial));
   Desk.Empire=Case.Faction;
   Desk.System=UTF8_TO_TCHAR(Case.System);
   Desk.Region=UTF8_TO_TCHAR(Case.Region);
   Desk.Station=TEXT("Fleet command");
   Desk.Level=1;
   const TCHAR* Prefix=Case.Unlock ? TEXT("MarakanCampaign") :
       Case.Faction==EEMPIRE_NAME::Dantari ? TEXT("DantariWatch") : TEXT("AllianceWatch");
   Desk.Pools={FName(*FString::Printf(TEXT("%s%d"),Prefix,Case.Chapter))};
   FText Why;
   const int64 Now=1800000000LL+Trial*300LL;
   if(!TestTrue(TEXT("Chapter offer"),DynamicMissionAI::Generate(PilotInfo,Desk,Now,Why)))return false;
   const auto ListOfJobs=DynamicMissionAI::Offers(PilotInfo,Desk.Id,Now);
   if(!TestEqual(TEXT("One offer"),ListOfJobs.Num(),1))return false;
   FS_CampaignMission Brief;
   const int32 Job=ListOfJobs[0];
   if(!TestTrue(TEXT("Route briefing"),DynamicMissionAI::Preview(PilotInfo,Job,Brief)))return false;
   const bool RepairJob=Brief.Objective.Contains(TEXT("Remote repair"));
   const bool SupplyJob=Brief.Objective.Contains(TEXT("Supply escort:"));
   if(!SupplyJob && !RepairJob && !Brief.Objective.Contains(TEXT("Three relay holds")) && !Brief.Objective.Contains(TEXT("Two bearings")))continue;
   if(SupplyJob && SupplyTrial>=4)continue;
   const FString Outcome=SupplyJob ? Brief.MissionName+FString::FromInt(++SupplyTrial) : Brief.MissionName;
   if(Seen.Contains(Outcome))continue;
   Seen.Add(Outcome);
   TestTrue(TEXT("Risk and payout disclosed"),Brief.Objective.Contains(TEXT("Risk")) && Brief.Objective.Contains(TEXT("cr base")));
   TestEqual(TEXT("Chapter"),int32(Brief.NarrativeCampaignId),Case.Chapter);
   const FName Key(TEXT("Watch pilot"));
   AgentAI Logbook;
   Logbook.Request(Key,ListOfJobs,Desk.Id);
   Logbook.Accept(Key,Job);
   Fighter->MoveTo(FVector::ZeroVector);
   if(!TestTrue(TEXT("Begin route"),DynamicMissionAI::Start(Universe,PilotInfo,Logbook,Key,Job,Why)))return false;
   if(SupplyJob || RepairJob)
   {
    TestTrue(TEXT("No debrief for active mission"),DynamicMissionAI::Debrief(PilotInfo,Job).IsEmpty());
   }
   const auto ReloadProfile=[&]()
   {
    const FString Slot=TEXT("SSW_JobQA_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
    auto* Save=NewObject<UPlayerSaveGame>();
    Save->PlayerInfo=PilotInfo;
    Save->PlayerInfo.AgentJournalJson=Logbook.SaveJournal();
    if(!TestTrue(TEXT("Write isolated pilot slot"),UGameplayStatics::SaveGameToSlot(Save,Slot,0)))return false;
    ON_SCOPE_EXIT { UGameplayStatics::DeleteGameInSlot(Slot,0); };
    auto* Loaded=Cast<UPlayerSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot,0));
    if(!TestNotNull(TEXT("Read isolated pilot slot"),Loaded))return false;
    PilotInfo=Loaded->PlayerInfo;
    return TestTrue(TEXT("Restore mission journal"),Logbook.RestoreJournal(PilotInfo.AgentJournalJson));
   };
   if(SupplyJob)
   {
    DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,1.,true);
    const FString Name=FString::Printf(TEXT("Job%d-Ward"),Job);
    Ship* Courier=Universe.FindShip(TCHAR_TO_UTF8(*Name));
    if(!TestNotNull(TEXT("Relief transport spawned"),Courier))return false;
    if (PilotInfo.DynamicAssignmentsJson.Contains(TEXT("AllianceWatch2SupplyEscort")) && Courier->GetIFF()==1)
    {
     const FString WingName=FString::Printf(TEXT("Job%d-Wing"),Job);
     auto* Wing=Universe.FindShip(TCHAR_TO_UTF8(*WingName));
     if(!TestNotNull(TEXT("Last Mile second Falcon"),Wing))return false;
     TestTrue(TEXT("Wing protects the courier"),Wing->GetWard()==Courier);
    }
    const FString ReceiverName=FString::Printf(TEXT("Meridian Relief %d"),Job);
    Ship* Receiver=Universe.FindShip(TCHAR_TO_UTF8(*ReceiverName));
    if(!TestNotNull(TEXT("Receiving freighter spawned"),Receiver))return false;
    ON_SCOPE_EXIT { if(Ship* Remaining=Universe.FindShip(TCHAR_TO_UTF8(*ReceiverName))) Universe.DestroyShip(Remaining); };
    TestTrue(TEXT("Receiver has a quantum drive"),Receiver->GetQuantumDrive()!=nullptr);
    const FVector Relief(25000,1000,7000);
    if (SupplyTrial==4)
    {
     Courier->MoveTo(Relief);
     DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,599.);
     TestFalse(TEXT("Arrival exactly at deadline is late"),Logbook.IsCompleted(Key,Job));
     TestTrue(TEXT("Unstarted cargo diverted"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("1000 kg diverted")));
     TestEqual(TEXT("No payment for missed delivery"),TransactionAI::Balance(PilotInfo.Economy),int64(50000));
     continue;
    }
    Courier->MoveTo(Relief);
    // The first observation opens transfer, without crediting time spent en route.
    DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,SupplyTrial==1 ? 598. : 6.);
    TestTrue(TEXT("Transfer starts before cutoff"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("transferStartedAt")));
    TestFalse(TEXT("No retroactive unloading"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("unloadedKg")));
    Fighter->MoveTo(Relief+FVector(1000,0,0));
    DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,12.);
    TestTrue(TEXT("Two crates transferred"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("200/1000 kg")));
    if(!ReloadProfile())return false;
    if (SupplyTrial==1)
    {
     Universe.DestroyShip(Courier);
     Universe.DestroyShip(Receiver);
     TestNull(TEXT("Unloaded courier absent before resume"),Universe.FindShip(TCHAR_TO_UTF8(*Name)));
     TestNull(TEXT("Unloaded receiver absent before resume"),Universe.FindShip(TCHAR_TO_UTF8(*ReceiverName)));
    }
    DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,3.);
    if (SupplyTrial==1)
    {
     auto* RestoredWard=Universe.FindShip(TCHAR_TO_UTF8(*Name));
     if (!TestNotNull(TEXT("Courier restored after deadline"),RestoredWard)) return false;
     TestTrue(TEXT("Restored at transfer berth"),RestoredWard->GetLocation().Equals(Relief,1.));
     TestNotNull(TEXT("Receiver restored with active transfer"),Universe.FindShip(TCHAR_TO_UTF8(*ReceiverName)));
    }
    TestTrue(TEXT("Partial crate progress preserved"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("300/1000 kg")));
    const auto Reward=DynamicMissionAI::Reward(PilotInfo,Job);
    TestEqual(TEXT("No early reward"),TransactionAI::Balance(PilotInfo.Economy),int64(50000));
    if(SupplyTrial==2)
    {
     DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,35.);
     TestTrue(TEXT("Full consignment completed"),Logbook.IsCompleted(Key,Job));
     TestEqual(TEXT("Full reward"),TransactionAI::Balance(PilotInfo.Economy),int64(50000+Reward));
     const auto Score=PilotInfo.PlayerPoints;
     if(!ReloadProfile())return false;
     DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,2.,true);
     TestTrue(TEXT("Completion persisted"),Logbook.IsCompleted(Key,Job));
     TestTrue(TEXT("Delivery debrief survived reload"),DynamicMissionAI::Debrief(PilotInfo,Job).Contains(TEXT("1000 kg delivered")));
     TestEqual(TEXT("No duplicate payout after reload"),TransactionAI::Balance(PilotInfo.Economy),int64(50000+Reward));
     TestEqual(TEXT("No duplicate score after reload"),PilotInfo.PlayerPoints,Score);
     continue;
    }
    if(SupplyTrial==3)
    {
     TestTrue(TEXT("Courier destroyed"),DynamicMissionAI::RecordLoss(PilotInfo,Name));
     DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,1.);
     TestTrue(TEXT("Loss reported"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("300 kg delivered, 700 kg lost, 0 kg diverted")));
     TestEqual(TEXT("Credit delivered crates only"),TransactionAI::Balance(PilotInfo.Economy),int64(50000+Reward*3/10));
     continue;
    }
    Fighter->MoveTo(FVector::ZeroVector);
    DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,34.);
    TestFalse(TEXT("Receiver waits past deadline for final crate"),Logbook.IsCompleted(Key,Job));
    TestTrue(TEXT("Transfer continues without escort"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("900/1000 kg")));
    DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,1.);
    TestTrue(TEXT("Delivery completes after deadline"),Logbook.IsCompleted(Key,Job));
    TestTrue(TEXT("Only escorted crates paid"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("1000 kg delivered, 0 kg lost, 0 kg diverted. 300 kg escorted")));
    DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,1.);
    TestEqual(TEXT("Three crates paid once"),TransactionAI::Balance(PilotInfo.Economy),int64(50000+Reward*3/10));
    continue;
   }
   if(RepairJob)
   {
    Fighter->SetEMCON(3);
    const auto Step=[&](int32 Count)
    {
     for(int32 I=0;I<Count;++I) DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,1.,true);
    };
    Step(1);
    const FString Target=FString::Printf(TEXT("Job%d-Relay"),Job);
    Ship* Relay=Universe.FindShip(TCHAR_TO_UTF8(*Target));
    if(!TestNotNull(TEXT("Service target spawned"),Relay)) return false;
    TestFalse(TEXT("Outage begins with no data link"),Relay->CanShareTracks());
    const FVector Near=Relay->GetLocation()-FVector(Relay->GetRadius()+Fighter->GetRadius()+500.,0.,0.);
    Fighter->MoveTo(Near);
    Step(4);
    Fighter->MoveTo(FVector::ZeroVector);
    Step(1);
    Fighter->MoveTo(Near);
    Step(1);
    TestFalse(TEXT("Interrupted reset does not count"),Relay->CanShareTracks());
    Step(4);
    TestTrue(TEXT("Remote reset restores link"),Relay->CanShareTracks());
    if(!ReloadProfile())return false;
    Universe.DestroyShip(Relay);
    Step(1);
    Relay=Universe.FindShip(TCHAR_TO_UTF8(*Target));
    if (!TestNotNull(TEXT("Recreate relay before verification"),Relay)) return false;
    TestTrue(TEXT("Restored radio remembers reset"),Relay->CanShareTracks());
    Relay->GetSensor()->SetPowerOff();
    Step(4);
    Fighter->MoveTo(FVector::ZeroVector);
    Step(1);
    TestFalse(TEXT("No home credit with offline sensor"),Logbook.IsCompleted(Key,Job));
    Fighter->MoveTo(Near);
    Relay->GetSensor()->SetPowerOn();
    Step(3);
    TestTrue(TEXT("Verified signal requests return"),PilotInfo.DynamicAssignmentsJson.Contains(TEXT("Signal confirmed")));
   }
   else
   {
    const FVector Fixes[]={FVector(18000,2000,0),FVector(-9000,2750,15588),FVector(-9000,3500,-15588)};
    for(const auto& Fix:Fixes)
    {
     Fighter->MoveTo(Fix);
     for(int32 Tick=0;Tick<5;++Tick)DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,1.);
    }
   }
   TestEqual(TEXT("No pay until return"),TransactionAI::Balance(PilotInfo.Economy),int64(50000));
   Fighter->MoveTo(FVector::ZeroVector);
   DynamicMissionAI::Advance(Universe,PilotInfo,Logbook,Key,1.);
   TestTrue(TEXT("Recovered"),Logbook.IsCompleted(Key,Job));
   const int64 Final=TransactionAI::Balance(PilotInfo.Economy);
   TestTrue(TEXT("Paid"),Final>50000);
   if (RepairJob)
   {
    if (!ReloadProfile())return false;
    TestTrue(TEXT("Saved relay debrief"),DynamicMissionAI::Debrief(PilotInfo,Job).Contains(TEXT("Relay link verified")));
   }
   State->Pilot.AgentJournalJson=Logbook.SaveJournal();
   TArray<uint8> Data;
   UGameplayStatics::SaveGameToMemory(State,Data);
   auto* Restored=Cast<ULocalPilotState>(UGameplayStatics::LoadGameFromMemory(Data));
   if(!TestNotNull(TEXT("Reload completed contract"),Restored))return false;
   AgentAI RestoredLog;
   TestTrue(TEXT("Restored journal"),RestoredLog.RestoreJournal(Restored->Pilot.AgentJournalJson));
   DynamicMissionAI::Advance(Universe,Restored->Pilot,RestoredLog,Key,1.);
   TestEqual(TEXT("No duplicate payout"),TransactionAI::Balance(Restored->Pilot.Economy),Final);
   TestTrue(TEXT("Debrief"),DynamicMissionAI::Preview(Restored->Pilot,Job,Brief) && Brief.Objective.Contains(TEXT("Completed.")));
  }
  TestEqual(TEXT("All chapter signal and relay jobs"),Seen.Num(),Expected);
 }
 auto& S=*Sim::GetSim();auto* Previous=S.mission;auto* OldRegion=S.active_region;auto* OldSystem=S.star_system;
 Mission Free(Mission::FreeFlightId);Free.SetName("Independent fixture");StarSystem System("Independent Janus",FVector::ZeroVector);OrbitalRegion Orbit(&System,"Independent Janek",0,1,1);auto* Region=new SimRegion(&S,&Orbit);S.regions.append(Region);S.mission=&Free;S.active_region=Region;S.star_system=&System;
 ON_SCOPE_EXIT{S.regions.remove(Region);S.mission=Previous;S.active_region=OldRegion;S.star_system=OldSystem;delete Region;};
 auto* Craft=S.CreateShip("Independent pilot","",ShipDesignRegistry::FindLegacy(FName(TEXT("Falcon"))),"Independent Janek",FVector::ZeroVector,1);if(!TestNotNull(TEXT("Owned live fighter"),Craft))return false;Region->SetPlayerShip(Craft);Craft->SetFlightPhase(EOPSMode::ACTIVE);
 auto* Save=NewObject<ULocalPilotState>();auto& P=Save->Pilot;P.Rank=1;P.Campaign=0;auto& H=P.HangarShips.AddDefaulted_GetRef();H.HullId=FGuid::NewGuid();H.Design=TEXT("Falcon");P.SelectedHangarHull=H.HullId;P.Economy.Wallets.Add(FEconomyLedger::Pilot(),50000);
 FDynamicAgentContext Agent;Agent.Id=TEXT("IndependentSurveyAgent");Agent.System=TEXT("Independent Janus");Agent.Region=TEXT("Independent Janek");Agent.Station=TEXT("Orion");Agent.Pools={TEXT("Exploration")};Agent.Level=1;FText Reason;
 if(!TestTrue(TEXT("Independent survey generated with no campaign"),DynamicMissionAI::Generate(P,Agent,FDateTime::UtcNow().ToUnixTimestamp(),Reason)))return false;const auto Offers=DynamicMissionAI::Offers(P,Agent.Id,FDateTime::UtcNow().ToUnixTimestamp());if(!TestEqual(TEXT("Survey offer"),Offers.Num(),1))return false;const int32 Id=Offers[0];const FName Pilot(TEXT("Independent pilot"));AgentAI Journal;
 TestNotNull(TEXT("Agent presents job"),Journal.Request(Pilot,Offers,Agent.Id));TestTrue(TEXT("Accept"),Journal.Accept(Pilot,Id));if(!TestTrue(TEXT("Start uses owned craft without loading a campaign"),DynamicMissionAI::Start(S,P,Journal,Pilot,Id,Reason)))return false;
 TestFalse(TEXT("Repeated Start cannot reset running objectives"),DynamicMissionAI::Start(S,P,Journal,Pilot,Id,Reason));
 TestTrue(TEXT("Active job remains visible after original offer expiry"),DynamicMissionAI::Offers(P,Agent.Id,FDateTime::UtcNow().ToUnixTimestamp()+86400).Contains(Id));
 const FString BeforeRefresh=P.DynamicAssignmentsJson;
 TestTrue(TEXT("Expired original offer cannot generate a duplicate while job runs"),DynamicMissionAI::Generate(P,Agent,FDateTime::UtcNow().ToUnixTimestamp()+86400,Reason));
 TestEqual(TEXT("Refresh preserves active objectives exactly"),P.DynamicAssignmentsJson,BeforeRefresh);
 const FVector Origin=Craft->GetLocation();DynamicMissionAI::Advance(S,P,Journal,Pilot,1);
 // Reload the job and journal after the first point is provisioned.
 P.AgentJournalJson=Journal.SaveJournal();TArray<uint8> Bytes;TestTrue(TEXT("Active independent job saves"),UGameplayStatics::SaveGameToMemory(Save,Bytes));auto* Reload=Cast<ULocalPilotState>(UGameplayStatics::LoadGameFromMemory(Bytes));if(!TestNotNull(TEXT("Job reload"),Reload))return false;P=Reload->Pilot;TestTrue(TEXT("Journal reload"),Journal.RestoreJournal(P.AgentJournalJson));
 FS_CampaignMission Preview;if(!TestTrue(TEXT("Generated objective type is available"),DynamicMissionAI::Preview(P,Id,Preview)))return false;const int32 Count=Preview.MissionType==EMissionType::RECON?4:3;AddInfo(Preview.MissionName);
 TestTrue(TEXT("Dynamic assignment uses its generated briefing text"), Preview.BriefingVoiceOver.IsEmpty());
 TestTrue(TEXT("Dynamic assignment does not inherit the free-flight recording"), Preview.BriefingVoiceOverAssets.IsEmpty());
 Mission Briefing(Id);
 Briefing.SetObjective(TCHAR_TO_UTF8(*Preview.Objective));
 Briefing.SetSituation(TCHAR_TO_UTF8(*Preview.Sitrep));
 TestTrue(TEXT("The briefing caption includes the generated objective"), Briefing.GetBriefingCaptionText().Contains(Preview.Objective));
 for(int32 I=0;I<Count;++I){const double Angle=I*2*PI/Count;Craft->MoveTo(Origin+FVector(FMath::Cos(Angle)*18000,2000+I*750,FMath::Sin(Angle)*18000));DynamicMissionAI::Advance(S,P,Journal,Pilot,1);}
 TestTrue(TEXT("Actual point visits complete job after restart"),Journal.IsCompleted(Pilot,Id));const int64 Paid=TransactionAI::Balance(P.Economy);TestTrue(TEXT("Base and time bonus paid"),Paid>50000);DynamicMissionAI::Advance(S,P,Journal,Pilot,100);TestEqual(TEXT("Repeated tick cannot pay twice"),TransactionAI::Balance(P.Economy),Paid);TestEqual(TEXT("Campaign remains unassigned"),P.Campaign,0);return true;
}
#endif
