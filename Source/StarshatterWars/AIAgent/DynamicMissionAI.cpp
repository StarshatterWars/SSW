#include "DynamicMissionAI.h"
#include "../../../EconomyServer/include/TrafficStop.h"
#include "TrafficStopRadio.h"
#include "RadioVox.h"
#include "../Mission/JanekOperations.h"
#include "Computer.h"
#include "QuantumDrive.h"
#include "Sensor.h"
#include "Power.h"
#include "PatrolRoute.h"
#include "Camera.h"
#include "AgentAI.h"
#include "ShipyardAI.h"
#include "ShipDesignRegistry.h"
#include "CombatGroupRegistry.h"
#include "TransactionAI.h"
#include "Sim.h"
#include "SimEvent.h"
#include "Ship.h"
#include "ShipLoad.h"
#include "GameStructs_System.h"
#include "ShipDesign.h"
#include "EconomyRuntime.h"
#include "Weapon.h"
#include "WeaponGroup.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "Mission.h"
#include "Campaign.h"
#include "Instruction.h"
#include "Game.h"
#include "PlayerCharacter.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace
{
using Object=TSharedPtr<FJsonObject>;
Object Read(const FS_PlayerGameInfo& P)
{
 if(P.DynamicAssignmentsJson.IsEmpty()){auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("sequence"),0);O->SetArrayField(TEXT("jobs"),{});return O;}
 Object O;if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(P.DynamicAssignmentsJson),O) || !O || !O->HasTypedField<EJson::Array>(TEXT("jobs")))return nullptr;return O;
}
void Write(FS_PlayerGameInfo& P,const Object& O){FJsonSerializer::Serialize(O.ToSharedRef(),TJsonWriterFactory<>::Create(&P.DynamicAssignmentsJson));}
TArray<Object> Rules()
{
 static const TArray<Object> All=[](){TArray<Object> Out;FString Text;Object Root;if(FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("GameData/Agents/dynamic_jobs.json"))) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root) && Root)for(const auto& V:Root->GetArrayField(TEXT("Jobs")))if(V->AsObject())Out.Add(V->AsObject());return Out;}();return All;
}
Object Find(const Object& Root,int32 Id){if(Root)for(const auto& V:Root->GetArrayField(TEXT("jobs"))){auto O=V->AsObject();if(O && O->GetIntegerField(TEXT("id"))==Id)return O;}return nullptr;}
Object Rule(const FString& Id){for(const auto& R:Rules())if(R->GetStringField(TEXT("Id"))==Id)return R;return nullptr;}
const FPlayerHangarShip* Hull(const FS_PlayerGameInfo& P,const Object& Rule,FText& Reason)
{
 if(!Rule)return nullptr;
 const FString Role=Rule->GetStringField(TEXT("HullRole"));const double Cargo=Rule->GetNumberField(TEXT("CargoTonnes"));const FPlayerHangarShip* First=nullptr;
 for(const auto& H:P.HangarShips)
 {
  if(Role==TEXT("police") && H.Design!=FName(TEXT("ZodiacPolice")))continue;
  if(H.bLost || H.bAssigned)continue;const auto* D=ShipDesignRegistry::Find(H.Design);FText Why;if(!D || !ShipyardAI::Eligible(P,*D,Why))continue;
  const bool Fighter=(D->ShipType&6)!=0,Shuttle=(D->ShipType&8)!=0;
  const bool Miner=H.Design.ToString().Contains(TEXT("Prospector")) || H.Design.ToString().Contains(TEXT("Rockhopper"));
  if(D->CargoCapacity.Tonnes+UE_SMALL_NUMBER<Cargo || (Role==TEXT("fighter") && !Fighter) || (Role==TEXT("shuttle") && !Shuttle && D->Category!=EShipCategory::Transport) || (Role==TEXT("mining") && !Miner) || (Role==TEXT("freighter") && D->CargoCapacity.Tonnes<5))continue;
  if(H.HullId==P.SelectedHangarHull)return &H;if(!First)First=&H;
 }
 if(First)return First;
 Reason=FText::FromString(FString::Printf(TEXT("Hangar requirement: usable %s craft, at least %.2f t cargo capacity, with the required rank, empire and hull skills."),*Role,Cargo));return nullptr;
}
bool FactionAllowed(const FS_PlayerGameInfo& P,const Object& R)
{
 FString Empire;if(!R || !R->TryGetStringField(TEXT("Empire"),Empire))return R.IsValid();
 if(Empire!=StaticEnum<EEMPIRE_NAME>()->GetNameStringByValue(int64(P.Empire)))return false;
 const TArray<TSharedPtr<FJsonValue>>* Previous=nullptr;
 if(R->TryGetArrayField(TEXT("RequiredAnyCompletedMissionIds"),Previous) && !Previous->IsEmpty())
 {
  bool Unlocked=false;for(const auto& Id:*Previous)Unlocked|=P.HasCompletedMission(Campaign::SINGLE_MISSIONS,int32(Id->AsNumber()));
  if(!Unlocked)return false;
 }
 return true;
}
bool AgentAllowed(const FS_PlayerGameInfo& P,const FDynamicAgentContext& A)
{return A.Empire==EEMPIRE_NAME::Neutral || int32(A.Empire)==P.Empire;}
FGuid Receipt(int32 Id){FGuid G;FGuid::ParseExact(FMD5::HashAnsiString(*FString::Printf(TEXT("SSW Dynamic Job %d"),Id)),EGuidFormats::Digits,G);return G;}
FName Package(int32 Id){return FName(*FString::Printf(TEXT("Dynamic courier %d"),Id));}
bool IsWatchRoute(const FString& Kind)
{
 return Kind==TEXT("RelayRepair") || Kind==TEXT("RelayCalibration") || Kind==TEXT("SignalTrace");
}

bool RequiresLocalRoute(const FString& Kind)
{
 return Kind==TEXT("TrafficStop") || IsWatchRoute(Kind) || Kind==TEXT("Salvage") || Kind==TEXT("Bounty");
}

bool HasWarrantKill(const Ship& PilotShip, const FString& Target)
{
 const auto Name=StringCast<ANSICHAR>(*Target);
 if(auto* Stats=ShipStats::Find(PilotShip.GetName()))
 {
  for(ListIter<SimEvent> Event=Stats->GetEvents(); ++Event;)
  {
   const auto Type=Event->GetEvent();
   if((Type==ESimEvent::GUNS_KILL || Type==ESimEvent::MISSILE_KILL) &&
      Event->GetTarget() && FCStringAnsi::Strcmp(Event->GetTarget(),Name.Get())==0)return true;
  }
 }
 return false;
}

FString ContractRoute(const FString& Kind)
{
 if(Kind==TEXT("Patrol"))return TEXT("Fly CAP points 1-4 in order within 2.5 km. Defeat the raiders and return at WP5 to the launch dock or airborne departure fix.");
 if(Kind==TEXT("RelayRepair"))return TEXT("Remote repair: hold within 1 km of the satellite hull for 5 s with communications on, verify the signal for 3 s, then return to your launch dock or departure fix.");
 if(Kind==TEXT("RelayCalibration"))return TEXT("Three relay holds, then recover at the launch dock or return to the departure fix if already airborne.");
 if(Kind==TEXT("SignalTrace"))return TEXT("Two bearings, transmitter, then recover at the launch dock or return to the departure fix if already airborne.");
 if(Kind==TEXT("TrafficStop"))return TEXT("Scan inbound traffic, stop the runner within 90 s and recover. Any transport hull damage fails the assignment.");
 if(Kind==TEXT("Bounty"))return TEXT("Intercept the marked outlaw. Confirm a personal gun or missile kill, then return to the launch dock or departure fix.");
 if(Kind==TEXT("Salvage"))return TEXT("Bring a shuttle with 0.05 t free. Hold within 500 m of the wreck for 5 seconds. Return the recorder to the launch dock or departure fix.");
 if(Kind==TEXT("Recon"))return TEXT("Visit four marked reconnaissance points in order.");
 if(Kind==TEXT("Survey"))return TEXT("Visit three marked survey points in order.");
 if(Kind==TEXT("Rescue"))return TEXT("Recover the survivors and deliver them to a friendly dock.");
 if(Kind==TEXT("Courier"))return TEXT("Collect the sealed package at a dock and deliver it to the assigned destination.");
 if(Kind==TEXT("OreDelivery"))return TEXT("Supply a dock with the requested ore from your hold.");
 if(Kind==TEXT("Freight"))return TEXT("Load at a supplier and deliver to another facility with demand. Refundable cargo bond required.");
 if(Kind==TEXT("ConvoyWatch"))return TEXT("Screen three transports for three minutes in the issuing region. Each survivor earns one third of the base reward.");
 if(Kind==TEXT("SupplyEscort"))return TEXT("Supply escort: guard the courier to the relief point. Start unloading before the deadline. The hauler waits for an active transfer. Stay within 5 km to earn 10% per 100 kg crate every 5 seconds.");
 if(Kind==TEXT("Escort"))return TEXT("Protect the transport all the way to the rendezvous and eliminate the raiders.");
 return TEXT("Engage the raiders in the assignment region and eliminate the hostile flight.");
}
FString DockName(Ship* P){return P && P->GetFlightPhase()<=EOPSMode::ALERT && P->GetCarrier()?FString(UTF8_TO_TCHAR(P->GetCarrier()->GetName())):FString();}
}
bool DynamicMissionAI::Generate(FS_PlayerGameInfo& P,const FDynamicAgentContext& A,int64 Now,FText& Reason)
{
 if(!AgentAllowed(P,A)){Reason=INVTEXT("This officer does not issue orders to your empire.");return false;}
 if(P.Rank<1 || A.Pools.IsEmpty()){Reason=INVTEXT("Complete training and earn your commission before taking independent work.");return false;}
 auto Root=Read(P);if(!Root){Reason=INVTEXT("Saved independent jobs could not be read. No jobs changed.");return false;}
 auto Jobs=Root->GetArrayField(TEXT("jobs"));
 for(const auto& V:Jobs){auto J=V->AsObject();if(J && J->GetStringField(TEXT("agent"))==A.Id.ToString() && J->GetIntegerField(TEXT("state"))<2 && (J->GetIntegerField(TEXT("state"))==1 || J->GetNumberField(TEXT("expires"))>Now))return true;}
 TArray<Object> Pool;FText Missing;double Weight=0;
 for(const auto& R:Rules())
 {
  const TArray<TSharedPtr<FJsonValue>>* Systems=nullptr;bool Local=true;
  if(R->TryGetArrayField(TEXT("Systems"),Systems)){Local=false;for(const auto& Name:*Systems)Local|=Name->AsString().Equals(A.System,ESearchCase::IgnoreCase);}
  if(!Local || !FactionAllowed(P,R) || !A.Pools.Contains(FName(*R->GetStringField(TEXT("Pool")))) || P.Rank<R->GetIntegerField(TEXT("MinimumRank")) || A.Level<R->GetIntegerField(TEXT("MinimumAgentLevel")) || !Hull(P,R,Missing))continue;
  bool Cooldown=false;int32 Completed=0;
  for(const auto& V:Jobs){auto J=V->AsObject();if(J && J->GetStringField(TEXT("agent"))==A.Id.ToString() && J->GetStringField(TEXT("rule"))==R->GetStringField(TEXT("Id"))){if(J->GetNumberField(TEXT("created"))+R->GetNumberField(TEXT("CooldownSeconds"))>Now)Cooldown=true;if(J->GetIntegerField(TEXT("state"))==2)++Completed;}}
  if(Cooldown || (Completed>0 && !R->GetBoolField(TEXT("Repeatable"))))continue;
  Pool.Add(R);Weight+=R->GetNumberField(TEXT("Weight"));
 }
 if(Pool.IsEmpty()){Reason=Missing.IsEmpty()?INVTEXT("No independent jobs fit your hangar, rank or current agent cooldowns."):Missing;return false;}
 const int32 Sequence=Root->GetIntegerField(TEXT("sequence"))+1;if(Sequence>49999){Reason=INVTEXT("Independent job history is full.");return false;}
 FRandomStream Random(HashCombine(GetTypeHash(A.Id),uint32(Sequence)^uint32(Now/300)));double Pick=Random.FRandRange(0,Weight);Object Chosen=Pool.Last();for(const auto& R:Pool){Pick-=R->GetNumberField(TEXT("Weight"));if(Pick<=0){Chosen=R;break;}}
 int32 Prior=0;for(const auto& V:Jobs){auto J=V->AsObject();if(J && J->GetStringField(TEXT("agent"))==A.Id.ToString() && J->GetStringField(TEXT("rule"))==Chosen->GetStringField(TEXT("Id")) && J->GetIntegerField(TEXT("state"))==2)++Prior;}
 // Failed repeat rolls are stable within the same five-minute refresh window.
 if(Prior && Random.FRand()>Chosen->GetNumberField(TEXT("RepeatChance"))){Reason=INVTEXT("This agent has no new repeat assignment on this refresh.");return false;}
 auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("id"),950000+Sequence);J->SetStringField(TEXT("agent"),A.Id.ToString());J->SetStringField(TEXT("rule"),Chosen->GetStringField(TEXT("Id")));J->SetStringField(TEXT("kind"),Chosen->GetStringField(TEXT("Kind")));
 const FString JobTitle=Chosen->GetStringField(TEXT("Title"));
 J->SetStringField(TEXT("title"),JobTitle.StartsWith(A.System+TEXT(" / ")) ? JobTitle : A.System+TEXT(": ")+JobTitle);
 J->SetStringField(TEXT("system"),A.System);J->SetStringField(TEXT("region"),A.Region);J->SetStringField(TEXT("station"),A.Station);J->SetNumberField(TEXT("created"),double(Now));J->SetNumberField(TEXT("expires"),double(Now)+Chosen->GetNumberField(TEXT("OfferExpirySeconds")));J->SetNumberField(TEXT("state"),0);J->SetNumberField(TEXT("empire"),P.Empire);J->SetNumberField(TEXT("elapsed"),0);J->SetNumberField(TEXT("stage"),0);
 const int64 Credits=FMath::RoundToInt64(Chosen->GetNumberField(TEXT("BaseCredits"))*(1+Chosen->GetNumberField(TEXT("LevelCreditMultiplier"))*FMath::Max(0,A.Level-1)));
 J->SetNumberField(TEXT("credits"),double(Credits));J->SetNumberField(TEXT("score"),Chosen->GetNumberField(TEXT("CompletionScore")));J->SetNumberField(TEXT("seed"),Random.RandRange(1,MAX_int32));Jobs.Add(MakeShared<FJsonValueObject>(J));Root->SetArrayField(TEXT("jobs"),Jobs);Root->SetNumberField(TEXT("sequence"),Sequence);Write(P,Root);Reason=FText::GetEmpty();return true;
}
TArray<int32> DynamicMissionAI::Offers(const FS_PlayerGameInfo& P,FName Agent,int64 Now)
{TArray<int32> Out;auto Root=Read(P);if(Root)for(const auto& V:Root->GetArrayField(TEXT("jobs"))){auto J=V->AsObject();if(J && J->GetStringField(TEXT("agent"))==Agent.ToString() && J->GetIntegerField(TEXT("state"))<2 && (J->GetIntegerField(TEXT("state"))==1 || J->GetNumberField(TEXT("expires"))>Now) && FactionAllowed(P,Rule(J->GetStringField(TEXT("rule")))) && (!J->HasField(TEXT("empire")) || J->GetIntegerField(TEXT("empire"))==P.Empire))Out.Add(J->GetIntegerField(TEXT("id")));}return Out;}
bool DynamicMissionAI::CanUse(const FS_PlayerGameInfo& P,int32 Id,FText& Reason)
{auto J=Find(Read(P),Id);if(!J || J->GetIntegerField(TEXT("state"))>=2){Reason=INVTEXT("This independent job is no longer available.");return false;}auto R=Rule(J->GetStringField(TEXT("rule")));double Empire=P.Empire;J->TryGetNumberField(TEXT("empire"),Empire);
 if(Empire!=P.Empire || !FactionAllowed(P,R)){Reason=INVTEXT("This assignment is not authorized for your empire or campaign progress.");return false;}
 if(P.Rank<R->GetIntegerField(TEXT("MinimumRank"))){Reason=INVTEXT("Your current rank does not authorize this assignment.");return false;}
 const TArray<TSharedPtr<FJsonValue>>* Systems=nullptr;
 if(R->TryGetArrayField(TEXT("Systems"),Systems))
 {
  bool Local=false;for(const auto& Name:*Systems)Local|=Name->AsString().Equals(J->GetStringField(TEXT("system")),ESearchCase::IgnoreCase);
  if(!Local){Reason=INVTEXT("This assignment is outside its authorized campaign systems.");return false;}
 }
 return Hull(P,R,Reason)!=nullptr;}
