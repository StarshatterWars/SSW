#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "StandaloneMissionCatalog.h"
#include "AgentCatalogSubsystem.h"
#include "AgentMissionRules.h"
#include "FactionBriefingCatalog.h"
#include "FactionTrainingCatalog.h"
#include "TrainingTestRules.h"
#include "Campaign.h"
#include "Misc/PackageName.h"
#include "Sound/SoundWave.h"
#include "MissionArcRules.h"
#include "AgentAI.h"
#include "MissionRewardRules.h"
#include "StarshatterGameDataSubsystem.h"
#include "StarshatterShipDesignSubsystem.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "ShipDesignRegistry.h"
#include "WeaponDesignRegistry.h"
#include "Mission.h"
#include "MissionElement.h"
#include "Engine/GameInstance.h"
#include "Engine/DataTable.h"
#include "Serialization/JsonSerializer.h"
#include "JsonObjectConverter.h"

namespace
{
void CheckMarakanBriefing(FAutomationTestBase& Test, const Mission& Model, const FS_CampaignMission& Row)
{
    if (Row.RequiredEmpire != EEMPIRE_NAME::Marakan)
        return;

    Test.TestEqual(Row.MissionName + TEXT(" uses Mateo for the briefing"),
        Model.GetRadioBriefingSpeaker(), FString(TEXT("Mateo")));
    Test.TestEqual(Row.MissionName + TEXT(" uses the recorded transcript for captions"),
        Model.GetBriefingCaptionText(), Row.BriefingVoiceOver);
    const FString Recording = Model.GetBriefingVoiceOverAsset(TEXT("Mateo"));
    auto* Audio = Recording.IsEmpty() ? nullptr : LoadObject<USoundWave>(nullptr, *Recording);
    Test.TestTrue(Row.MissionName + TEXT(" resolves to a playable recording"), Audio && Audio->GetDuration() > 4.f);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCampaignHeaderInformationTest,"Starshatter.Campaign.HeaderInformationJsonParity",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FCampaignHeaderInformationTest::RunTest(const FString&)
{
 const FString Path=FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/campaign_information.json");FString Text;TSharedPtr<FJsonObject> Root;
 if(!TestTrue(TEXT("Header information readable"),FFileHelper::LoadFileToString(Text,*Path)) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root) || !Root)return false;
 TArray<TSharedPtr<FJsonValue>> Headers;
 auto* Data=NewObject<UStarshatterGameDataSubsystem>(NewObject<UGameInstance>());Data->CampaignDataTable=NewObject<UDataTable>();Data->CampaignDataTable->RowStruct=FS_Campaign::StaticStruct();
 for(int32 I=1;I<=5;++I)
 {
  Data->CampaignDataTable->EmptyTable();const FString File=FPaths::ProjectContentDir()/FString::Printf(TEXT("GameData/Campaigns/%02d/campaign.json"),I);const FTCHARToUTF8 Name(*File);Data->LoadCampaignData(Name.Get(),true);
  if(!TestEqual(TEXT("Original campaign parses without changing its asset"),Data->CampaignDataTable->GetRowMap().Num(),1))return false;
  const auto& Row=*reinterpret_cast<const FS_Campaign*>(Data->CampaignDataTable->GetRowMap().CreateConstIterator().Value());auto H=MakeShared<FJsonObject>();
  H->SetNumberField(TEXT("CampaignId"),I);H->SetStringField(TEXT("Empire"),TEXT("Terellian"));H->SetStringField(TEXT("Name"),Row.Name);
  H->SetStringField(TEXT("Description"),Row.Description);H->SetStringField(TEXT("Situation"),Row.Situation);H->SetStringField(TEXT("Start"),Row.Start);
  H->SetStringField(TEXT("System"),Row.System);H->SetStringField(TEXT("Region"),Row.Region);H->SetStringField(TEXT("MainImage"),Row.MainImage);
  H->SetBoolField(TEXT("Scripted"),Row.bScripted);H->SetBoolField(TEXT("Sequential"),Row.bSequential);H->SetBoolField(TEXT("Available"),Row.bAvailable);
  TArray<TSharedPtr<FJsonValue>> Orders;for(const auto& Order:Row.Orders)Orders.Add(MakeShared<FJsonValueString>(Order));H->SetArrayField(TEXT("Orders"),Orders);Headers.Add(MakeShared<FJsonValueObject>(H));
 }
 if(FParse::Param(FCommandLine::Get(),TEXT("SSWExportCampaignInformation")))
 {for(const auto& Existing:Root->GetArrayField(TEXT("campaigns")))if(Existing->AsObject()->GetStringField(TEXT("Empire"))!=TEXT("Terellian"))Headers.Add(Existing);Root->SetArrayField(TEXT("campaigns"),Headers);FJsonSerializer::Serialize(Root.ToSharedRef(),TJsonWriterFactory<>::Create(&Text));if(!TestTrue(TEXT("Only header information exported; embedded collections omitted"),FFileHelper::SaveStringToFile(Text,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)))return false;}
 const auto& Actual=Root->GetArrayField(TEXT("campaigns"));if(!TestEqual(TEXT("Five original and seven faction headers present"),Actual.Num(),12))return false;
 for(int32 I=0;I<5;++I)
 {
  FString A,B;FJsonSerializer::Serialize(Actual[I]->AsObject().ToSharedRef(),TJsonWriterFactory<>::Create(&A));FJsonSerializer::Serialize(Headers[I]->AsObject().ToSharedRef(),TJsonWriterFactory<>::Create(&B));
  TestEqual(TEXT("Exact header briefing parity with original DEF"),A,B);
  for(const TCHAR* Embedded:{TEXT("Action"),TEXT("Zone"),TEXT("Missions"),TEXT("Combatant")})TestFalse(TEXT("Information JSON does not embed campaign simulation arrays"),Actual[I]->AsObject()->HasField(Embedded));
 }
 for(int32 I=5;I<Actual.Num();++I)
 {
  const auto H=Actual[I]->AsObject();
  for(const TCHAR* Field:{TEXT("Name"),TEXT("Description"),TEXT("Situation"),TEXT("Start"),TEXT("System"),TEXT("Region"),TEXT("MainImage")})
   TestFalse(*FString::Printf(TEXT("Faction header has readable %s"),Field),H->GetStringField(Field).IsEmpty());
  TestTrue(TEXT("Faction objectives are populated"),H->GetArrayField(TEXT("Orders")).Num()>0);
  TestTrue(TEXT("Faction chapter uses explicit availability"),H->HasField(TEXT("Available")));
 }
 TestEqual(TEXT("Faction introductions are separate header variants"),FactionBriefingCatalog::All().Num(),7);
 const auto* Introduction = FactionBriefingCatalog::Find(TEXT("MarakanTraining"));
 if (TestNotNull(TEXT("Marakan has a training introduction"), Introduction))
 {
    TestEqual(TEXT("Marakan uses its own campaign movie"), Introduction->IntroScene, FString(TEXT("HegemonyFlightInduction")));
    TestTrue(TEXT("Marakan intro media exists"), FPaths::FileExists(FPaths::ProjectContentDir() /
        TEXT("Movies/Campaign01/HegemonyFlightInduction.mp4")));
 }
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFactionStoryMissionTest,"Starshatter.Mission.FactionStoriesAndIsolation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFactionStoryMissionTest::RunTest(const FString&)
{
 TArray<FS_CampaignMissionList> Lists;TArray<FS_CampaignMission> Rows;FString Error;
 if(!TestTrue(TEXT("All standalone missions load directly from JSON"),StandaloneMissionCatalog::Load(FPaths::ProjectContentDir()/TEXT("GameData/Missions"),Lists,Rows,Error))){AddError(Error);return false;}
 TestEqual(TEXT("Standalone catalog including both Endgame arcs"),Rows.Num(),94);
 const auto* Passage = Rows.FindByPredicate([](const auto& Row){ return Row.Id == 61; });
 if (!TestNotNull(TEXT("Open Passage loads"), Passage)) return false;
 TestTrue(TEXT("Selectable escort"), Passage->DisplayType == EMissionDisplayType::PlayerMission &&
     Passage->MissionType == EMissionType::ESCORT_FREIGHT);
 TestTrue(TEXT("Pilot flies a Falcon"), Passage->Element.ContainsByPredicate([](const auto& E){
     return E.Player == 1 && E.Design == TEXT("Falcon") && E.IFFCode == 1;
 }));
 for (const FString& Name : {FString(TEXT("Vigil")), FString(TEXT("Breakwater"))})
 {
     TestTrue(TEXT("Both captains start neutral"), Passage->Element.ContainsByPredicate([&](const auto& E){
         return E.Name == Name && E.IFFCode == 0;
     }));
 }
 TestTrue(TEXT("Breakwater joins the escort"), Passage->Event.ContainsByPredicate([](const auto& E){
     return E.EventShip == TEXT("Breakwater") && E.EventType == MISSIONEVENT_TYPE::IFF &&
         E.EventNParams == 1 && E.EventParam.IsValidIndex(0) && E.EventParam[0] == 1;
 }));
 TestTrue(TEXT("Freighter must enter the carrier screen"), Passage->Event.ContainsByPredicate([](const auto& E){
     return E.EventId == 20 && E.EventTrigger == MISSIONEVENT_TRIGGER::TRIGGER_RANGE &&
         E.TriggerShip == TEXT("Lantern") && E.TriggerTarget == TEXT("Orion") &&
         E.TriggerNParams == 1 && E.TriggerParam.IsValidIndex(0) && E.TriggerParam[0] == 12000;
 }));
 const auto HasDependencies = [Passage](int32 Id, MISSIONEVENT_TYPE Type, MISSIONEVENT_TRIGGER Trigger,
     const TArray<int32>& Required, int32 Result)
 {
     return Passage->Event.ContainsByPredicate([&](const auto& E){
         if (E.EventId != Id || E.EventType != Type || E.EventTrigger != Trigger ||
             E.TriggerNParams != Required.Num() || E.TriggerParam.Num() < Required.Num()) return false;
         for (int32 Index = 0; Index < Required.Num(); ++Index)
             if (E.TriggerParam[Index] != Required[Index]) return false;
         if (Type == MISSIONEVENT_TYPE::MESSAGE) return E.EventDelay == 4;
         return E.EventNParams == 1 && E.EventParam.IsValidIndex(0) && E.EventParam[0] == Result;
     });
 };
 TestTrue(TEXT("Handoff waits for arrival"), HasDependencies(22, MISSIONEVENT_TYPE::MESSAGE,
     MISSIONEVENT_TRIGGER::TRIGGER_EVENT_ALL, {20,-10,-11,-12,-13}, 0));
 TestTrue(TEXT("Handoff cannot override a loss"), HasDependencies(21, MISSIONEVENT_TYPE::END_MISSION,
     MISSIONEVENT_TRIGGER::TRIGGER_EVENT_ALL, {22,-10,-11,-12,-13}, 1));
 TestTrue(TEXT("Any breach ends the mission"), HasDependencies(14, MISSIONEVENT_TYPE::END_MISSION,
     MISSIONEVENT_TRIGGER::TRIGGER_EVENT_ANY, {10,11,12,13}, -1));
 auto* Agents=NewObject<UAgentCatalogSubsystem>(NewObject<UGameInstance>());Agents->LoadCatalog();
 const bool OwnShips=ShipDesignRegistry::GetAll().IsEmpty(),OwnWeapons=WeaponDesignRegistry::GetAll().IsEmpty();
 ON_SCOPE_EXIT{if(OwnShips)ShipDesignRegistry::Clear();if(OwnWeapons)WeaponDesignRegistry::Clear();};
 if(OwnWeapons)NewObject<UStarshatterWeaponDesignSubsystem>(NewObject<UGameInstance>())->LoadWeaponDesigns();
 if(OwnShips)NewObject<UStarshatterShipDesignSubsystem>(NewObject<UGameInstance>())->LoadAll(false);
 Mission PassageModel(Passage->Id);
 if (!TestTrue(TEXT("Open Passage provisions through the briefing loader"), PassageModel.LoadFromCampaignMissionData(*Passage))) return false;
 TestNotNull(TEXT("Open Passage has a flyable player"), PassageModel.GetPlayer());
 const auto* Screen=PassageModel.FindElement("Pickets");
 const auto* Raid=PassageModel.FindElement("Raiders");
 if (!Screen || !Raid) return false;
 TestTrue(TEXT("Picket profile reaches mission loader"),Screen->Doctrine.DetectionMs==1800 &&
    Screen->Doctrine.TargetingMs==1200 && Screen->Doctrine.EvasionMs==1500 &&
    Screen->Doctrine.FighterReleasePercent==85 && Screen->Doctrine.CapitalReleasePercent==90);
 TestTrue(TEXT("Same design in a different flight inherits defaults"),Raid->Doctrine.FighterReleasePercent==-1 &&
    Raid->Doctrine.DetectionMs==-1 && Raid->Doctrine.InitialEMCON==0);
 TestTrue(TEXT("All scripted events survive provisioning"), PassageModel.GetEvents().size() == Passage->Event.Num());
 int32 Factions=0,Dantari=0;TSet<int32> MarakanCampaigns;
 for(const auto& Row:Rows)
 {
  if (Row.Id>=64 && Row.Id<=69)
  {
   const bool Alliance=Row.Id%2==0;
   TestTrue(TEXT("Endgame mini-campaign"),Row.StoryCampaignId==0 && Row.NarrativeCampaignId==0 &&
       Row.RequiredEmpire==(Alliance?EEMPIRE_NAME::Terellian:EEMPIRE_NAME::Marakan) &&
       Row.MissionSystem==(Alliance?TEXT("Marak"):TEXT("Jarnell")) && Row.MissionRegion==Row.MissionSystem);
   Mission Sortie(Mission::RegionalAgentMissionOffset+Row.Id);
   if(!TestTrue(TEXT("Endgame provisions"),Sortie.LoadFromCampaignMissionData(Row)))return false;
   TestNotNull(TEXT("Playable strike flight"),Sortie.GetPlayer());
   int32 Grid=0,Carriers=0,Raiders=0;
   for(const auto& E:Row.Element)
   {
    TestNotNull(*E.Design,ShipDesignRegistry::Find(FName(*E.Design)));
    if(E.Design==TEXT("GOD"))++Grid;
    if(E.Design==(Alliance?TEXT("Orion"):TEXT("Dragon")))++Carriers;
    const bool Raider=E.Name.StartsWith(TEXT("Dagger ")) || E.Name.StartsWith(TEXT("Sabre "));
    if(Raider)
    {
     ++Raiders;
     TestTrue(TEXT("Opposing strike craft"),E.Design==(Alliance?TEXT("Avenger"):TEXT("Thunderbolt")));
    }
    const bool Enemy=Raider || E.Design==TEXT("GOD");
    TestEqual(*FString::Printf(TEXT("Mission %d IFF for %s"),Row.Id,*E.Name),int32(E.IFFCode),Enemy?(Alliance?2:1):(Alliance?1:2));
   }
   TestEqual(TEXT("Escort raiders"),Raiders,Row.Id>=68?8:0);
   TestEqual(TEXT("Full grid"),Grid,24);
   TestEqual(TEXT("Carrier deployment"),Carriers,Row.Id==66 || Row.Id==67 ? 1 : 2);
   continue;
  }
  if (Row.Id==62 || Row.Id==63)
  {
   const bool Alliance=Row.Id==62;
   const auto Owner=Alliance?EEMPIRE_NAME::Terellian:EEMPIRE_NAME::Marakan;
   const auto* Officer=Agents->FindAgent(Alliance?TEXT("JarnellWatch"):TEXT("MarakWatch"));
   TestTrue(TEXT("Optional carrier mission has a local officer"),Officer && Officer->MissionIds.Contains(Row.Id) &&
       Officer->System==Row.MissionSystem && Officer->Empire==Owner && Row.RequiredEmpire==Owner);
   TestTrue(TEXT("Flight is faction exclusive"),AgentMissionRules::FactionAllows(Owner,Row) &&
       !AgentMissionRules::FactionAllows(Alliance?EEMPIRE_NAME::Marakan:EEMPIRE_NAME::Terellian,Row));
   TestTrue(TEXT("No campaign progression or story prerequisite"),Row.StoryCampaignId==0 && Row.NarrativeCampaignId==0 &&
       Row.StoryPoints==0 && Row.CounterpartMissionId==0 &&
       !FMissionArcCatalog::Get().Evaluate(910000+Row.Id,[](int32){return false;}).Arc);
   const auto* Crew=Row.Element.FindByPredicate([](const auto& E){return E.Player>0;});
   TestTrue(TEXT("Assigned flight has home fleet IFF"),Crew && Crew->IFFCode==(Alliance?1:2));
   continue;
  }
  if(Row.RequiredEmpire==EEMPIRE_NAME::Neutral)continue;++Factions;
  TestTrue(TEXT("Owning empire may use its mission"),AgentMissionRules::FactionAllows(Row.RequiredEmpire,Row));
  TestFalse(TEXT("Alliance cannot claim other empire story"),AgentMissionRules::FactionAllows(EEMPIRE_NAME::Terellian,Row));
  TestFalse(TEXT("Other faction cannot claim a rival story"),AgentMissionRules::FactionAllows(Row.RequiredEmpire==EEMPIRE_NAME::Marakan?EEMPIRE_NAME::Dantari:EEMPIRE_NAME::Marakan,Row));
  TestTrue(TEXT("Mission keeps counterpart reference"),Row.CounterpartMissionId>0);TestEqual(TEXT("Narrative number does not make campaign own this standalone mission"),Row.StoryCampaignId,0);
  if(Row.RequiredEmpire==EEMPIRE_NAME::Dantari){++Dantari;TestEqual(TEXT("Dantari content remains campaign two"),Row.NarrativeCampaignId,2);}else if(Row.NarrativeCampaignId)MarakanCampaigns.Add(Row.NarrativeCampaignId);
  for(const auto& Element:Row.Element)if(!Element.Design.IsEmpty())TestNotNull(*FString::Printf(TEXT("Faction scenario hull %s exists"),*Element.Design),ShipDesignRegistry::Find(FName(*Element.Design)));
  if(Row.RequiredEmpire==EEMPIRE_NAME::Marakan && Row.NarrativeCampaignId==5)
  {
   int32 Aliens=0;for(const auto& E:Row.Element)if(E.IFFCode!=2){++Aliens;TestEqual(TEXT("Campaign five attackers are Zolons"),E.IFFCode,4);TestTrue(TEXT("Zolon design remains NPC opponent"),E.Design.StartsWith(TEXT("ZZ")) && E.Player==0);}
   TestTrue(TEXT("Campaign five has an alien attack force"),Aliens>=2);
  }
  bool Routed=false;for(const auto& Pair:Agents->GetCatalog())if(Pair.Value.MissionIds.Contains(Row.Id)){Routed=true;TestEqual(TEXT("Story officer belongs to correct empire"),Pair.Value.Empire,Row.RequiredEmpire);TestEqual(TEXT("Officer uses mission system"),Pair.Value.System,Row.MissionSystem);}
  TestTrue(TEXT("New story has an issuing officer"),Routed);
  Mission Model(910000+Row.Id);if(!TestTrue(TEXT("New story provisions through real mission loader"),Model.LoadFromCampaignMissionData(Row)))continue;
  CheckMarakanBriefing(*this, Model, Row);
  TestNotNull(TEXT("Opposed-side player is provisioned"),Model.GetPlayer());
  const auto* Player=Row.Element.FindByPredicate([](const auto& E){return E.Player>0;});if(!TestNotNull(TEXT("Explicit player element"),Player))continue;
  TestEqual(TEXT("Faction player uses opposing fleet IFF"),Player->IFFCode,2);
  const auto* Hull=ShipDesignRegistry::Find(Player->Design);TestTrue(TEXT("Player craft has correct faction design"),Hull && ((Row.RequiredEmpire==EEMPIRE_NAME::Marakan && Hull->ShipEmpire==EShipEmpire::Marakan) || (Row.RequiredEmpire==EEMPIRE_NAME::Dantari && Hull->ShipEmpire==EShipEmpire::Dantari)));
  const auto Quote=FMissionRewardCatalog::Get().Quote(1000,910000+Row.Id,false,0,0);TestTrue(TEXT("Every faction story pays credits and promotion points"),Quote.Base>0 && Quote.CompletionPoints>0);
  const auto Progress=FMissionArcCatalog::Get().Evaluate(910000+Row.Id,[](int32){return false;});TestNotNull(TEXT("Story belongs to a valid handoff arc"),Progress.Arc);
 }
 for(const auto& Arc:FMissionArcCatalog::Get().GetArcs())
 {
  if(!(Arc.Id.ToString().StartsWith(TEXT("MarakanCampaign")) || Arc.Id==TEXT("MarakanBorderWar") || Arc.Id==TEXT("DantariHighland")))continue;
  AgentAI Journal;const FName Pilot(*Arc.Empire);int32 Finished=0;
  for(const auto& Step:Arc.Steps)
  {
   const int32 Offer[]={Step.MissionId};TestNotNull(TEXT("Next local officer offers unlocked chapter"),Journal.Request(Pilot,Offer,Step.AgentId));
   TestTrue(TEXT("Chapter accepted"),Journal.Accept(Pilot,Step.MissionId));TestTrue(TEXT("Chapter starts"),Journal.Start(Pilot,Step.MissionId));
   TestTrue(TEXT("Chapter success recorded"),Journal.Resolve(Pilot,Step.MissionId,true));
   AgentAI Reopened;TestTrue(TEXT("Chapter handoff survives restart"),Reopened.RestoreJournal(Journal.SaveJournal()));Journal=MoveTemp(Reopened);++Finished;
  }
  const auto Completed=FMissionArcCatalog::Get().Evaluate(Arc.Steps.Last().MissionId,[&](int32 Id){return Journal.IsCompleted(Pilot,Id);});
  TestTrue(TEXT("Entire faction arc completes through agent handoffs"),Completed.bComplete);TestEqual(TEXT("Every chapter completion retained"),Completed.Completed,Finished);
 }
 TestEqual(TEXT("All new stories tested"),Factions,45);TestEqual(TEXT("Ten Dantari opposed-side stories"),Dantari,10);TestEqual(TEXT("Marakan chapters cover campaigns two to five"),MarakanCampaigns.Num(),4);
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFactionTrainingNativeTest,"Starshatter.Campaign.FactionTrainingNativeScenarios",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFactionTrainingNativeTest::RunTest(const FString&)
{
 auto* Table=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_Campaign.DT_Campaign"));if(!TestNotNull(TEXT("Original campaign asset"),Table))return false;
 const FS_Campaign* Original=nullptr;for(const auto& Pair:Table->GetRowMap()){const auto* C=reinterpret_cast<const FS_Campaign*>(Pair.Value);if(C->Name==TEXT("Operation Live Fire")){Original=C;break;}}
 if(!TestNotNull(TEXT("Original training campaign retained"),Original))return false;
 const auto OldShips=ShipDesignRegistry::GetAll();const auto OldWeapons=WeaponDesignRegistry::GetAll();
 ON_SCOPE_EXIT{ShipDesignRegistry::Clear();WeaponDesignRegistry::Clear();for(const auto& P:OldWeapons)WeaponDesignRegistry::RegisterDesign(P.Key,P.Value);for(const auto& P:OldShips)ShipDesignRegistry::RegisterDesign(P.Key,P.Value);};
 NewObject<UStarshatterWeaponDesignSubsystem>(NewObject<UGameInstance>())->LoadWeaponDesigns();NewObject<UStarshatterShipDesignSubsystem>(NewObject<UGameInstance>())->LoadAll(false);
 FString Error;TestTrue(TEXT("Terellian uses original campaign without mutation"),FactionTrainingCatalog::Resolve(*Original,EEMPIRE_NAME::Terellian,Error)==Original);
 for(const auto Empire:{EEMPIRE_NAME::Marakan,EEMPIRE_NAME::Dantari})
 {
  const auto* C=FactionTrainingCatalog::Resolve(*Original,Empire,Error);if(!TestNotNull(TEXT("Native faction catalog resolves"),C)){AddError(Error);continue;}
  TestEqual(TEXT("All eight lessons available in catalog"),C->Missions.Num(),8);TestEqual(TEXT("Save row identity preserved"),C->RowName,Original->RowName);
  const FString System=Empire==EEMPIRE_NAME::Marakan?TEXT("Isham"):TEXT("Solus");
  TestTrue(TEXT("Faction system map exists"),FPackageName::DoesPackageExist(TEXT("/Game/Maps/")+System));
  AgentAI Journal;const FName Pilot(*FString::Printf(TEXT("Faction training %d"),int32(Empire)));
  for(const auto& M:C->Missions)
  {
   TestEqual(TEXT("Correct faction system"),M.MissionSystem,Empire==EEMPIRE_NAME::Dantari && (M.Id==101 || M.Id==102 || M.Id==900003) ? FString(TEXT("Isham")) : System);TestTrue(TEXT("Own faction gate"),M.RequiredEmpire==Empire);TestTrue(TEXT("Playable training display"),M.DisplayType==EMissionDisplayType::PlayerMission);
   const auto* P=M.Element.FindByPredicate([](const auto& E){return E.Player>0;});if(TestNotNull(TEXT("Lesson provisions player"),P)){TestEqual(TEXT("Training player uses faction IFF"),P->IFFCode,2);TestNotNull(TEXT("Assigned hull resolves"),ShipDesignRegistry::Find(FName(*P->Design)));}
   for(const auto& E:M.Element)if(!E.Design.IsEmpty())TestNotNull(*FString::Printf(TEXT("Native training design %s"),*E.Design),ShipDesignRegistry::Find(FName(*E.Design)));
   Mission Model(M.Id);TestTrue(TEXT("Actual native mission loader provisions lesson"),Model.LoadFromCampaignMissionData(M));TestNotNull(TEXT("Native mission has player craft"),Model.GetPlayer());
   if (M.BriefingVoiceOverAssets.IsEmpty())
       TestTrue(TEXT("Caption-first training needs a full script"),!M.BriefingVoiceOver.IsEmpty() && Model.GetBriefingCaptionText()==M.BriefingVoiceOver);
   else CheckMarakanBriefing(*this, Model, M);
   const int32 Ids[]={M.Id};Journal.Request(Pilot,Ids,TEXT("Faction instructor"));TestTrue(TEXT("Lesson accepted"),Journal.Accept(Pilot,M.Id));TestTrue(TEXT("Lesson started"),Journal.Start(Pilot,M.Id));TestTrue(TEXT("Lesson completed"),Journal.Resolve(Pilot,M.Id,true));
   AgentAI Reload;TestTrue(TEXT("Training progression survives restart"),Reload.RestoreJournal(Journal.SaveJournal()));Journal=MoveTemp(Reload);TestTrue(TEXT("Completed lesson retained"),Journal.IsCompleted(Pilot,M.Id));
   if(M.Id==105)
   {
    TSet<FString> Regions;for(const auto& E:M.Element){if(!E.RegionName.IsEmpty())Regions.Add(E.RegionName);for(const auto& N:E.Navpoint)if(!N.OrderRegionName.IsEmpty())Regions.Add(N.OrderRegionName);}
    TestTrue(TEXT("Quantum lesson retains distinct destination sectors"),Regions.Num()>=2);
   }
  }
  TestFalse(TEXT("Higher lessons still require rank"),FTrainingTestRules::Unlocked(105,0,true,false));TestFalse(TEXT("Higher lessons still require hull skill"),FTrainingTestRules::Unlocked(105,3,false,false));
  TestTrue(TEXT("Cached faction snapshot keeps stable campaign pointer"),FactionTrainingCatalog::Resolve(*Original,Empire,Error)==C);
 }
 TestEqual(TEXT("Original campaign name unchanged"),Original->Name,FString(TEXT("Operation Live Fire")));return true;
}
#endif
