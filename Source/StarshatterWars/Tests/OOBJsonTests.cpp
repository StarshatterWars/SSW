#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SSWCombatGroupSubsystem.h"
#include "SSWGameInstance.h"
#include "OOBJsonCatalog.h"
#include "DesignTableJson.h"
#include "Engine/DataTable.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "CombatGroupRegistry.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOOBJsonParityTest,"Starshatter.Data.OOB.DefJsonAndSavedTableParity",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FOOBJsonParityTest::RunTest(const FString&)
{
 auto* Context=NewObject<USSWGameInstance>();auto* Parser=NewObject<USSWCombatGroupSubsystem>(Context);
 auto* Expected=NewObject<UDataTable>();Expected->RowStruct=FS_CombatGroup::StaticStruct();
 TMap<FName,FS_CombatGroup> AddedSupport;
 TMap<FName,FName> Renumbered;
 const FString Base=FPaths::ProjectContentDir()/TEXT("GameData/Campaigns");
 TSet<int32> Pennants; // Active naval hulls share one number space across the three navies.
 for(const TCHAR* Faction:{TEXT("Alliance"),TEXT("Dantari"),TEXT("Haiche"),TEXT("Hegemony"),TEXT("Pirates"),TEXT("Silessia"),TEXT("Solus"),TEXT("Zolons")})
 {
  FString Raw;
  TArray<TSharedPtr<FJsonValue>> Records;
  if(!FFileHelper::LoadFileToString(Raw,*(Base/TEXT("OOB")/(FString(Faction)+TEXT(".json")))) ||
     !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw),Records)) return false;
  TSet<FString> Numbers;
  for(const auto& Record:Records)
  {
   const auto Entry=Record->AsObject();
   const FString Identity=Entry->GetStringField(TEXT("Type"))+TEXT("/")+FString::FromInt(Entry->GetIntegerField(TEXT("Id")));
   TestFalse(*Identity,Numbers.Contains(Identity));
   Numbers.Add(Identity);
   FString Old;
   if(Entry->TryGetStringField(TEXT("PersistentRow"),Old))
    Renumbered.Add(FName(*Old),FName(*Entry->GetStringField(TEXT("Row"))));
  }
  auto* Json=NewObject<UDataTable>();
  if(!TestTrue(Faction,DesignTableJson::Import(*Json,*FS_CombatGroup::StaticStruct(),Base/TEXT("OOB")/(FString(Faction)+TEXT(".json")))))return false;
  for(const auto& Pair:Json->GetRowMap())
  {
   const auto& Row=*reinterpret_cast<const FS_CombatGroup*>(Pair.Value);
   if(Row.Id==8579)
    TestEqual(TEXT("Authored Sintar endpoint belongs to Tarsus"),Row.System,FString(TEXT("Tarsus")));
  }
  if (FCString::Strcmp(Faction,TEXT("Alliance"))==0)
  {
   const TPair<FName,int32> SupportRows[]={
    {TEXT("3090th Freight [Orion Fleet Support]"),8},
    {TEXT("8920th Station [Jarnell Fleet Repair Dock One]"),1},
    {TEXT("8921th Station [Jarnell Fleet Repair Dock Two]"),1}};
   for (const auto& Support : SupportRows)
   {
    const auto* Row=Json->FindRow<FS_CombatGroup>(Support.Key,TEXT("Authored support group"),false);
    if (!TestNotNull(TEXT("Alliance support group resolves"),Row)) return false;
    TestEqual(TEXT("Authored support unit count"),Row->Unit.Num(),Support.Value);
    AddedSupport.Add(Support.Key,*Row);
    Json->RemoveRow(Support.Key);
   }
  }
  if (FCString::Strcmp(Faction,TEXT("Hegemony"))==0)
  {
   const FName Key(TEXT("3190th Freight [Dragon Fleet Support]"));
   const auto* Row=Json->FindRow<FS_CombatGroup>(Key,TEXT("Marakan LCA support"),false);
   if (!TestNotNull(TEXT("Marakan support group resolves"),Row)) return false;
   TestEqual(TEXT("Two mining and two ambulance LCA units"),Row->Unit.Num(),4);
   AddedSupport.Add(Key,*Row);
   Json->RemoveRow(Key);
  }
  const bool bAlliance = FCString::Strcmp(Faction, TEXT("Alliance")) == 0;
  const bool bHegemony = FCString::Strcmp(Faction, TEXT("Hegemony")) == 0;
  if (bAlliance || bHegemony || FCString::Strcmp(Faction, TEXT("Dantari")) == 0)
  {
   for (const auto& Pair : Json->GetRowMap())
   {
    const auto& Group = *reinterpret_cast<const FS_CombatGroup*>(Pair.Value);
    for (const auto& Hull : Group.Unit)
    {
     if (Hull.UnitDesign.StartsWith(TEXT("Hulk-"))) continue;
     const FString& Role = Hull.UnitClass;
     const int32 Number = FCString::Atoi(*Hull.UnitRegnum);
     bool bInRange = false;
     if (Role == TEXT("Carrier")) bInRange = Number >= 1 && Number <= 99;
     else if (Role == TEXT("Cruiser")) bInRange = Number >= 100 && Number <= 299;
     else if (Role == TEXT("Destroyer")) bInRange = Number >= 300 && Number <= 599;
     else if (Role == TEXT("Frigate")) bInRange = Number >= 600 && Number <= 999;
     else continue;
     TestTrue(*Hull.UnitName, bInRange && FString::FromInt(Number) == Hull.UnitRegnum && !Pennants.Contains(Number));
     Pennants.Add(Number);
     if (bAlliance && Hull.UnitName == TEXT("Orion")) TestEqual(TEXT("Orion CV-6"), Number, 6);
    }
   }
  }
  if (bAlliance || bHegemony)
  {
   const int32 MedicalBase = bAlliance ? 3400 : 3500;
   const int32 EscortBase = bAlliance ? 3600 : 3700;
   TArray<FName> NewSupportKeys;
   TArray<FVector> Positions;
   const FString Home=bAlliance ? TEXT("Jarnell") : TEXT("Marak");
   for (const auto& Pair : Json->GetRowMap())
   {
    const auto& Site=*reinterpret_cast<const FS_CombatGroup*>(Pair.Value);
    if (Site.Unit.Num()!=1 || Site.Unit[0].UnitDesign!=TEXT("GOD")) continue;
    TestEqual(TEXT("Homeworld affiliation"),Site.Iff,bAlliance?1:2);
    TestTrue(TEXT("Platform in home orbit"),Site.Region==Home && Site.System==Home && Site.Location.Size()<240000.);
    TestTrue(TEXT("Unique orbital platform"),Site.Unit[0].UnitName==Site.Name && Site.Unit[0].UnitCount==1 && !AddedSupport.Contains(Pair.Key));
    for(const auto& Other : Positions) TestTrue(TEXT("Platform separation"),FVector::Dist(Other,Site.Location)>15000.);
    Positions.Add(Site.Location);
    AddedSupport.Add(Pair.Key,Site);
    NewSupportKeys.Add(Pair.Key);
   }
   TestEqual(TEXT("Defence grid per homeworld"),Positions.Num(),24);
   for (const auto& Pair : Json->GetRowMap())
   {
    const auto& Group = *reinterpret_cast<const FS_CombatGroup*>(Pair.Value);
    if (Group.Type != ECOMBATGROUP_TYPE::FLEET) continue;
    if (Group.Id == (bAlliance ? 91 : 92))
    {
     TestTrue(TEXT("Stored at the home shipyard"), Group.Intel == EIntel::RESERVE && Group.Region == Home && Group.Unit.Num()==16);
     TestEqual(TEXT("Ten mothballed light carriers"),Group.Unit.FilterByPredicate([](const auto& U){return U.UnitClass==TEXT("Carrier");}).Num(),10);
     continue;
    }
    for (const int32 BaseId : {MedicalBase, EscortBase})
    {
     const bool bMedical = BaseId == MedicalBase;
     const int32 SupportId = BaseId + Group.Id;
     if (bMedical && bAlliance && Group.Id == 1)
     {
      const auto* Orion = AddedSupport.Find(TEXT("3090th Freight [Orion Fleet Support]"));
      TestTrue(TEXT("Orion retains Sera Tavren as its medical frigate"), Orion &&
       Orion->Unit.ContainsByPredicate([](const FS_CombatGroupUnit& Unit) {
        return Unit.UnitRegnum == TEXT("900") && Unit.UnitDesign == TEXT("BerentsMedical");
       }));
      continue;
     }
     const FString Name = Group.Name + (bMedical ? TEXT(" Fleet Medical") : TEXT(" EW Escort"));
     const FName Key(*FString::Printf(TEXT("%dth %s [%s]"), SupportId,
      bMedical ? TEXT("Freight") : TEXT("Squadron"), *Name));
     const auto* Support = Json->FindRow<FS_CombatGroup>(Key, TEXT("Fleet medical and EW coverage"), false);
     if (!TestNotNull(*Name, Support)) return false;
     const FString Design = bMedical
      ? (bAlliance ? TEXT("BerentsMedical") : TEXT("BaikalMedical"))
      : (bAlliance ? TEXT("SpectreEW") : TEXT("VolnarisEW"));
     TestTrue(*Name, Support->Id == SupportId && Support->ParentId == Group.Id &&
      Support->ParentType == ECOMBATGROUP_TYPE::FLEET &&
      Support->Region == Group.Region && Support->Unit.Num() == 1 &&
      Support->Unit[0].UnitDesign == Design);
     AddedSupport.Add(Key, *Support);
     NewSupportKeys.Add(Key);
    }
   }
   for (const FName& Key : NewSupportKeys) Json->RemoveRow(Key);
  }
  for(const auto& Pair:Json->GetRowMap())
  {
   if (!TestFalse(TEXT("Faction group keys are globally unique"), Expected->GetRowMap().Contains(Pair.Key))) return false;
   Expected->AddRow(Pair.Key,*reinterpret_cast<const FS_CombatGroup*>(Pair.Value));
  }
 }
 auto* Combined=NewObject<UDataTable>();FString Error;
 for (const auto& Support : AddedSupport) Expected->AddRow(Support.Key,Support.Value);
 if(!TestTrue(TEXT("All factions merge through the standard DataTable bridge"),OOBJsonCatalog::ImportDirectory(*Combined,Base/TEXT("OOB"),Error))){AddError(Error);return false;}
 TestTrue(TEXT("Merged JSON matches all faction groups"),DesignTableJson::Compare(*Expected,*Combined));
 TSet<FString> EscortNames;
 for (const auto& Pair : Combined->GetRowMap())
 {
  const auto& Group=*reinterpret_cast<const FS_CombatGroup*>(Pair.Value);
  if (Group.Type!=ECOMBATGROUP_TYPE::BATTLE_GROUP && Group.Type!=ECOMBATGROUP_TYPE::CARRIER_GROUP) continue;
  if (Group.Unit.Num() && (Group.Unit[0].UnitDesign==TEXT("AvengerCVL") || Group.Unit[0].UnitDesign==TEXT("VarkeshFCL")))
  {
   TestTrue(TEXT("Light carrier has a destroyer and two frigates"),Group.Unit.Num()==4 &&
    Group.Unit[1].UnitClass==TEXT("Destroyer") && Group.Unit[2].UnitClass==TEXT("Frigate") && Group.Unit[3].UnitClass==TEXT("Frigate"));
  }
  int32 Count=0;
  for (const auto& Unit : Group.Unit)
  {
   if (Unit.UnitDesign!=TEXT("Aegis") && Unit.UnitDesign!=TEXT("Praesidium") && Unit.UnitDesign!=TEXT("Ironwatch")) continue;
   ++Count;
   TestTrue(TEXT("Unique named fleet escort"), !Unit.UnitName.IsEmpty() && !EscortNames.Contains(Unit.UnitName));
   TestTrue(TEXT("Numeric escort pennant"), !Unit.UnitRegnum.IsEmpty() && Unit.UnitRegnum.IsNumeric());
   EscortNames.Add(Unit.UnitName);
  }
  TestEqual(*Pair.Key.ToString(),Count,1);
 }
 TestEqual(TEXT("Every current carrier and battle group covered"),EscortNames.Num(),47);
 auto* Saved=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_CombatGroup.DT_CombatGroup"));
 if(TestNotNull(TEXT("Same saved combat-group table"),Saved))
 {
  auto* Reference=NewObject<UDataTable>();Reference->RowStruct=FS_CombatGroup::StaticStruct();
  for(const auto& Pair:Saved->GetRowMap())
  {
   auto Row=*reinterpret_cast<const FS_CombatGroup*>(Pair.Value);
   if(Row.Id==8579){TestTrue(TEXT("Historical Sintar reference is blank or corrected"),Row.System.IsEmpty() || Row.System==TEXT("Tarsus"));Row.System=TEXT("Tarsus");}
   // Compare the historical table after applying only the declared formation migrations.
   FName CurrentKey=Pair.Key;
   if(const FName* Migrated=Renumbered.Find(Pair.Key))
   {
    CurrentKey=*Migrated;
    const auto* Current=Expected->FindRow<FS_CombatGroup>(CurrentKey,TEXT("Renumbered formation"),false);
    if(!Current) return false;
    Row.Id=Current->Id;
    Row.Name=Current->Name;
    Row.DisplayName=Current->DisplayName;
    if(Row.ParentId==5000 && Current->ParentId==6000) Row.ParentId=6000;
   }
   Reference->AddRow(CurrentKey,Row);
  }
  for (const auto& Support : AddedSupport) Reference->AddRow(Support.Key,Support.Value);
  TestTrue(TEXT("Saved table contains the converted OOBs, with the Sintar correction and declared formation migrations"),DesignTableJson::Compare(*Expected,*Reference));
 }
 TMap<FName,FS_CombatGroup> Native;
 TestTrue(TEXT("Native reader requires no DataTable"),OOBJsonCatalog::LoadDirectory(Native,Base/TEXT("OOB"),Error));
 TestEqual(TEXT("Native OOB retains every group"),Native.Num(),Expected->GetRowMap().Num());
 int32 Units=0;for(const auto& Pair:Native)
 {
  const auto* Original=Expected->FindRow<FS_CombatGroup>(Pair.Key,TEXT("Native parity"),false);
  TestTrue(TEXT("Every native nested OOB field matches the former table"),Original && FS_CombatGroup::StaticStruct()->CompareScriptStruct(Original,&Pair.Value,0));Units+=Pair.Value.Unit.Num();
 }
 TSet<FString> Posts;
 for (const auto& Pair:Native)
 {
  const auto& Group=Pair.Value;
  if (!Group.Name.EndsWith(TEXT(" Police and Customs"))) continue;
  TestTrue(*Group.Name, Group.Unit.Num()==1 && Group.Unit[0].UnitName==Group.Name &&
      !Group.Region.IsEmpty() && !Posts.Contains(Group.Region));
  Posts.Add(Group.Region);
 }
 TestEqual(TEXT("Distinct Farcaster customs stations"),Posts.Num(),12);
 TestEqual(TEXT("Historical roster plus support, trainers, light carrier groups and twelve customs posts"),Units,1012+2+44+48+6+6+12+32+12);
 for (const auto& Yard : {TPair<FName,FString>(TEXT("8907th Station [Organon Motives Repair Yard]"),TEXT("Thrale")),
                          TPair<FName,FString>(TEXT("8908th Station [Lornas Fleet Yards]"),TEXT("Lornas"))})
 {
  const auto* Station=Native.Find(Yard.Key);
  if (TestNotNull(*Yard.Key.ToString(),Station))
  {
   TestEqual(TEXT("Story yard region"),Station->Region,Yard.Value);
   TestTrue(TEXT("Story yard has one shipyard unit"),Station->Unit.Num()==1 && Station->Unit[0].UnitDesign==TEXT("Shipyard"));
  }
 }
 const auto PreviousRegistry=CombatGroupRegistry::GetAll();ON_SCOPE_EXIT{CombatGroupRegistry::Clear();for(const auto& Pair:PreviousRegistry)CombatGroupRegistry::RegisterGroup(Pair.Key,Pair.Value);};
 Parser->CombatGroupDataTable=nullptr;Parser->LoadAll(false);
 TestNull(TEXT("Runtime OOB loading never resolves or creates a DataTable"),Parser->GetCombatGroupDataTable());
 TestEqual(TEXT("Runtime queries use the full native roster"),Parser->GetCombatRosterData().Num(),Native.Num());
 TestEqual(TEXT("Native OOB feeds the sim registry"),CombatGroupRegistry::Num(),Native.Num());
 // Invalid replacement must never erase a working table.
 const FString Temp=FPaths::ProjectSavedDir()/TEXT("Automation/OOB-")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
 IFileManager::Get().MakeDirectory(*Temp,true);FFileHelper::SaveStringToFile(TEXT("[]"),*(Temp/TEXT("Invalid.json")));
 const int32 Count=Combined->GetRowMap().Num();TestFalse(TEXT("Empty faction replacement is rejected"),OOBJsonCatalog::ImportDirectory(*Combined,Temp,Error));TestEqual(TEXT("Failed reload retains the previous catalog"),Combined->GetRowMap().Num(),Count);
 IFileManager::Get().Delete(*(Temp/TEXT("Invalid.json")));IFileManager::Get().DeleteDirectory(*Temp,false,false);
 return true;
}
#endif