FString DynamicMissionAI::Debrief(const FS_PlayerGameInfo& P, int32 Id)
{
    if (!IsDynamic(Id)) return {};
    const auto Job=Find(Read(P),Id);
    if (!Job) return {};
    const int32 State=Job->GetIntegerField(TEXT("state"));
    if (State!=2 && State!=3) return {};
    FString Status;
    Job->TryGetStringField(TEXT("status"),Status);
    int32 Points=0;
    if (Job->TryGetNumberField(TEXT("awardedPoints"),Points))
        Status += FString::Printf(TEXT("  %d points."),Points);
    const FString Rescue=RescueReport(P,Id);
    if (!Rescue.IsEmpty()) Status+=TEXT(" ")+Rescue;
    return Status.TrimStartAndEnd();
}

FString DynamicMissionAI::RescueReport(const FS_PlayerGameInfo& P, int32 Id)
{
    if (!IsDynamic(Id)) return {};
    const auto Job = Find(Read(P), Id);
    FString Kind, Source, Vessel, Destination;
    if (!Job || !Job->TryGetStringField(TEXT("kind"), Kind) || Kind != TEXT("Rescue")) return {};
    if (!Job->TryGetStringField(TEXT("rescueSource"), Source)) return TEXT("Rescue pickup unconfirmed. Headcount unknown.");
    Job->TryGetStringField(TEXT("rescueVessel"), Vessel);
    Job->TryGetStringField(TEXT("destination"), Destination);
    const bool Delivered = Job->GetIntegerField(TEXT("state")) == 2;
    return FString::Printf(TEXT("%s to %s. %s. Headcount unknown."), *Source, *Vessel,
        Delivered ? *(TEXT("Delivered to ") + Destination) : TEXT("Pickup confirmed, delivery unconfirmed"));
}

FText DynamicMissionAI::Title(const FS_PlayerGameInfo& P,int32 Id)
{
 auto Job=Find(Read(P),Id);
 if (!Job) return FText::GetEmpty();
 FString Title=Job->GetStringField(TEXT("title"));
 // Older saves prefixed a system even when the title already named it.
 FString System,Rest;
 if (Title.Split(TEXT(": "),&System,&Rest) && Rest.StartsWith(System+TEXT(" / "))) Title=Rest;
 return FText::FromString(Title);
}
int32 DynamicMissionAI::Points(const FS_PlayerGameInfo& P,int32 Id){auto J=Find(Read(P),Id);return J?J->GetIntegerField(TEXT("score")):0;}
int64 DynamicMissionAI::Reward(const FS_PlayerGameInfo& P,int32 Id){auto J=Find(Read(P),Id);return J?int64(J->GetNumberField(TEXT("credits"))):0;}
bool DynamicMissionAI::Preview(const FS_PlayerGameInfo& P,int32 Id,FS_CampaignMission& Out)
{
 auto J=Find(Read(P),Id);if(!J)return false;FString Text;
 if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/01/Scenes/FreeFlight.json"))) || !FJsonObjectConverter::JsonObjectStringToUStruct(Text,&Out))return false;
 // The borrowed scene provides the layout. This assignment narrates its generated objectives.
 Out.BriefingVoiceOver.Reset();
 Out.BriefingVoiceOverAssets.Reset();
 Out.Id=Id;Out.RequiredEmpire=EEMPIRE_NAME(P.Empire);Out.NarrativeCampaignId=P.Empire==int32(EEMPIRE_NAME::Dantari)?2:0;Out.MissionName=J->GetStringField(TEXT("title"));Out.StoryCampaignId=0;Out.DisplayType=EMissionDisplayType::PlayerMission;
 auto Policy=Rule(J->GetStringField(TEXT("rule")));
 if(!Policy)return false;
 const FString Kind=J->GetStringField(TEXT("kind"));
 int32 Context=0;
 if(Policy->TryGetNumberField(TEXT("NarrativeCampaignId"),Context) && Context>0)Out.NarrativeCampaignId=Context;
 const bool Combat=Kind==TEXT("Patrol") || Kind==TEXT("Sweep") || Kind==TEXT("Intercept") ||
     Kind==TEXT("ConvoyWatch") || Kind==TEXT("SupplyEscort") || Kind==TEXT("Defend") || Kind==TEXT("Escort") || Kind==TEXT("Strike");
 const TCHAR* Risk=(Combat || Kind==TEXT("Bounty")) ? TEXT("High (hostile flight)") :
     Kind==TEXT("Freight") ? TEXT("Financial (cargo bond)") :
     RequiresLocalRoute(Kind) || Kind==TEXT("Rescue") ? TEXT("Moderate (close approach)") : TEXT("Routine");
 Out.Objective=FString::Printf(TEXT("%s / %s / %s\n%s\nRisk %s. Time limit %d min.\n%lld cr base, +%d cr within %d min, +%d cr if docked at completion."),
     *J->GetStringField(TEXT("system")),*J->GetStringField(TEXT("region")),*J->GetStringField(TEXT("station")),
     *(Kind==TEXT("Patrol") && J->GetIntegerField(TEXT("state"))==1 && !J->HasField(TEXT("patrolVersion")) ? FString(TEXT("Defeat the raiders.")) : ContractRoute(Kind)),Risk,Policy->GetIntegerField(TEXT("TimeLimitSeconds"))/60,Reward(P,Id),
     Policy->GetIntegerField(TEXT("TimeBonusCredits")),Policy->GetIntegerField(TEXT("TimeBonusSeconds"))/60,
     Policy->GetIntegerField(TEXT("RecoveryBonusCredits")));
 FString Brief,Status;
 if(J->TryGetStringField(TEXT("status"),Status) && !Status.IsEmpty())Out.Objective+=TEXT("\n\n")+Status;
 Out.Sitrep=Policy->TryGetStringField(TEXT("Briefing"),Brief) ? Brief+TEXT("\n\n")+Out.Objective : Out.Objective;
 // A generic recon recording gives the wrong orders for a remote repair.
 if(Kind==TEXT("RelayRepair"))Out.BriefingVoiceOver=Brief+TEXT("\n\n")+ContractRoute(Kind);
 Out.MissionType=Kind==TEXT("TrafficStop")?EMissionType::RECON:Kind==TEXT("Salvage")?EMissionType::TRANSPORT:Kind==TEXT("Bounty")?EMissionType::INTERCEPT:IsWatchRoute(Kind) || Kind==TEXT("Recon")?EMissionType::RECON:Kind==TEXT("Survey")?EMissionType::SCOUT:Kind==TEXT("Intercept")?EMissionType::INTERCEPT:(Kind==TEXT("Escort") || Kind==TEXT("SupplyEscort"))?EMissionType::ESCORT_FREIGHT:Kind==TEXT("Defend")?EMissionType::DEFEND:Kind==TEXT("Strike")?EMissionType::ASSAULT:Kind==TEXT("Sweep")?EMissionType::SWEEP:(Kind==TEXT("Freight") || Kind==TEXT("OreDelivery"))?EMissionType::CARGO:(Kind==TEXT("Courier") || Kind==TEXT("Rescue"))?EMissionType::TRANSPORT:EMissionType::PATROL;
 return true;
}
bool DynamicMissionAI::Start(Sim& S,FS_PlayerGameInfo& P,AgentAI& Journal,FName Pilot,int32 Id,FText& Reason)
{
 auto Root=Read(P);auto J=Find(Root,Id);auto* Craft=S.GetPlayerShip();if(!Craft || !J || !CanUse(P,Id,Reason))return false;
 // Repeated UI commands must not reset objectives, timing or the bound hull.
 if(J->GetIntegerField(TEXT("state"))!=0){Reason=INVTEXT("This assignment has already started.");return false;}
 const auto* Accepted=Journal.Find(Pilot);
 if(!Accepted || Accepted->MissionId!=Id || Accepted->State!=AgentAI::EState::Accepted){Reason=INVTEXT("Accept this assignment from its issuing agent first.");return false;}
 const auto* Required=Hull(P,Rule(J->GetStringField(TEXT("rule"))),Reason);if(!Required || P.SelectedHangarHull!=Required->HullId || FName(UTF8_TO_TCHAR(Craft->DesignName()))!=Required->Design){Reason=INVTEXT("Dock and select the qualifying owned craft from your hangar first.");return false;}
 if(!Craft->GetRegion() || !Craft->GetRegion()->GetSystem() || J->GetStringField(TEXT("system"))!=UTF8_TO_TCHAR(Craft->GetRegion()->GetSystem()->GetName())){Reason=INVTEXT("Travel to the issuing agent's system first.");return false;}
 const FString Kind=J->GetStringField(TEXT("kind"));
 if((Kind==TEXT("Courier") || Kind==TEXT("Freight")) && DockName(Craft).IsEmpty())
 {Reason=INVTEXT("Dock at the issuing station before starting a cargo pickup.");return false;}
 if((RequiresLocalRoute(Kind) || Kind==TEXT("SupplyEscort") || Kind==TEXT("Patrol")) && J->GetStringField(TEXT("region"))!=UTF8_TO_TCHAR(Craft->GetRegion()->GetName()))
 {Reason=INVTEXT("Travel to the issuing region before starting the route.");return false;}
 if(!Journal.Start(Pilot,Id))return false;
 if(Kind==TEXT("Patrol")) J->SetNumberField(TEXT("patrolVersion"),1);
 if(RequiresLocalRoute(Kind) || Kind==TEXT("SupplyEscort") || Kind==TEXT("Patrol"))
 {
  const FVector Start=Craft->GetLocation();
  J->SetNumberField(TEXT("x"),Start.X);
  J->SetNumberField(TEXT("y"),Start.Y);
  J->SetNumberField(TEXT("z"),Start.Z);
 }
 J->SetNumberField(TEXT("state"),1);J->SetStringField(TEXT("hull"),Required->HullId.ToString(EGuidFormats::Digits));J->SetStringField(TEXT("startDock"),DockName(Craft));J->SetNumberField(TEXT("started"),double(FDateTime::UtcNow().ToUnixTimestamp()));Write(P,Root);Reason=FText::GetEmpty();return true;
}
// Runtime actors can vanish during region restoration. Only a death notification
// or a dying participant establishes a loss. Save those facts with the contract.
enum class EParticipantState : uint8 { Waiting, Rebuild, Active, Cleared, Failed };

static EParticipantState ParticipantState(bool WardLost, bool Missing, int32 Alive, double Wait)
{
 if (WardLost) return EParticipantState::Failed;
 if (Missing) return Wait >= 5. ? EParticipantState::Rebuild : EParticipantState::Waiting;
 return Alive ? EParticipantState::Active : EParticipantState::Cleared;
}

static bool MarkJobLoss(FJsonObject& Job, const FString& Suffix)
{
 if (Suffix.StartsWith(TEXT("Inbound"))) {Job.SetBoolField(TEXT("trafficLost"),true);return true;}
 if (Suffix==TEXT("Transport0") || Suffix==TEXT("Transport1") || Suffix==TEXT("Transport2"))
 {
  int32 Lost=0;
  Job.TryGetNumberField(TEXT("lostTransports"),Lost);
  Job.SetNumberField(TEXT("lostTransports"), Lost | (1 << (Suffix[9]-'0')));
  return true;
 }
 if (Suffix == TEXT("Wing"))
 {
  Job.SetBoolField(TEXT("wingLost"),true);
  return true;
 }
 if (Suffix == TEXT("Ward"))
 {
  Job.SetBoolField(TEXT("wardLost"), true);
  return true;
 }
 int32 Count = 0;
 Job.TryGetNumberField(TEXT("enemyCount"), Count);
 for (int32 Slot=0; Slot<FMath::Min(Count,4); ++Slot)
 {
  if (Suffix != FString::FromInt(Slot)) continue;
  int32 Mask=0;
  Job.TryGetNumberField(TEXT("lostRaiders"),Mask);
  Job.SetNumberField(TEXT("lostRaiders"),Mask | (1 << Slot));
  return true;
 }
 return false;
}

bool DynamicMissionAI::RecordLoss(FS_PlayerGameInfo& P, const FString& Name)
{
 if (P.DynamicAssignmentsJson.IsEmpty()) return false;
 auto Root=Read(P);
 if (!Root) return false;
 for (const auto& Value : Root->GetArrayField(TEXT("jobs")))
 {
  auto Job=Value->AsObject();
  if (!Job || Job->GetIntegerField(TEXT("state"))!=1) continue;
  if (Job->HasField(TEXT("reliefRemaining")) &&
      Name==FString::Printf(TEXT("Meridian Relief %d"),Job->GetIntegerField(TEXT("id"))))
  {
   Job->SetBoolField(TEXT("reliefDestroyed"),true);
   Write(P,Root);
   return true;
  }
  if (Job->GetIntegerField(TEXT("stage"))!=1) continue;
  const FString Prefix=FString::Printf(TEXT("Job%d-"), Job->GetIntegerField(TEXT("id")));
  if (!Name.StartsWith(Prefix) || !MarkJobLoss(*Job,Name.Mid(Prefix.Len()))) continue;
  Write(P,Root);
  return true;
 }
 return false;
}

// A relief vessel keeps its departure slot even if the escort contract settles early.
// It is deliberately outside the Job<ID>- combat cleanup group.
// Job ownership keeps the wingman out of fleet inventory and includes it in encounter cleanup.
static void EnsureReliefWing(Sim& World, FJsonObject& Job, const FString& Prefix, Ship* Courier)
{
 if (!Courier || !Courier->GetRegion() || Courier->IsDead() || Courier->IsDying() ||
     Courier->GetIFF()!=1 || Job.HasField(TEXT("wingLost")) ||
     Job.GetStringField(TEXT("rule"))!=TEXT("AllianceWatch2SupplyEscort")) return;
 const FString Name=Prefix+TEXT("Wing");
 auto* Wing=World.FindShip(TCHAR_TO_UTF8(*Name));
 if (Wing)
 {
  if (Wing->IsDead() || Wing->IsDying())
  {
   Job.SetBoolField(TEXT("wingLost"),true);
   return;
  }
  if (Wing->GetWard()==Courier) return;
  Wing->ClearFlightPlan();
 }
 else
 {
  auto* Design=ShipDesignRegistry::FindLegacy(FName(TEXT("Falcon")));
  if (!Design) return;
  const int* Stores=nullptr;
  for (ListIter<ShipLoad> Load=Design->loadouts; ++Load;)
   if (Load.value() && FCStringAnsi::Stricmp(Load->GetName(),"ACM Medium Range")==0)
   {
    Stores=Load->GetLoad();
    break;
   }
  const FVector Station=Courier->GetLocation()+Courier->GetCam().vrt()*(1200.+Courier->GetNavigationHullRadius());
  Wing=World.CreateShip(TCHAR_TO_UTF8(*Name),"",Design,Courier->GetRegion()->GetName(),OtherHand(Station),1,0,Stores);
 }
 if (!Wing) return;
 auto* Order=new Instruction(EInstruction::Escort,Courier->GetName());
 Order->SetTarget(Courier);
 Order->SetWeaponsFree(0);
 Wing->AddNavPoint(Order);
 Wing->SetWard(Courier);
 Wing->SetEMCON(3);
 Wing->SetSensorMode(ESensorMode::STD);
}

static FString ReliefName(int32 Id) { return FString::Printf(TEXT("Meridian Relief %d"),Id); }
static const FVector ReliefOffset(25000,1000,7000);
static const FVector BerthOffset(0,1200,0);
static bool TickRelief(Sim& World,FJsonObject& Job,double Seconds,bool& Critical)
{
 double Left=0.;
 if (!Job.TryGetNumberField(TEXT("reliefRemaining"),Left)) return false;
 const FString Name=ReliefName(Job.GetIntegerField(TEXT("id")));
 Ship* Vessel=World.FindShip(TCHAR_TO_UTF8(*Name));
 Left=FMath::Max(0.,Left-Seconds);
 Job.SetNumberField(TEXT("reliefRemaining"),Left);
 if (Vessel && !Vessel->IsDead() && !Vessel->IsDying())
 {
  if (Left>0.) {Vessel->StopScriptedMotion();return true;}
  auto* Drive=Vessel->GetQuantumDrive();
  auto* Here=Vessel->GetRegion();
  if (!Here || !Drive) return true;
  if (Drive->ActiveState()!=QuantumDrive::ACTIVE_READY) return true;
  SimRegion* Destination=nullptr;
  for(ListIter<SimRegion> It=World.GetRegions();++It;)
  {
   if (!It->IsOrbital() || It->GetSystem()!=Here->GetSystem() || !It->GetOrbitalRegion() ||
       !It->GetOrbitalRegion()->Primary()) continue;
   Destination=It.value();
   if(Destination!=Here)break;
  }
  if (!Destination) return true;
  Drive->SetDestination(Destination,FVector::ZeroVector);
  if (!Drive->Engage(true)) return true;
  UE_LOG(LogTemp,Display,TEXT("[Relief] %s quantum departure engaged to %hs"),*Name,Destination->GetName());
  Job.SetStringField(TEXT("reliefDestination"),UTF8_TO_TCHAR(Destination->GetName()));
 }
 else if (Left>0.) return true;
 Job.RemoveField(TEXT("reliefRemaining"));
 Critical=true;
 return true;
}

bool DynamicMissionAI::Advance(Sim& S,FS_PlayerGameInfo& P,AgentAI& Journal,FName Pilot,double Seconds,bool ServiceMode)
{
 if(!FMath::IsFinite(Seconds) || Seconds<=0 || !S.GetMission() || !S.GetMission()->IsFreeFlight() || S.IsNetworked())return false;
 auto* Craft=S.GetPlayerShip();auto Root=Read(P);if(!Root)return false;bool Changed=false,Critical=false;
 for(const auto& Value:Root->GetArrayField(TEXT("jobs")))
 {
  auto J=Value->AsObject();if(!J)continue;
  // Only player-owned objectives run beside the remote economy. Shared
  // stock, freight and market commands remain under service authority.
  if (ServiceMode)
  {
   const FString Type=J->GetStringField(TEXT("kind"));
   if (Type!=TEXT("SupplyEscort") && Type!=TEXT("RelayRepair") && Type!=TEXT("TrafficStop")) continue;
  }
  const bool InTransfer=J->HasField(TEXT("transferStartedAt")) && J->GetIntegerField(TEXT("state"))==1;
  if (J->HasField(TEXT("reliefRemaining")) && !InTransfer) Changed|=TickRelief(S,*J,Seconds,Critical);
  if(J->GetIntegerField(TEXT("state"))!=1)continue;
  const int32 Id=J->GetIntegerField(TEXT("id"));const AgentAI::FAssignment* Assignment=Journal.Find(Pilot);auto R=Rule(J->GetStringField(TEXT("rule")));if(!R)continue;
  const FString Prefix=FString::Printf(TEXT("Job%d-"),Id),Kind=J->GetStringField(TEXT("kind"));
  const bool Supply=Kind==TEXT("SupplyEscort");
  // The contract survives loss of the escort. Keep the actual courier and its opponents in simulation.
  const bool ActiveSupply=Supply && J->GetIntegerField(TEXT("stage"))==1;
  if ((!Craft || !Craft->GetRegion()) && !ActiveSupply) continue;
  bool EscortLost=false;
  if (ActiveSupply)
  {
   J->TryGetBoolField(TEXT("escortLost"),EscortLost);
   if (!EscortLost && Craft && (Craft->IsDead() || Craft->IsDying()))
   {
    EscortLost=true;
    J->SetBoolField(TEXT("escortLost"),true);
    Changed=Critical=true;
    UE_LOG(LogTemp,Display,TEXT("[AgentMission] id=%d escort destroyed at %.2fs, courier continuing"),Id,J->GetNumberField(TEXT("elapsed")));
   }
  }
  const bool Combat=Kind==TEXT("Patrol") || Kind==TEXT("Sweep") || Kind==TEXT("Intercept") || Kind==TEXT("ConvoyWatch") || Kind==TEXT("SupplyEscort") || Kind==TEXT("Defend") || Kind==TEXT("Escort") || Kind==TEXT("Strike");
  const bool Survey=Kind==TEXT("Survey") || Kind==TEXT("Recon");const bool Sealed=Kind==TEXT("Courier") || Kind==TEXT("Rescue");
  const bool Freight=Kind==TEXT("Freight") || Kind==TEXT("OreDelivery");
  const FName Bond(*(TEXT("Dynamic cargo bond/")+FString::FromInt(Id)));
  if(Assignment && Assignment->MissionId==Id && Assignment->State==AgentAI::EState::Accepted)
  {
      FString HullText;FGuid SavedHull;if(J->TryGetStringField(TEXT("hull"),HullText) && FGuid::ParseExact(HullText,EGuidFormats::Digits,SavedHull) && SavedHull==P.SelectedHangarHull){Journal.Start(Pilot,Id);Assignment=Journal.Find(Pilot);}
  }
  const bool FactionOK=FactionAllowed(P,R) && (!J->HasField(TEXT("empire")) || J->GetIntegerField(TEXT("empire"))==P.Empire);
  const auto Release=[&]()
  {
   FString Text;FGuid Reservation;if(J->TryGetStringField(TEXT("reservation"),Text) && FGuid::Parse(Text,Reservation))FEconomyLedger::Release(P.Economy,FEconomyRuntime::IndustryOwner(),Reservation);
   if (Craft && !Supply) {Craft->RemoveCourierPackage(Package(Id));Craft->SyncCargoInventory(P.Economy);}
   for(ListIter<SimRegion> Regions=S.GetRegions();++Regions;){TArray<Ship*> Cleanup;for(ListIter<Ship> Ships=Regions->GetShips();++Ships;)if(FString(UTF8_TO_TCHAR(Ships->GetName())).StartsWith(Prefix) && !Ships->HasNetworkPilot() && Ships.value()!=Craft)Cleanup.Add(Ships.value());for(auto* Ship:Cleanup)S.DestroyShip(Ship);}
  };
  const bool Assigned=Assignment && Assignment->MissionId==Id && Assignment->State==AgentAI::EState::InProgress && FactionOK;
  if (!ActiveSupply && (!Assigned || (!Supply && (Craft->IsDead() || Craft->IsDying()))))
  {
   const TCHAR* Reason = Craft && (Craft->IsDead() || Craft->IsDying()) ? TEXT("Pilot ship destroyed.") :
       !FactionOK ? TEXT("Assignment faction no longer matches.") : TEXT("Assignment no longer active.");
   J->SetStringField(TEXT("status"),FString::Printf(TEXT("Failed. %s"),Reason));
   UE_LOG(LogTemp,Display,TEXT("[AgentMission] id=%d failed: %s hull=%d"),Id,Reason,Craft?Craft->GetHullStrength():-1);
   Release();
   if(Assignment && Assignment->MissionId==Id)Journal.Resolve(Pilot,Id,false);
   J->SetNumberField(TEXT("state"),3);
   Changed=true;
   Critical=true;
   continue;
  }
  const int32 OldStage=J->GetIntegerField(TEXT("stage")),OldState=J->GetIntegerField(TEXT("state"));
  const double Elapsed=J->GetNumberField(TEXT("elapsed"))+Seconds;J->SetNumberField(TEXT("elapsed"),Elapsed);Changed=true;

  if(!Supply && Elapsed>R->GetNumberField(TEXT("TimeLimitSeconds"))){Release();Journal.Resolve(Pilot,Id,false);J->SetNumberField(TEXT("state"),3);Critical=true;continue;}
  int32 Stage=J->GetIntegerField(TEXT("stage"));auto* Region=Craft?Craft->GetRegion():nullptr;const FVector Here=Craft?Craft->GetLocation():FVector::ZeroVector;bool Complete=false;TOptional<FEconomyState> Delivery;
  if(!J->HasField(TEXT("x")))
  {
   if(!Region)continue;
   J->SetNumberField(TEXT("x"),Here.X);J->SetNumberField(TEXT("y"),Here.Y);J->SetNumberField(TEXT("z"),Here.Z);
   FString Destination=J->GetStringField(TEXT("station"));
   if(Destination==J->GetStringField(TEXT("startDock")) || !S.FindShip(TCHAR_TO_UTF8(*Destination)))
   {for(ListIter<Ship> Ships=Region->GetShips();++Ships;)if(Ships->IsStatic() && Ships->NumFlightDecks()>0 && Ships->GetIFF()==Craft->GetIFF() && FString(UTF8_TO_TCHAR(Ships->GetName()))!=J->GetStringField(TEXT("startDock"))){Destination=UTF8_TO_TCHAR(Ships->GetName());break;}}
   J->SetStringField(TEXT("destination"),Destination);
  }
  const FVector Origin(J->GetNumberField(TEXT("x")),J->GetNumberField(TEXT("y")),J->GetNumberField(TEXT("z")));
  const bool GeneratedPatrol=Kind==TEXT("Patrol") && J->HasField(TEXT("patrolVersion"));
  const bool Watch=Kind==TEXT("ConvoyWatch");
  int32 Survivors=3;
  int32 Delivered=0;
  FString SupplyReport;
  if (Supply)
  {
   const double Deadline=R->GetNumberField(TEXT("TimeLimitSeconds"));
   Ship* Courier=S.FindShip(TCHAR_TO_UTF8(*(Prefix+TEXT("Ward"))));
   const int32 Side=Courier?Courier->GetIFF():(Craft?Craft->GetIFF():0);
   JanekOperations::FConsignment Load{Id,Side,TEXT("Meridian relief point"),1000,Deadline};
   J->TryGetNumberField(TEXT("unloadedKg"),Load.UnloadedKg);
   Load.CreditedKg=Load.UnloadedKg=FMath::Clamp(Load.UnloadedKg,0,Load.LoadKg);
   bool Lost=false;
   J->TryGetBoolField(TEXT("wardLost"),Lost);
   Lost |= Courier && (Courier->IsDead() || Courier->IsDying());
   if (Lost) J->SetBoolField(TEXT("wardLost"),true);
   auto* Sector=Courier?Courier->GetRegion():Region;
   const bool Local=Sector && Sector->GetSystem() && J->GetStringField(TEXT("system"))==UTF8_TO_TCHAR(Sector->GetSystem()->GetName()) &&
       J->GetStringField(TEXT("region"))==UTF8_TO_TCHAR(Sector->GetName());
   int32 Escorted=Load.UnloadedKg;
   J->TryGetNumberField(TEXT("escortedKg"),Escorted);
   Escorted=FMath::Clamp(Escorted,0,Load.UnloadedKg);
   const FVector Endpoint=Origin+ReliefOffset;
   // A saved transfer owns a berth reservation. During reload neither hull
   // may exist yet, and the normal combat respawn path is skipped while unloading.
   if (InTransfer && !Lost && Local && !Courier && !J->HasField(TEXT("reliefDestroyed")))
   {
    if (auto* Transport=ShipDesignRegistry::FindLegacy(FName(TEXT("Courier"))))
    {
     const FString WardName=Prefix+TEXT("Ward");
     Courier=S.CreateShip(TCHAR_TO_UTF8(*WardName),"",Transport,Sector->GetName(),OtherHand(Endpoint),Side);
     if (Courier) Courier->StopScriptedMotion();
    }
   }
   if (ActiveSupply && Local && !Lost) EnsureReliefWing(S,*J,Prefix,Courier);
   const FString Receiver=ReliefName(Id);
   auto* Relief=S.FindShip(TCHAR_TO_UTF8(*Receiver));
   if (!Relief && Local && (Elapsed<Deadline || InTransfer) && !J->HasField(TEXT("reliefDestroyed")))
   {
    auto* Hauler=ShipDesignRegistry::FindLegacy(FName(TEXT("IM4300")));
    if (Hauler) Relief=S.CreateShip(TCHAR_TO_UTF8(*Receiver),"",Hauler,Sector->GetName(),
        OtherHand(Endpoint+BerthOffset),Side);
    if (Relief)
    {
     Relief->StopScriptedMotion();
     J->SetNumberField(TEXT("reliefRemaining"),Deadline-Elapsed);
     J->SetStringField(TEXT("destination"),Receiver);
     Critical=true;
     UE_LOG(LogTemp,Display,TEXT("[Relief] %s IM4300 drive=%d rangeToBerth=%.1f"),*Receiver,
         Relief->GetQuantumDrive()!=nullptr,FVector::Distance(Relief->GetLocation(),Endpoint));
    }
   }
   if (Relief && (Relief->IsDead() || Relief->IsDying()) && !J->HasField(TEXT("reliefDestroyed")))
   {
    J->SetBoolField(TEXT("reliefDestroyed"),true);
    Critical=true;
   }
   const bool Arrived=Local && !Lost && Courier && Relief && Relief->GetRegion()==Sector &&
       !Relief->IsDead() && !Relief->IsDying() &&
       FVector::DistSquared(Courier->GetLocation(),Relief->GetLocation())<=FMath::Square(3700.) &&
       FVector::DistSquared(Courier->GetLocation(),Endpoint)<=FMath::Square(2500.);
   const bool Starting=Arrived && !InTransfer && Elapsed<Deadline;
   if (Starting)
   {
    J->SetNumberField(TEXT("transferStartedAt"),Elapsed);
    Critical=true;
    UE_LOG(LogTemp,Display,TEXT("[Relief] transfer started t=%.2f deadline=%.2f"),Elapsed,Deadline);
   }
   if (Arrived && (Starting || InTransfer))
   {
    Relief->StopScriptedMotion();
    if (Courier->IsAutoNavEngaged()) Courier->SetAutoNav(false);
    Courier->StopScriptedMotion();
   }
   const bool Guarded=Arrived && Assigned && !EscortLost && Craft && Region==Sector &&
       Craft->GetFlightPhase()>EOPSMode::ALERT && FVector::DistSquared(Courier->GetLocation(),Here)<=FMath::Square(5000.);
   if (Arrived && InTransfer)
   {
    double Work=0.;
    J->TryGetNumberField(TEXT("transferSeconds"),Work);
    Work+=Seconds;
    const int32 Crates=FMath::Min(Load.Remaining()/100,FMath::FloorToInt(Work/5.));
    // The cutoff applies to docking, not to crate completion.
    Load.Deadline=FMath::Max(Elapsed,Deadline);
    const int32 Added=Load.Receive(Id,Side,Load.Destination,Load.UnloadedKg+100*Crates,Elapsed);
    J->SetNumberField(TEXT("transferSeconds"),Work-5.*Crates);
    if (Added>0)
    {
     if (Guarded) Escorted+=Added;
     J->SetNumberField(TEXT("escortedKg"),Escorted);
     J->SetNumberField(TEXT("unloadedKg"),Load.UnloadedKg);
     Critical=true;
    }
   }
   Delivered=Escorted;
   const bool ReceiverLost=J->HasField(TEXT("reliefDestroyed"));
   if (Lost || (Elapsed>=Deadline && (!InTransfer || ReceiverLost)) || !Load.Remaining())
   {
    if ((!Load.Remaining() || (Lost && InTransfer)) && J->HasField(TEXT("reliefRemaining")))
    {
     J->SetNumberField(TEXT("reliefRemaining"),0.);
     TickRelief(S,*J,0.,Critical);
    }
    Load.Close(!Lost);
    SupplyReport=FString::Printf(TEXT("%s%d kg delivered, %d kg lost, %d kg diverted. %d kg escorted."),
        Lost?TEXT("Courier destroyed. "):EscortLost?TEXT("Escort lost. "):TEXT(""),Load.UnloadedKg,Load.LostKg,Load.DivertedKg,Escorted);
    J->SetNumberField(TEXT("lostKg"),Load.LostKg);
    J->SetNumberField(TEXT("divertedKg"),Load.DivertedKg);
    if (!Delivered || !Assigned)
    {
     // Successful delivery and pilot compensation are separate outcomes.
     const bool DeliveredInFull=Load.UnloadedKg==Load.LoadKg;
     Release();
     if (Assigned) Journal.Resolve(Pilot,Id,DeliveredInFull);
     J->SetStringField(TEXT("status"),SupplyReport+TEXT(" No escort credits awarded."));
     J->SetNumberField(TEXT("state"),DeliveredInFull?2:3);
     Critical=true;
     continue;
    }
    Complete=true;
   }
   else if ((Starting || InTransfer) && !ReceiverLost)
   {
    J->SetStringField(TEXT("status"),FString::Printf(TEXT("Meridian Relief holding for transfer. %d/1000 kg aboard. %d kg escorted."),
        Load.UnloadedKg,Escorted));
    continue;
   }
   else if (EscortLost || !Assigned || !Region)
   {
    J->SetStringField(TEXT("status"),FString::Printf(TEXT("Courier continuing without escort. %d/1000 kg. %d s remaining."),
        Load.UnloadedKg,FMath::CeilToInt(Deadline-Elapsed)));
    continue;
   }
   else if (!Local || Region!=Sector)
   {
    J->SetStringField(TEXT("status"),TEXT("Return to the issuing region. The delivery clock is running."));
    continue;
   }
   else
   {
    J->SetStringField(TEXT("status"),FString::Printf(TEXT("%s  %d/1000 kg. %d s remaining."),
        Arrived ? TEXT("Hold within 5 km of the courier.") : TEXT("Guard the courier to Meridian Relief."),
        Delivered,FMath::CeilToInt(Deadline-Elapsed)));
   }
  }
  if ((GeneratedPatrol || Watch) && (J->GetStringField(TEXT("region"))!=UTF8_TO_TCHAR(Region->GetName()) ||
      !Region->GetSystem() || J->GetStringField(TEXT("system"))!=UTF8_TO_TCHAR(Region->GetSystem()->GetName())))
  {
   J->SetStringField(TEXT("status"),TEXT("Return to the issuing region to resume."));
   continue;
  }
  if(Combat && !Complete)
  {
   const bool Protected=Supply || Kind==TEXT("Escort") || Kind==TEXT("Defend");
   bool WardLost=false;
   int32 Mask=0;
   J->TryGetBoolField(TEXT("wardLost"),WardLost);
   J->TryGetNumberField(TEXT("lostRaiders"),Mask);
   const int32 Expected=Stage==1 ? J->GetIntegerField(TEXT("enemyCount")) : 0;
   Ship* Ward=Protected ? S.FindShip(TCHAR_TO_UTF8(*(Prefix+TEXT("Ward")))) : nullptr;
   if (Protected && (WardLost || (Ward && (Ward->IsDead() || Ward->IsDying()))))
   {
    Release();Journal.Resolve(Pilot,Id,false);J->SetNumberField(TEXT("state"),3);Critical=true;continue;
   }
   int32 Alive=0;
   bool Missing=Protected && !Ward;
   Ship* Convoy[3]={};
   int32 Lost=0;
   if (Watch)
   {
    J->TryGetNumberField(TEXT("lostTransports"),Lost);
    for (int32 Slot=0;Slot<3;++Slot)
    {
     if (!(Lost & (1<<Slot)))
     {
      auto* Unit=S.FindShip(TCHAR_TO_UTF8(*(Prefix+FString::Printf(TEXT("Transport%d"),Slot))));
      if (!Unit) Missing=true;
      else if (Unit->IsDead() || Unit->IsDying()) {Lost|=1<<Slot;Critical=true;}
      else Convoy[Slot]=Unit;
     }
     if (Lost & (1<<Slot)) --Survivors;
    }
    J->SetNumberField(TEXT("lostTransports"),Lost);
    if (!Survivors)
    {
     Release();Journal.Resolve(Pilot,Id,false);J->SetNumberField(TEXT("state"),3);
     J->SetStringField(TEXT("status"),TEXT("All three transports lost."));Critical=true;continue;
    }
   }
   if (Stage==1)
   {
    if (Expected<1 || Expected>4) continue;
    for(int32 I=0; I<Expected; ++I)
    {
     if (Mask & (1<<I)) continue;
     Ship* NPC=S.FindShip(TCHAR_TO_UTF8(*(Prefix+FString::FromInt(I))));
     if (!NPC) Missing=true;
     else if (NPC->IsDead() || NPC->IsDying())
     {
      Mask |= 1<<I;
      J->SetNumberField(TEXT("lostRaiders"),Mask);
      Critical=true;
     }
     else ++Alive;
    }
    double Wait=0.;
    J->TryGetNumberField(TEXT("restoreWait"),Wait);
    if (Missing)
    {
     // The issuing region owns the encounter even if the player crossed a gate.
     J->SetNumberField(TEXT("restoreWait"),FMath::Min(5.,Wait+Seconds));
     J->SetStringField(TEXT("status"),TEXT("Restoring mission participants."));
     if (ParticipantState(false,true,Alive,Wait)==EParticipantState::Waiting || Craft->GetFlightPhase()<=EOPSMode::ALERT) continue;
     FString Sector;
     if (!J->TryGetStringField(TEXT("combatRegion"),Sector)) Sector=J->GetStringField(TEXT("region"));
     FString SystemName;
     if (!J->TryGetStringField(TEXT("combatSystem"),SystemName)) SystemName=J->GetStringField(TEXT("system"));
     if (Sector!=UTF8_TO_TCHAR(Region->GetName()) || !Region->GetSystem() ||
         SystemName!=UTF8_TO_TCHAR(Region->GetSystem()->GetName()))
     {
      J->SetStringField(TEXT("status"),FString::Printf(TEXT("Return to %s to resume the encounter."),*Sector));
      continue;
     }
    }
    else if (J->HasField(TEXT("restoreWait")))
    {
     J->RemoveField(TEXT("restoreWait"));
     J->SetStringField(TEXT("status"),TEXT("Defeat the raiders and protect any assigned transport."));
    }
   }
   if((Stage==0 && Craft->GetFlightPhase()>EOPSMode::ALERT) || (Stage==1 && Missing))
   {
    FString EnemyDesign;R->TryGetStringField(TEXT("OpponentDesign"),EnemyDesign);
    if(EnemyDesign.IsEmpty())EnemyDesign=Craft->GetIFF()==2?TEXT("Falcon"):TEXT("Cutlass");
    int32 EnemyIFF=Craft->GetIFF()==2?1:3;R->TryGetNumberField(TEXT("OpponentIFF"),EnemyIFF);
    if(EnemyIFF==Craft->GetIFF() || EnemyIFF<1 || EnemyIFF>3)continue;
    auto* Enemy=ShipDesignRegistry::FindLegacy(FName(*EnemyDesign));if(!Enemy)continue;
    FRandomStream Random(J->GetIntegerField(TEXT("seed")));const int32 Count=2+Random.RandRange(0,2);int32 Spawned=0;
    if (Watch)
    {
     auto* Transport=ShipDesignRegistry::FindLegacy(FName(TEXT("Courier")));
     if (!Transport) continue;
     bool Ready=true;
     for (int32 Slot=0;Slot<3;++Slot)
     {
      if (Convoy[Slot] || (Lost & (1<<Slot))) continue;
      const FString Name=Prefix+FString::Printf(TEXT("Transport%d"),Slot);
      Convoy[Slot]=S.CreateShip(TCHAR_TO_UTF8(*Name),"",Transport,Region->GetName(),
          OtherHand(Origin+FVector(8000,(Slot-1)*2000,2000)),Craft->GetIFF());
      if (!Convoy[Slot]) Ready=false;
     }
     if (!Ready) continue;
    }
    Ship* ProtectedShip = Ward;
    if (Protected && !Ward)
    {
     auto* Transport = ShipDesignRegistry::FindLegacy(FName(TEXT("Courier")));
     if (!Transport) continue;
     const FString Name = Prefix + TEXT("Ward");
     ProtectedShip = S.CreateShip(TCHAR_TO_UTF8(*Name),"",Transport,Region->GetName(),OtherHand(Origin+FVector(8000,0,2000)),Craft->GetIFF());
     if (!ProtectedShip) continue;
     if (Supply || Kind == TEXT("Escort"))
     {
      auto* Route = new Instruction(Region,OtherHand(Origin+ReliefOffset));
      Route->SetSpeed(150);
      Route->SetWeaponsFree(0);
      ProtectedShip->AddNavPoint(Route);
      ProtectedShip->SetAutoNav(true);
     }
    }
    if (Supply) EnsureReliefWing(S,*J,Prefix,ProtectedShip);
    for (int32 I=0; I<(Stage==1 ? Expected : Count); ++I)
    {
     const int32 Slot=Stage==1 ? I : Spawned;
     const FString Name = Prefix + FString::FromInt(Slot);
     if ((Mask & (1<<Slot)) || S.FindShip(TCHAR_TO_UTF8(*Name))) continue;
     auto* NPC = S.CreateShip(TCHAR_TO_UTF8(*Name),"",Enemy,Region->GetName(),OtherHand(Origin+FVector(18000+I*1500,2000+I*750,10000)),EnemyIFF);
     if (!NPC) continue;
     Ship* Target = ProtectedShip && Slot % 2 == 0 ? ProtectedShip : Craft;
     if (Watch && Convoy[Slot%3]) Target=Convoy[Slot%3];
     auto* Attack = new Instruction(EInstruction::Intercept,Target->GetName());
     Attack->SetTarget(Target);
     Attack->SetWeaponsFree(1);
     NPC->AddNavPoint(Attack);
     ++Spawned;
    }
    if (Stage==1) { J->SetNumberField(TEXT("restoreWait"),0.); continue; }
    if (!Spawned) { Release(); continue; }
    J->SetStringField(TEXT("combatRegion"),UTF8_TO_TCHAR(Region->GetName()));
    if (Region->GetSystem()) J->SetStringField(TEXT("combatSystem"),UTF8_TO_TCHAR(Region->GetSystem()->GetName()));
    J->SetNumberField(TEXT("enemyCount"),Spawned);
    J->SetNumberField(TEXT("stage"),1);J->SetStringField(TEXT("status"),TEXT("Defeat the raiders and protect any assigned transport."));
   }
   else if(Stage==1)
   {
    Complete = !Supply && ParticipantState(WardLost,Missing,Alive,0.)==EParticipantState::Cleared;
    if (Watch)
    {
     double Held=0.;
     J->TryGetNumberField(TEXT("heldSeconds"),Held);
     if (Craft->GetFlightPhase()>EOPSMode::ALERT) Held+=Seconds;
     J->SetNumberField(TEXT("heldSeconds"),Held);
     Complete=Held>=180.;
     J->SetStringField(TEXT("status"),FString::Printf(TEXT("%d/3 transports remaining. Hold for %d seconds."),
        Survivors,FMath::Max(0,FMath::CeilToInt(180.-Held))));
    }
    if (GeneratedPatrol)
    {
     const FString Home = J->GetStringField(TEXT("startDock"));
     Ship* Anchor = Home.IsEmpty() ? nullptr : S.FindShip(TCHAR_TO_UTF8(*Home));
     if (Anchor && Anchor->GetRegion()!=Region) Anchor=nullptr;
     const FVector Centre = Anchor ? Anchor->GetLocation() : Origin;
     const SSWPatrol::FRoute Route(J->GetIntegerField(TEXT("seed")));
     int32 Fix=0;
     J->TryGetNumberField(TEXT("patrolFix"),Fix);
     Fix=FMath::Clamp(Fix,0,4);
     const bool Flying=Craft->GetFlightPhase()>EOPSMode::ALERT;
     const bool AtFix=Route.Reached(Fix,Here-Centre);
     if (Flying && Fix<4 && AtFix)
     {
      ++Fix;
      J->SetNumberField(TEXT("patrolFix"),Fix);
      Critical=true;
     }
     Complete &= Fix==4 && (Home.IsEmpty() ? Route.Reached(4,Here-Centre) : DockName(Craft)==Home);
     if (Flying && !Complete && Craft->GetElementIndex()==1)
     {
      auto& Points=Craft->GetFlightPlan();
      const FString Tag=Prefix+TEXT("CAP");
      if (Points.size()!=5 || !Points.at(0) || !Points.at(0)->GetTargetDesc() ||
          Tag!=UTF8_TO_TCHAR(Points.at(0)->GetTargetDesc()))
      {
       Craft->SetAutoNav(false);
       Craft->ClearFlightPlan();
       for (int32 Index=0; Index<=4; ++Index)
       {
        const bool Return=Index==4;
        const FVector Offset=Return && Anchor && !Anchor->IsGroundUnit() ?
            -Anchor->GetCam().vpn()*15000. + Anchor->GetCam().vup()*1500. : Route.Offset[Index];
        auto* Nav=new Instruction(Region,OtherHand(Centre+Offset),
            Return ? (Anchor ? EInstruction::RTB : EInstruction::Vector) : EInstruction::Patrol);
        if (Anchor) Nav->FollowContact(Anchor,OtherHand(Offset));
        Nav->SetSpeed(Return ? 250 : 350);
        Nav->SetWeaponsFree(1);
        if (Return) Nav->SetTargetDesc("RTB"); else Nav->SetTargetDesc(TCHAR_TO_UTF8(*Tag));
        Craft->AddNavPoint(Nav);
       }
      }
      for (int32 Index=0; Index<Fix && Index<Points.size(); ++Index)
       Points.at(Index)->SetStatus(INSTRUCTION_STATUS::COMPLETE);
     }
     J->SetStringField(TEXT("status"),Fix<4 ?
         FString::Printf(TEXT("CAP %d/4. Raiders remaining %d."),Fix+1,Alive) :
         Alive ? FString(TEXT("Destroy remaining raiders before recovery.")) :
         Home.IsEmpty() ? FString(TEXT("WP5 RTB to departure fix.")) : TEXT("WP5 RTB to ")+Home);
    }
    if (Kind == TEXT("Escort"))
    {
     bool Arrived = false;
     J->TryGetBoolField(TEXT("wardArrived"), Arrived);
     if (!Arrived && FVector::DistSquared(Ward->GetLocation(),Origin+FVector(25000,1000,7000)) < FMath::Square(2500.0))
     {
      Arrived = true;
      J->SetBoolField(TEXT("wardArrived"),true);
     }
     Complete &= Arrived;
    }
   }
  }
  else if(RequiresLocalRoute(Kind))
  {
   const bool Local=Region->GetSystem() && J->GetStringField(TEXT("system"))==UTF8_TO_TCHAR(Region->GetSystem()->GetName())
        && J->GetStringField(TEXT("region"))==UTF8_TO_TCHAR(Region->GetName());
   const bool Relay=Kind==TEXT("RelayCalibration");
   const bool Salvage=Kind==TEXT("Salvage");
   const bool Bounty=Kind==TEXT("Bounty");
   const auto FailContract=[&](const TCHAR* Message)
   {
    Release();
    Journal.Resolve(Pilot,Id,false);
    J->SetStringField(TEXT("status"),Message);
    J->SetNumberField(TEXT("state"),3);
    Critical=true;
   };
   if(Salvage && Stage==3 && !Craft->HasCourierPackage(Package(Id)))
   {
    FailContract(TEXT("Recorder missing from cargo hold."));
    continue;
   }
   const FString Home=J->GetStringField(TEXT("startDock"));
   if(!Local)
   {
    if(Kind==TEXT("TrafficStop") && Stage==1)
    {
     P.EnforcementStanding=ssw::traffic::Standing(P.EnforcementStanding,ssw::traffic::Phase::Escape);
     FailContract(TEXT("Left the inspection area. Enforcement -1."));
     continue;
    }
    J->SetNumberField(TEXT("hold"),0.);
    J->SetNumberField(TEXT("navStage"),-1);
    J->SetStringField(TEXT("status"),TEXT("Return to the issuing region to resume."));
   }
   else if(Kind==TEXT("RelayRepair") && Stage!=3)
   {
    // Use the journal key for encounter ownership and restore the same fault on reload.
    const FString Target=Prefix+TEXT("Relay");
    Ship* Satellite=S.FindShip(TCHAR_TO_UTF8(*Target));
    if(Satellite && (Satellite->IsDead() || Satellite->IsDying()))
    {
     FailContract(TEXT("Relay destroyed. Remote service is no longer possible."));
     continue;
    }
    if(Craft->GetFlightPhase()<=EOPSMode::ALERT)
    {
     J->SetNumberField(TEXT("hold"),0.);
     J->SetStringField(TEXT("status"),TEXT("Launch to service the relay."));
     continue;
    }
    if(!Satellite)
    {
     auto* Design=ShipDesignRegistry::FindLegacy(FName(TEXT("Relay1")));
     if(!Design){FailContract(TEXT("Relay equipment unavailable."));continue;}
     Satellite=S.CreateShip(TCHAR_TO_UTF8(*Target),"",Design,Region->GetName(),
        OtherHand(Origin+FVector(18000,2000,10000)),Craft->GetIFF());
     if(!Satellite)continue;
     Satellite->SetEMCON(3);
     J->SetNumberField(TEXT("hold"),0.);
     J->SetNumberField(TEXT("navStage"),-1);
    }
    if(Satellite->GetRegion()!=Region || Satellite->GetIFF()!=Craft->GetIFF() ||
       !Satellite->GetSensor() || Satellite->GetReactors().size()!=1 ||
       Satellite->GetComputers().size()!=1 ||
       Satellite->GetComputers()[0]->GetComputerType()!=EComputerType::COMMUNICATIONS)
    {
     FailContract(TEXT("Relay equipment mismatch."));
     continue;
    }
    auto* Radio=Satellite->GetComputers()[0];
    auto* Radar=Satellite->GetSensor();
    auto* Source=Satellite->GetReactors()[0];
    const FVector Center=Satellite->GetLocation();
    const double Hull=Satellite->GetRadius()+Craft->GetRadius();
    const FVector ServicePoint=Center+(Origin-Center).GetSafeNormal()*(Hull+500.);
    int32 Shown=-1;
    J->TryGetNumberField(TEXT("navStage"),Shown);
    if(Shown!=0 || !Craft->GetFlightPlan().size())
    {
     Craft->SetAutoNav(false);
     Craft->ClearFlightPlan();
     auto* Nav=new Instruction(Region,OtherHand(ServicePoint));
     Nav->SetSpeed(30);
     Nav->SetWeaponsFree(0);
     Craft->AddNavPoint(Nav);
     J->SetNumberField(TEXT("navStage"),0);
    }
    const double Gap=FVector::Distance(Here,Center)-Hull;
    const bool Near=Gap>=0. && Gap<=1000.;
    const bool PilotLink=Craft->CanShareTracks();
    double Clock=0.;
    J->TryGetNumberField(TEXT("hold"),Clock);
    if(Stage==0)
    {
     Radio->SetPowerOff();
     Clock=Near && PilotLink ? Clock+Seconds : 0.;
     J->SetStringField(TEXT("status"),!PilotLink ? TEXT("Enable the data link to repair the relay.") :
       FString::Printf(TEXT("Relay clearance %.0f m. Remote reset %.1f/5 s."),Gap,Clock));
     if(Clock>=5.)
     {
      Radio->SetPowerOn();
      J->SetNumberField(TEXT("stage"),1);
      Clock=0.;
     }
    }
    else
    {
     const bool Signal=PilotLink && Satellite->CanShareTracks() && Source->IsPowerOn() &&
       Source->GetRatedOutput()>0. && Radar->IsPowerOn() && Radar->GetOperatingAvailability()>0. &&
       Radar->GetBeamRange()>0.;
     Clock=Near && Signal ? Clock+Seconds : 0.;
     J->SetStringField(TEXT("status"),!Near ? TEXT("Return within 1 km of the relay.") :
       !Signal ? TEXT("No return signal. Check sensor power and radio links.") :
       FString::Printf(TEXT("Verifying relay signal %.1f/3 s."),Clock));
     if(Clock>=3.)
     {
      Craft->SetAutoNav(false);
      Craft->ClearFlightPlan();
      J->SetNumberField(TEXT("stage"),3);
      J->SetStringField(TEXT("status"),TEXT("Signal confirmed. Return to the departure point."));
      Clock=0.;
     }
    }
    J->SetNumberField(TEXT("hold"),Clock);
   }
   else if(Kind==TEXT("TrafficStop") && Stage!=3)
   {
    using namespace ssw::traffic;
    if (Craft->GetFlightPhase()<=EOPSMode::ALERT && Stage==0)
    {
     J->SetStringField(TEXT("status"),TEXT("Launch the Police Zodiac to meet inbound traffic."));
     continue;
    }
    if (FCStringAnsi::Stricmp(Craft->DesignName(),"ZodiacPolice")!=0)
    {
     FailContract(TEXT("Police Zodiac required."));
     continue;
    }
    const unsigned Seed=uint32(J->GetIntegerField(TEXT("seed")));
    const int Runner=int(ContrabandSlot(Seed));
    State Stop;
    if (J->HasField(TEXT("inspectionPhase")))
    {
     Stop.phase=Phase(J->GetIntegerField(TEXT("inspectionPhase")));
     Stop.clearMask=J->GetIntegerField(TEXT("clearMask"));
     Stop.scanning=J->GetIntegerField(TEXT("scanSlot"));
     Stop.held=J->GetNumberField(TEXT("scanTime"));
     Stop.pursuit=J->GetNumberField(TEXT("chaseTime"));
    }
    Ship* Traffic[3]={};
    int Selected=-1;
    double Range=0.;
    bool Harmed=J->HasField(TEXT("trafficLost"));
    auto* Transport=ShipDesignRegistry::FindLegacy(FName(TEXT("ZodiacCargo")));
    if(!Transport){FailContract(TEXT("Inspection traffic unavailable."));continue;}
    bool Missing=false;
    for(int Slot=0;Slot<3 && !Harmed;++Slot)
    {
     const FString Name=Prefix+FString::Printf(TEXT("Inbound%d"),Slot+1);
     auto* Vessel=S.FindShip(TCHAR_TO_UTF8(*Name));
     const FString Key=FString::Printf(TEXT("traffic%d"),Slot);
     if(!Vessel)
     {
      FVector Start=Origin+FVector(5500.,0.,(Slot-1)*1800.);
      if(J->HasField(Key+TEXT("X")))
       Start=FVector(J->GetNumberField(Key+TEXT("X")),J->GetNumberField(Key+TEXT("Y")),J->GetNumberField(Key+TEXT("Z")));
      Vessel=S.CreateShip(TCHAR_TO_UTF8(*Name),"",Transport,Region->GetName(),OtherHand(Start),Craft->GetIFF());
      if(!Vessel){Missing=true;break;}
      SSWFreightManifest::FLoad Load;
      Load.Item=Slot==Runner?TEXT("cipher relays"):Slot==0?TEXT("avionics"):TEXT("carbon composite");
      Load.Unit=TEXT("units");
      Load.Quantity=8;
      Vessel->SetSimulatedCargo(MoveTemp(Load));
      J->SetNumberField(Key+TEXT("Hull"),Vessel->GetIntegrity());
     }
     Traffic[Slot]=Vessel;
     const FVector Pos=Vessel->GetLocation();
     J->SetNumberField(Key+TEXT("X"),Pos.X);
     J->SetNumberField(Key+TEXT("Y"),Pos.Y);
     J->SetNumberField(Key+TEXT("Z"),Pos.Z);
     Harmed=Vessel->IsDead() || Vessel->IsDying() || (J->HasField(Key+TEXT("Hull")) &&
         Vessel->GetIntegrity()<J->GetNumberField(Key+TEXT("Hull")));
     if(Craft->GetTarget()==Vessel)
     {
      Selected=Slot;
      Range=FVector::Distance(Here,Pos);
     }
    }
    if(Missing){FailContract(TEXT("Traffic could not be restored."));continue;}
    auto* Scanner=Craft->GetSensor();
    bool Powered=Scanner && Scanner->IsPowerOn() && Scanner->GetOperatingAvailability()>0. &&
        Scanner->GetBeamRange()>=Range && Craft->GetFlightPhase()>EOPSMode::ALERT;
    FString Cargo;
    if(Selected>=0 && !Harmed)
    {
     const auto& Manifest=Traffic[Selected]->GetCargoManifest();
     if(!Manifest.IsSet() || Manifest->Quantity<1){FailContract(TEXT("Cargo manifest missing."));continue;}
     Cargo=Manifest->Item;
     if((Cargo==TEXT("cipher relays"))!=(Selected==Runner)){FailContract(TEXT("Manifest mismatch."));continue;}
    }
    const auto Before=Stop.phase;
    const int Cleared=Stop.clearMask;
    const State PriorStop=Stop;
    ssw::traffic::Advance(Stop,Seed,{Selected,Range,Powered,Harmed,Seconds});
    const int Call=PilotRadio::TrafficCall(PriorStop,Stop,Stage==0 && !J->HasField(TEXT("inspectionPhase")));
    if (Call>=0) RadioVox::PilotCall(Craft,Call);
    if(Stop.phase==Phase::Harm || Stop.phase==Phase::Escape)
    {
     P.EnforcementStanding=Standing(P.EnforcementStanding,Stop.phase);
     FailContract(Stop.phase==Phase::Harm?TEXT("Protected transport damaged. Enforcement -5."):TEXT("Smuggler escaped. Enforcement -1."));
     continue;
    }
    J->SetNumberField(TEXT("stage"),1);
    J->SetNumberField(TEXT("inspectionPhase"),int(Stop.phase));
    J->SetNumberField(TEXT("clearMask"),Stop.clearMask);
    J->SetNumberField(TEXT("scanSlot"),Stop.scanning);
    J->SetNumberField(TEXT("scanTime"),Stop.held);
    J->SetNumberField(TEXT("chaseTime"),Stop.pursuit);
    Critical|=Before!=Stop.phase || Cleared!=Stop.clearMask;
    if(Stop.phase==Phase::Return)
    {
     Craft->SetAutoNav(false);
     Craft->ClearFlightPlan();
     J->SetNumberField(TEXT("stage"),3);
     J->SetStringField(TEXT("status"),TEXT("Transport detained. Return to dispatch."));
     Release();
     continue;
    }
    const bool Chase=Stop.phase==Phase::Pursue;
    if(Chase && Before!=Stop.phase){Craft->SetAutoNav(false);Craft->ClearFlightPlan();}
    for(int Slot=0;Slot<3;++Slot)
    {
     Ship* Vessel=Traffic[Slot];
     const bool Flee=Chase && Slot==Runner;
     if(Flee && Before!=Stop.phase)Vessel->ClearFlightPlan();
     if(!Vessel->GetFlightPlan().size())
     {
      auto* Route=new Instruction(Region,OtherHand(Origin+FVector(40000.,0.,(Slot-1)*1800.)));
      Route->SetSpeed(Flee?95:20);
      Route->SetWeaponsFree(0);
      Vessel->AddNavPoint(Route);
      Vessel->SetAutoNav(true);
     }
    }
    int Next=Runner;
    if(!Chase)for(int Slot=0;Slot<3;++Slot)if(!(Stop.clearMask & (1<<Slot))){Next=Slot;break;}
    const FVector Aim=Traffic[Next]->GetLocation();
    if(!J->HasField(TEXT("guide")) || J->GetIntegerField(TEXT("guide"))!=Next || !Craft->GetFlightPlan().size() ||
       FVector::Distance(Aim,FVector(J->GetNumberField(TEXT("guideX")),J->GetNumberField(TEXT("guideY")),J->GetNumberField(TEXT("guideZ"))))>700.)
    {
     Craft->ClearFlightPlan();
     auto* Guide=new Instruction(Region,OtherHand(Aim));
     Guide->SetSpeed(140); Guide->SetWeaponsFree(0); Craft->AddNavPoint(Guide);
     J->SetNumberField(TEXT("guide"),Next);
     J->SetNumberField(TEXT("guideX"),Aim.X);
     J->SetNumberField(TEXT("guideY"),Aim.Y);
     J->SetNumberField(TEXT("guideZ"),Aim.Z);
    }
    FString Message=FString::Printf(TEXT("Target Inbound%d within 1.5 km. Weapons hold."),Next+1);
    if(Chase)Message=FString::Printf(TEXT("Cipher relays! Pursue Inbound%d, hold within 500 m %.1f/4 s. %.0f s left."),Runner+1,Stop.held,90.-Stop.pursuit);
    else if(Selected>=0 && (Stop.clearMask & (1<<Selected))) Message=FString::Printf(TEXT("%s cleared. Target Inbound%d."),*Cargo,Next+1);
    else if(Selected>=0) Message=FString::Printf(TEXT("Inbound%d %.0f m. Powered scan within 1.5 km %.1f/3 s."),Selected+1,Range,Stop.held);
    J->SetStringField(TEXT("status"),Message);
   }
   else if(Bounty && Stage!=3)
   {
    // A missing actor after a reload is never proof of a kill.
    const FString Target=Prefix+FString::Printf(TEXT("Outlaw-%08X"),uint32(J->GetIntegerField(TEXT("seed"))));
    Ship* Outlaw=S.FindShip(TCHAR_TO_UTF8(*Target));
    if(Stage==1 && HasWarrantKill(*Craft,Target))
    {
     J->SetNumberField(TEXT("stage"),3);
     J->SetStringField(TEXT("status"),TEXT("Kill confirmed. Return to claim the warrant."));
    }
    else if(Outlaw && (Outlaw->IsDead() || Outlaw->IsDying()))
    {
     FailContract(TEXT("Warrant lost. No personal kill confirmed."));
    }
    else if(Craft->GetFlightPhase()>EOPSMode::ALERT)
    {
     if(!Outlaw)
     {
      const FName DesignName(*R->GetStringField(TEXT("OpponentDesign")));
      const int32 IFF=R->GetIntegerField(TEXT("OpponentIFF"));
      auto* Design=ShipDesignRegistry::FindLegacy(DesignName);
      if(!Design || IFF==Craft->GetIFF() || IFF<1 || IFF>3)
      {
       FailContract(TEXT("Warrant withdrawn. No valid hostile target."));
       continue;
      }
      Outlaw=S.CreateShip(TCHAR_TO_UTF8(*Target),"",Design,Region->GetName(),
          OtherHand(Origin+FVector(18000,2000,10000)),IFF);
      if(!Outlaw)continue;
      auto* Attack=new Instruction(EInstruction::Intercept,Craft->GetName());
      Attack->SetWeaponsFree(1);
      Outlaw->AddNavPoint(Attack);
      J->SetNumberField(TEXT("stage"),1);
     }
     J->SetStringField(TEXT("status"),FString::Printf(TEXT("Warrant target %s, %.2f km. Personal kill required."),
         *Target,FVector::Distance(Here,Outlaw->GetLocation())/1000.));
    }
   }
   else if(Stage==3 && !Home.IsEmpty())
   {
    J->SetStringField(TEXT("status"),TEXT("Recover aboard ")+Home+TEXT(" to complete the assignment."));
    Complete=DockName(Craft)==Home;
   }
   else
   {
    const FVector Fixes[]={FVector(18000,2000,0),FVector(-9000,2750,15588),FVector(-9000,3500,-15588),FVector::ZeroVector};
    const FVector Point=Origin+Fixes[FMath::Clamp(Stage,0,3)];
    int32 Shown=-1;
    J->TryGetNumberField(TEXT("navStage"),Shown);
    if(Shown!=Stage || !Craft->GetFlightPlan().size())
    {
     Craft->SetAutoNav(false);
     Craft->ClearFlightPlan();
     auto* Nav=new Instruction(Region,OtherHand(Point));
     Nav->SetSpeed(Stage==3 ? 250 : 130);
     Nav->SetWeaponsFree(0);
     Craft->AddNavPoint(Nav);
     J->SetNumberField(TEXT("navStage"),Stage);
    }
    const double Range=FVector::Distance(Here,Point);
    const double Radius=(Salvage && Stage==0) || (!Relay && Stage==2) ? 500. : 1000.;
    double Hold=0.;
    J->TryGetNumberField(TEXT("hold"),Hold);
    const bool Inside=Range<=Radius && Craft->GetFlightPhase()>EOPSMode::ALERT;
    Hold=Inside ? Hold+Seconds : 0.;
    J->SetNumberField(TEXT("hold"),Hold);
    if(Salvage && Stage==0)
    {
     J->SetStringField(TEXT("status"),FString::Printf(TEXT("Recorder %.2f km. Salvage %.1f/5 s."),Range/1000.,Hold));
     if(Hold>=5.)
     {
      if(!Craft->LoadCourierPackage(Package(Id),R->GetNumberField(TEXT("CargoTonnes"))))
      {
       J->SetStringField(TEXT("status"),TEXT("Clear space for the sealed recorder and retry."));
       continue;
      }
      Craft->SyncCargoInventory(P.Economy);
      Craft->SetAutoNav(false);
      Craft->ClearFlightPlan();
      J->SetNumberField(TEXT("stage"),3);
      J->SetNumberField(TEXT("hold"),0.);
      J->SetStringField(TEXT("status"),TEXT("Recorder secured. Return for analysis."));
      Critical=true;
     }
     continue;
    }
    const TCHAR* Label=Stage==3 ? TEXT("Departure fix") : Relay ? TEXT("Relay") :
        Stage==2 ? TEXT("Transmitter") : TEXT("Bearing");
    FString Progress=FString::Printf(TEXT("%s %d/4, %.2f km"),Label,Stage+1,Range/1000.);
    if((Bounty || Salvage || Kind==TEXT("TrafficStop") || Kind==TEXT("RelayRepair")) && Stage==3)Progress=FString::Printf(TEXT("Departure fix, %.2f km"),Range/1000.);
    if(Relay && Stage<3)Progress+=FString::Printf(TEXT("  Hold %.1f/5 s"),Hold);
    J->SetStringField(TEXT("status"),Progress);
    if(Inside && (Stage==3 || !Relay || Hold>=5.))
    {
     Craft->SetAutoNav(false);
     Craft->ClearFlightPlan();
     if(Stage==3)Complete=true;
     else
     {
      J->SetNumberField(TEXT("stage"),Stage+1);
      J->SetNumberField(TEXT("hold"),0.);
     }
    }
   }
  }
  else if(Survey)
  {
   const int32 Count=Kind==TEXT("Recon")?4:3;const double Angle=Stage*2*PI/Count;const FVector Point=Origin+FVector(FMath::Cos(Angle)*18000,2000+Stage*750,FMath::Sin(Angle)*18000);
   int32 Shown=-1;J->TryGetNumberField(TEXT("navStage"),Shown);if(Shown!=Stage){Craft->SetAutoNav(false);Craft->ClearFlightPlan();auto* N=new Instruction(Region,OtherHand(Point));N->SetSpeed(250);N->SetWeaponsFree(0);Craft->AddNavPoint(N);J->SetNumberField(TEXT("navStage"),Stage);}
   J->SetStringField(TEXT("status"),FString::Printf(TEXT("Survey point %d/%d: range %.2f km; bearing %.1f degrees."),Stage+1,Count,FVector::Distance(Here,Point)/1000,(Point-Here).Rotation().Yaw));
   if(FVector::DistSquared(Here,Point)<FMath::Square(1800.0)){++Stage;J->SetNumberField(TEXT("stage"),Stage);Complete=Stage>=Count;}
  }
  else if(Sealed)
  {
   const FString Dock=DockName(Craft);const double Tonnes=R->GetNumberField(TEXT("CargoTonnes"));
   if(Stage==0)
   {
    if(Kind==TEXT("Rescue"))
    {
     const FString Name=Prefix+TEXT("Survivors");auto* Shuttle=S.FindShip(TCHAR_TO_UTF8(*Name));
     if(!Shuttle){auto* Design=ShipDesignRegistry::FindLegacy(FName(TEXT("Zodiac")));if(Design)Shuttle=S.CreateShip(TCHAR_TO_UTF8(*Name),"",Design,Region->GetName(),OtherHand(Origin+FVector(14000,0,8000)),0);if(Shuttle)Shuttle->StopScriptedMotion();}
     if(Shuttle)J->SetStringField(TEXT("status"),FString::Printf(TEXT("Recover survivors from %s within 750 m. Current range %.2f km."),*Name,FVector::Distance(Here,Shuttle->GetLocation())/1000));
     if(Shuttle && FVector::DistSquared(Here,Shuttle->GetLocation())<FMath::Square(750.0) && Craft->LoadCourierPackage(Package(Id),Tonnes)){J->SetNumberField(TEXT("stage"),1);
      J->SetStringField(TEXT("rescueSource"),Name);
      J->SetStringField(TEXT("rescueVessel"),UTF8_TO_TCHAR(Craft->GetName()));
      S.DestroyShip(Shuttle);}
    }
    else if(!Dock.IsEmpty() && Dock==J->GetStringField(TEXT("startDock")) && Craft->LoadCourierPackage(Package(Id),Tonnes))J->SetNumberField(TEXT("stage"),1);
    else J->SetStringField(TEXT("status"),TEXT("Dock at the pickup carrier to load the sealed dispatch."));
   }
   else
   {
    J->SetStringField(TEXT("status"),TEXT("Deliver the sealed package to ")+J->GetStringField(TEXT("destination")));
    if(!Craft->HasCourierPackage(Package(Id))){Journal.Resolve(Pilot,Id,false);J->SetNumberField(TEXT("state"),3);Critical=true;continue;}
    if(Dock.IsEmpty())J->SetBoolField(TEXT("departed"),true);bool Departed=false;J->TryGetBoolField(TEXT("departed"),Departed);
    Complete=Departed && Dock==J->GetStringField(TEXT("destination"));
   }
  }
  else if(Freight)
  {
   const double Tonnes=R->GetNumberField(TEXT("CargoTonnes"));FString CargoItem;R->TryGetStringField(TEXT("CargoItem"),CargoItem);const FName Item=DataTableUtils::MakeValidName(!CargoItem.IsEmpty()?CargoItem:Kind==TEXT("OreDelivery")?TEXT("magnetite"):J->GetStringField(TEXT("rule"))==TEXT("ShipyardSupply")?TEXT("structural alloy"):J->GetStringField(TEXT("rule"))==TEXT("MachineParts")?TEXT("machine parts"):TEXT("industrial concentrate"));
   const FName Hold=Craft->GetCargoInventoryKey();Craft->SyncCargoInventory(P.Economy);const FString Dock=DockName(Craft);FName Destination;
   for(const auto& Pair:P.Economy.Inventories)if(Pair.Value.Owner==FEconomyRuntime::IndustryOwner() && Pair.Value.bOperational && Pair.Key.ToString().StartsWith(J->GetStringField(TEXT("system"))+TEXT("/")) && Pair.Key.ToString().Contains(TEXT("/")+Dock+TEXT("/")) && Pair.Value.DesiredStock.Contains(Item)){Destination=Pair.Key;break;}
   double UnitMass=1;J->TryGetNumberField(TEXT("unitMass"),UnitMass);if(!FMath::IsFinite(UnitMass) || UnitMass<=0)continue;
   double Quantity=Tonnes/UnitMass;
   if(Kind==TEXT("Freight") && Stage==0 && !Dock.IsEmpty())
   {
    TArray<FName> Keys;P.Economy.Inventories.GetKeys(Keys);Keys.Sort([](FName A,FName B){return A.LexicalLess(B);});
    for(FName Key:Keys)if(Key.ToString().Contains(TEXT("/")+Dock+TEXT("/")) && P.Economy.Inventories[Key].Owner==FEconomyRuntime::IndustryOwner() )
    {
     auto Candidate=P.Economy;const auto* Stock=Candidate.Inventories[Key].Items.FindByPredicate([&](const auto& Stack){return Stack.Type==Item;});if(!Stock || Stock->UnitTonnes<=0)continue;UnitMass=Stock->UnitTonnes;Quantity=Tonnes/UnitMass;if(FEconomyLedger::Available(Candidate,Key,Item)+UE_SMALL_NUMBER<Quantity)continue;
     const int64 Collateral=FMath::CeilToInt64(Quantity*FMath::Max(1LL,Candidate.Inventories[Key].AskPrices.FindRef(Item)));
     if(!FEconomyLedger::Pay(Candidate,FEconomyLedger::Pilot(),Bond,Collateral,FGuid::NewGuid(),TEXT("Independent freight cargo bond")) || !FEconomyLedger::Withdraw(Candidate,FEconomyRuntime::IndustryOwner(),Key,Item,Quantity) || !FEconomyLedger::Deposit(Candidate,Hold,Item,Quantity,UnitMass))continue;
     P.Economy=MoveTemp(Candidate);J->SetNumberField(TEXT("unitMass"),UnitMass);J->SetNumberField(TEXT("bond"),double(Collateral));J->SetStringField(TEXT("pickupInventory"),Key.ToString());J->SetNumberField(TEXT("stage"),1);Craft->ApplyCargoInventoryToManifest(P.Economy);break;
    }
   }
   const double Aboard=FEconomyLedger::Available(P.Economy,Hold,Item);
   J->SetStringField(TEXT("status"),FString::Printf(TEXT("Deliver %.2f t %s to a docked facility that needs it. Aboard %.2f t. Freight pickup requires source stock and a refundable cargo bond."),Tonnes,*Item.ToString(),Aboard*UnitMass));
   FString Pickup;J->TryGetStringField(TEXT("pickupInventory"),Pickup);
   if(!Dock.IsEmpty() && !Destination.IsNone() && Destination.ToString()!=Pickup && Aboard>=Quantity && (Kind==TEXT("OreDelivery") || Stage==1))
   {
    auto Candidate=P.Economy;if(FEconomyLedger::Withdraw(Candidate,FEconomyLedger::Pilot(),Hold,Item,Quantity) && FEconomyLedger::Deposit(Candidate,Destination,Item,Quantity,UnitMass)){Delivery=MoveTemp(Candidate);Complete=true;}
   }
  }
  if(Complete)
  {
   const int64 Base=Supply ? int64(J->GetNumberField(TEXT("credits")))*Delivered/1000 : Watch ? int64(J->GetNumberField(TEXT("credits")))*Survivors/3 : int64(J->GetNumberField(TEXT("credits"))),Bonus=Elapsed<=R->GetNumberField(TEXT("TimeBonusSeconds"))?int64(R->GetNumberField(TEXT("TimeBonusCredits"))):0;
   const int64 Return=(!Craft || EscortLost || DockName(Craft).IsEmpty())?0:int64(R->GetNumberField(TEXT("RecoveryBonusCredits")));auto Candidate=Delivery?*Delivery:P.Economy;double BondValue=0;J->TryGetNumberField(TEXT("bond"),BondValue);
   if(BondValue>0 && !FEconomyLedger::Pay(Candidate,Bond,FEconomyLedger::Pilot(),int64(BondValue),FGuid::NewGuid(),TEXT("Independent freight cargo bond refund")))continue;
   const int64 Balance=TransactionAI::Balance(Candidate);if(Balance>MAX_int64-Base-Bonus-Return)continue;
   if(!TransactionAI::ReconcileExternalBalance(Candidate,FEconomyLedger::Pilot(),Balance+Base+Bonus+Return,FName(*J->GetStringField(TEXT("title"))),TEXT("Independent agent assignment"),EWalletTransactionCategory::MissionReward,Receipt(Id),Receipt(Id)))continue;
   if(!Journal.Resolve(Pilot,Id,true))continue;P.Economy=MoveTemp(Candidate);if(Craft && !Supply)Craft->ApplyCargoInventoryToManifest(P.Economy);J->SetNumberField(TEXT("state"),2);P.MarkMissionCompleted(Campaign::SINGLE_MISSIONS,Id);
   if(Kind==TEXT("TrafficStop"))P.EnforcementStanding=ssw::traffic::Standing(P.EnforcementStanding,ssw::traffic::Phase::Return);
   const int32 Points=Supply ? J->GetIntegerField(TEXT("score"))*Delivered/1000 : J->GetIntegerField(TEXT("score"));
   if(auto* Character=PlayerCharacter::GetCurrentPlayer();Character && AgentAI::PilotKey(*Character)==Pilot){Character->AddPoints(Points);P.PlayerPoints=Character->GetPoints();P.Rank=Character->GetRank();}else P.PlayerPoints=int32(FMath::Clamp(int64(P.PlayerPoints)+Points,0LL,int64(MAX_int32)));
   Release();
   const FString Completion = Supply ? FString::Printf(TEXT("Completed. %s %lld credits awarded."),*SupplyReport,Base+Bonus+Return) : Kind==TEXT("RelayRepair") ? FString::Printf(TEXT("Completed. Relay link verified and service report returned. %lld credits awarded."),Base+Bonus+Return) : Watch ? FString::Printf(TEXT("%d/3 transports saved. %lld credits awarded."),Survivors,Base) : Kind == TEXT("Rescue")
       ? FString::Printf(TEXT("Rescue delivered to %s. Headcount unknown. Credits and score recorded."), *J->GetStringField(TEXT("destination")))
       : FString(TEXT("Completed. Credits and score recorded."));
   J->SetNumberField(TEXT("awardedPoints"),Points);
   J->SetNumberField(TEXT("awardedCredits"),double(Base+Bonus+Return));
   J->SetStringField(TEXT("status"),Completion);Critical=true;
  }
  Critical|=OldStage!=J->GetIntegerField(TEXT("stage")) || OldState!=J->GetIntegerField(TEXT("state"));
 }
 if(Changed)Write(P,Root);return Critical;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWRestoreEncounter,"Starshatter.Operations.RestoreEncounter",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWRestoreEncounter::RunTest(const FString&)
{
 auto Profile=MakeUnique<FS_PlayerGameInfo>();
 Profile->DynamicAssignmentsJson=TEXT(R"json({"jobs":[{"id":950001,"state":1,"stage":1,"enemyCount":3}]})json");
 TestTrue(TEXT("Missing participants cannot award or fail"),ParticipantState(false,true,0,1.)==EParticipantState::Waiting);
 TestTrue(TEXT("Late roster resumes"),ParticipantState(false,false,2,1.)==EParticipantState::Active);
 TestTrue(TEXT("Restore after grace"),ParticipantState(false,true,0,5.)==EParticipantState::Rebuild);
 TestFalse(TEXT("Foreign assignment ignored"),DynamicMissionAI::RecordLoss(*Profile,TEXT("Job950002-0")));
 TestFalse(TEXT("Unknown participant ignored"),DynamicMissionAI::RecordLoss(*Profile,TEXT("Job950001-3")));
 TestTrue(TEXT("Kill"),DynamicMissionAI::RecordLoss(*Profile,TEXT("Job950001-1")));
 TestTrue(TEXT("Duplicate callback"),DynamicMissionAI::RecordLoss(*Profile,TEXT("Job950001-1")));
 TestTrue(TEXT("Escort wing loss"),DynamicMissionAI::RecordLoss(*Profile,TEXT("Job950001-Wing")));
 const auto AfterWing=Find(Read(*Profile),950001);
 TestTrue(TEXT("Wing loss persists without failing delivery"),AfterWing && AfterWing->GetBoolField(TEXT("wingLost")) && !AfterWing->HasField(TEXT("wardLost")));
 TestTrue(TEXT("Protectee death"),DynamicMissionAI::RecordLoss(*Profile,TEXT("Job950001-Ward")));
 const auto Reloaded=Find(Read(*Profile),950001);
 if (!Reloaded) return false;
 TestEqual(TEXT("Persistent slot mask"),Reloaded->GetIntegerField(TEXT("lostRaiders")),2);
 TestTrue(TEXT("Death wins over simultaneous last kill"),ParticipantState(Reloaded->GetBoolField(TEXT("wardLost")),false,0,0.)==EParticipantState::Failed);
 TestTrue(TEXT("All losses accounted for"),ParticipantState(false,false,0,0.)==EParticipantState::Cleared);
 return true;
}
#endif
