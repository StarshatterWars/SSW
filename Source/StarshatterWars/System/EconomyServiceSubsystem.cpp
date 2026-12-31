#include "EconomyServiceSubsystem.h"
#include "EconomyAuthority.h"
#include "RegionalBelt.h"
#include "Sim.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "CampaignFleetTransit.h"
#include "GalaxyTrafficSubsystem.h"
#include "FractalVerseSubsystem.h"
#include "HttpModule.h"
#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Interfaces/IHttpResponse.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "HAL/PlatformProcess.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
namespace
{
constexpr int32 MaxReplyBytes=16*1024*1024;
constexpr int32 MaxNpcReplyBytes=128*1024*1024;
// The UE 5.8 shared JSON key pool hashes Len() bytes of UTF-16 keys.
// Inventory IDs share long prefixes. Keep distinct IDs in the object's own map
// while still pooling recurring small property names.
struct FNpcJsonPolicy : FJsonSerializerPolicy_JsonObject
{
    static void AddValueToObject(FStackState& State, const FString& Key, FValue& Value)
    {
#if !UE_JSONOBJECT_LEGACY_STRING_KEYS
        if (Key.Len() > 24 || State.Object->Values.Num() >= 256)
        {
            State.Object->Values.Add(UE::FSharedString(FStringView(Key)), Value);
            return;
        }
#endif
        FJsonSerializerPolicy_JsonObject::AddValueToObject(State, Key, Value);
    }
};
TSharedPtr<FJsonObject> Decode(FHttpResponsePtr Response, int32 Limit=MaxReplyBytes)
{
    TSharedPtr<FJsonObject> Root;
    if(!Response||Response->GetContent().Num()>Limit)return nullptr;
    const auto Reader=TJsonReaderFactory<>::Create(Response->GetContentAsString());
    const bool Valid=Limit==MaxNpcReplyBytes
        ? TJsonSerializer<FNpcJsonPolicy>::Deserialize(Reader,Root)
        : FJsonSerializer::Deserialize(Reader,Root);
    if(!Valid)return nullptr;
    return Root;
}
bool Count(const TSharedPtr<FJsonObject>& Root,const TCHAR* Name,int32& Out)
{double V=0;if(!Root->TryGetNumberField(Name,V)||!FMath::IsFinite(V)||V<0||V>1000000000||V!=FMath::FloorToDouble(V))return false;Out=int32(V);return true;}
}
bool UEconomyServiceSubsystem::ShouldCreateSubsystem(UObject* Outer)const
{
    return Super::ShouldCreateSubsystem(Outer)&&(!IsRunningCommandlet()||FParse::Param(FCommandLine::Get(),TEXT("SSWIntegrationEconomy")))&&UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Client&&
        (!FApp::IsUnattended()||UFractalVerseSubsystem::ProcessRole()==EFractalVerseRole::Server||FParse::Param(FCommandLine::Get(),TEXT("SSWIntegrationEconomy")));
}
void UEconomyServiceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);Address=FEconomyServiceEndpoint::Load();
    bExternalRequired=SSWEconomyAuthority::RequiresService();
    if(!Address.bValid){Disconnected(Address.Error);return;}
    PollHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,[this](float){Poll();return !bStopping;}),2.0f);
    // Let the core ticker issue the first heartbeat after engine startup.
    // During map loading the HTTP manager may not tick for several seconds.
}
void UEconomyServiceSubsystem::Deinitialize()
{
    bStopping=true;FTSTicker::GetCoreTicker().RemoveTicker(PollHandle);PollHandle.Reset();
    for(auto& Request:Requests)if(Request){Request->OnProcessRequestComplete().Unbind();Request->CancelRequest();}
    Requests.Reset();CampaignFleetTransit::ResetGateCatalog();Super::Deinitialize();
}
void UEconomyServiceSubsystem::Disconnected(const FString& Reason)
{
    bProjectionReady=false;Cached.bConnected=false;Cached.bNpcAuthorityActive=false;Cached.PingMs=-1;Cached.Error=Reason;OnStatusChanged.Broadcast();
}
void UEconomyServiceSubsystem::RetryHeartbeat(const FString& Reason)
{
    HeartbeatFailures=FMath::Min(HeartbeatFailures+1,4);
    NextHeartbeatAt=FPlatformTime::Seconds()+double(1 << HeartbeatFailures);
    Disconnected(Reason);
}
void UEconomyServiceSubsystem::Poll()
{
    const double Began=FPlatformTime::Seconds();
    if(bStopping||bPolling||!Address.bValid||Began<NextHeartbeatAt)return;bPolling=true;
    const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
    auto Request=FHttpModule::Get().CreateRequest();Request->SetURL(Address.Url+TEXT("/status"));Request->SetVerb(TEXT("GET"));
    // Blocking map transitions can stall delivery even on a healthy loopback link.
    // Keep network inactivity bounded independently of the total callback budget.
    Request->SetActivityTimeout(8.f);
    Request->SetTimeout(20.f);
    Request->SetHeader(TEXT("Cache-Control"),TEXT("no-store"));
    Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);Requests.Add(Request);
    Request->OnProcessRequestComplete().BindLambda([Weak,Began](FHttpRequestPtr Finished,FHttpResponsePtr Response,bool Success){
        auto* Self=Weak.Get();if(!Self||Self->bStopping)return;Self->Requests.Remove(Finished);Self->bPolling=false;
        const double RoundTrip=FPlatformTime::Seconds()-Began;
        const double LocalUtc=double(FDateTime::UtcNow().ToUnixTimestamp());
        const auto Root=Decode(Response);FString Server;double Protocol=0,Uptime=0,Clock=0,Revision=0,NowUtc=0;bool Online=false,Checkpoint=false;
        if(!Success||!Response||Response->GetResponseCode()!=200||!Root||!Root->TryGetStringField(TEXT("server"),Server)||Server!=TEXT("FractalEconomy")||
           !Root->TryGetNumberField(TEXT("protocol"),Protocol)||Protocol!=1||!Root->TryGetBoolField(TEXT("online"),Online)||!Online||
           !Root->TryGetNumberField(TEXT("serverUtc"),NowUtc)||!FMath::IsFinite(NowUtc)||NowUtc>LocalUtc+10||NowUtc<LocalUtc-10-RoundTrip||
           !Root->TryGetNumberField(TEXT("revision"),Revision)||!FMath::IsFinite(Revision)||Revision<0||Revision>9007199254740991.0||
           !Root->TryGetNumberField(TEXT("uptimeSeconds"),Uptime)||!FMath::IsFinite(Uptime)||Uptime<0||
           !Root->TryGetNumberField(TEXT("economySeconds"),Clock)||!FMath::IsFinite(Clock)||Clock<0||!Root->TryGetBoolField(TEXT("checkpointReady"),Checkpoint))
        {Self->RetryHeartbeat(TEXT("Economy heartbeat unavailable. Retrying automatically; pending trades remain in the player outbox."));return;}
        FEconomyServiceStatus Next;Next.bConnected=true;Next.bCheckpointReady=Checkpoint;Next.Revision=int64(Revision);Next.EconomySeconds=Clock;Next.UptimeSeconds=Uptime;
        Next.PingMs=RoundTrip*1000;Next.LastUpdateUtc=FDateTime::UtcNow();
        if(!Count(Root,TEXT("inventories"),Next.Inventories)||!Count(Root,TEXT("activeJobs"),Next.Jobs)||!Count(Root,TEXT("deliveredFreight"),Next.Freight))
        {Self->RetryHeartbeat(TEXT("The economy heartbeat contains invalid counters. Retrying automatically."));return;}
        Root->TryGetStringField(TEXT("worldId"),Next.WorldId);Root->TryGetBoolField(TEXT("npcAuthorityActive"),Next.bNpcAuthorityActive);
        Count(Root,TEXT("processId"),Next.ProcessId);
        if(Next.WorldId!=Self->Cached.WorldId || Next.ProcessId!=Self->Cached.ProcessId || Next.UptimeSeconds<Self->Cached.UptimeSeconds)
        {
            CampaignFleetTransit::ResetGateCatalog();
            Self->ProjectionDocument.Reset();
            Self->ProjectedRevision=-1;
            Self->bProjectionReady=false;
        }
        Next.bNpcAuthorityActive&=!Next.WorldId.IsEmpty();
        if (Next.WorldId != Self->Cached.WorldId) Self->ServerClock = {};
        if (Next.bNpcAuthorityActive && Checkpoint)
        {
            double Precise=0.;
            if (Root->TryGetNumberField(TEXT("serverUtcPrecise"),Precise) && Precise>=NowUtc && Precise<NowUtc+1.)
                NowUtc=Precise;
            Self->ServerClock.Feed(NowUtc, FPlatformTime::Seconds(), RoundTrip);
        }
        if(Self->Cached.bConnected&&Self->Cached.WorldId==Next.WorldId)
            Next.Error=Self->Cached.Error;
        if(!Checkpoint)Next.Error=TEXT("Economy persistence is unavailable. Mutating requests are suspended.");
        else if(!Self->Cached.bCheckpointReady)Next.Error.Reset();
        Self->HeartbeatFailures=0;Self->NextHeartbeatAt=0;
        Self->Cached=MoveTemp(Next);
#if WITH_DEV_AUTOMATION_TESTS
        if (!FParse::Param(FCommandLine::Get(),TEXT("SSWLiveGateAudit")))
#endif
        {
            Self->OnStatusChanged.Broadcast();Self->SynchronizeNpc();Self->RecoverPendingTrades();Self->RecoverIndustry();
            Self->RecoverFleetRepairDebits();
            if (auto* Traffic=Self->GetGameInstance()->GetSubsystem<UGalaxyTrafficSubsystem>())
                Traffic->ReconcileServiceRepairHaul();
        }
        const TSharedPtr<FJsonObject>* Universe = nullptr;
        FString Version;
        // Dedicated Freeverse workers only. Never write Freeverse ore into
        // a local pilot save, training session or isolated campaign.
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(),TEXT("SSWFreeverseWorker")) &&
            Self->Address.bLoopback && Self->Cached.bNpcAuthorityActive &&
            Root->TryGetObjectField(TEXT("universe"),Universe) && (*Universe)->TryGetStringField(TEXT("catalogVersion"),Version))
        {
            auto* SimPtr=Sim::GetSim();
            auto* Region=SimPtr?SimPtr->GetActiveRegion():nullptr;
            if (Region && Region->GetSystem() && Region->GetRoids().size()>0 && !Region->GetTrainingAsteroidField().IsSet())
            {
                const FString SystemName=UTF8_TO_TCHAR(Region->GetSystem()->GetName());
                const FString RegionName=UTF8_TO_TCHAR(Region->GetName());
                const FString Url=Self->Address.Url+TEXT("/v1/universe/systems/")+FGenericPlatformHttp::UrlEncode(SystemName);
                FString Key;
                if (!Self->Requests.ContainsByPredicate([&](const FHttpRequestPtr& R){return R && R->GetURL()==Url;}) &&
                    FFileHelper::LoadFileToString(Key,*(SSWEconomyAuthority::StateDirectory()/TEXT("authority.key"))) &&
                    Key.TrimStartAndEnd().Len()==64)
                {
                    const FString World=Self->Cached.WorldId;
                    auto Read=FHttpModule::Get().CreateRequest();
                    Read->SetURL(Url);
                    Read->SetVerb(TEXT("GET"));
                    Read->SetHeader(TEXT("Authorization"),TEXT("Bearer ")+Key.TrimStartAndEnd());
                    Read->SetTimeout(10.f);
                    Read->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
                    Read->OnProcessRequestComplete().BindLambda([Weak,Version,World,RegionName,SystemName](FHttpRequestPtr Req,FHttpResponsePtr Reply,bool Ok)
                    {
                        auto* Service=Weak.Get();
                        if (!Service) return;
                        Service->Requests.Remove(Req);
                        if (!Ok || !Reply || Reply->GetResponseCode()!=200 || Service->Cached.WorldId!=World) return;
                        auto* CurrentSim=Sim::GetSim();
                        auto* Current=CurrentSim?CurrentSim->GetActiveRegion():nullptr;
                        if (!Current || !Current->GetSystem() || Current->GetTrainingAsteroidField().IsSet() ||
                            RegionName!=UTF8_TO_TCHAR(Current->GetName()) || SystemName!=UTF8_TO_TCHAR(Current->GetSystem()->GetName())) return;
                        if (const auto Frame=Decode(Reply,4*1024*1024); Frame && RegionalBelt::Apply(*Current,*Frame,World,Version))
                            if (auto* Worker=Service->GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>())
                                Worker->UpdateMiningSurvey(*Frame);
                    });
                    Self->Requests.Add(Read);
                    if (!Read->ProcessRequest()) Self->Requests.Remove(Read);
                }
            }
        }
        if (Self->Address.bLoopback && Self->Cached.bNpcAuthorityActive &&
            Root->TryGetObjectField(TEXT("universe"), Universe) && (*Universe)->HasField(TEXT("gateCount")) &&
            (*Universe)->TryGetStringField(TEXT("catalogVersion"), Version) && !Version.IsEmpty() &&
            !CampaignFleetTransit::HasGateVersion(Version))
        {
            const FString Url = Self->Address.Url+TEXT("/v1/universe");
            if (!Self->Requests.ContainsByPredicate([&](const FHttpRequestPtr& R){return R && R->GetURL()==Url;}))
            {
                auto Gates = FHttpModule::Get().CreateRequest();
                FString Key;
                const auto KeyPath = FPaths::Combine(SSWEconomyAuthority::StateDirectory(),TEXT("authority.key"));
                if (!FFileHelper::LoadFileToString(Key,*KeyPath)) return;
                Key.TrimStartAndEndInline();
                if (Key.Len()!=64) return;
                for (TCHAR C : Key) if (!FChar::IsHexDigit(C)) return;
                Gates->SetHeader(TEXT("Authorization"),TEXT("Bearer ")+Key);
                Gates->SetURL(Url);
                Gates->SetVerb(TEXT("GET"));
                Gates->SetTimeout(15.f);
                Gates->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
                const FString WorldId = Self->Cached.WorldId;
                Gates->OnProcessRequestComplete().BindLambda([Weak,Version,WorldId](FHttpRequestPtr Req,FHttpResponsePtr Reply,bool Ok)
                {
                    auto* Service = Weak.Get();
                    if (!Service || Service->bStopping) return;
                    Service->Requests.Remove(Req);
                    if (Ok && Reply && Reply->GetResponseCode()==200 && Reply->GetContent().Num()<1024*1024 &&
                        WorldId==Service->Cached.WorldId)
                        CampaignFleetTransit::ReadGateCatalog(Reply->GetContentAsString(),Version);
                });
                Self->Requests.Add(Gates);
                if (!Gates->ProcessRequest()) Self->Requests.Remove(Gates);
            }
        }
    });
    if(!Request->ProcessRequest()){Requests.Remove(Request);bPolling=false;RetryHeartbeat(TEXT("The economy heartbeat could not start. Retrying automatically."));}
}
FString UEconomyServiceSubsystem::Summary()const
{
    if(!Address.bValid)return TEXT("CONFIGURATION ERROR\n")+Address.Error;
    FString Label=!Cached.bConnected?TEXT("DISCONNECTED"):!Cached.bCheckpointReady?TEXT("CHECKPOINT BLOCKED"):Cached.bNpcAuthorityActive?TEXT("ONLINE"):TEXT("CONNECTED - AWAITING NPC HANDOFF");
    if(!bExternalRequired&&Cached.bConnected)Label=TEXT("AVAILABLE - GAME STILL USES LOCAL ECONOMY");
    const FString Ping=Cached.PingMs>=0?FString::Printf(TEXT("%.0f MS"),Cached.PingMs):TEXT("--");
    return FString::Printf(TEXT("%s\n%s\nPING %s  |  REVISION %lld  |  JOBS %d  |  DELIVERIES %d\nLAST UPDATE %s\n%s"),*Label,*Address.Url,*Ping,Cached.Revision,Cached.Jobs,Cached.Freight,
        Cached.LastUpdateUtc.GetTicks()>0?*Cached.LastUpdateUtc.ToString(TEXT("%H:%M:%S GMT")):TEXT("--"),*Cached.Error);
}
bool UEconomyServiceSubsystem::Command(TSharedRef<FJsonObject> Body,FReply Completed,FString& Reason)
{
    if(bStopping||!Address.bValid||!Cached.bConnected||!Cached.bCheckpointReady){Reason=TEXT("The economy service is unavailable. No local fallback or exchange was performed.");return false;}
    if(!Address.bLoopback){Reason=TEXT("Remote economy authorization has not been configured.");return false;}
    FString Action;Body->TryGetStringField(TEXT("action"),Action);
    if(!bExternalRequired||(Action!=TEXT("bootstrap_npc")&&Action!=TEXT("npc_projection")&&!IsReady())){Reason=TEXT("The live NPC economy handoff is not active. Nothing exchanged.");return false;}
    FString Key;const auto KeyPath=FPaths::Combine(SSWEconomyAuthority::StateDirectory(),TEXT("authority.key"));
    if(!FFileHelper::LoadFileToString(Key,*KeyPath)){Reason=TEXT("Local economy authorization is unavailable.");return false;}Key.TrimStartAndEndInline();
    if(Key.Len()!=64){Reason=TEXT("Invalid local economy authorization.");return false;}for(TCHAR C:Key)if(!FChar::IsHexDigit(C)){Reason=TEXT("Invalid local economy authorization.");return false;}
    FString Payload;if(!FJsonSerializer::Serialize(Body,TJsonWriterFactory<>::Create(&Payload))){Reason=TEXT("The economy request could not be encoded.");return false;}
    const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);auto Request=FHttpModule::Get().CreateRequest();Request->SetURL(Address.Url+TEXT("/v1/commands"));Request->SetVerb(TEXT("POST"));
    if (Action==TEXT("mine_to_hold") || Action==TEXT("mining_hold"))
    {
        FString Regional;
        if (!IsRunningDedicatedServer() || !FParse::Param(FCommandLine::Get(),TEXT("SSWFreeverseWorker")) ||
            !FFileHelper::LoadFileToString(Regional,*(SSWEconomyAuthority::StateDirectory()/TEXT("regional.key"))) ||
            Regional.TrimStartAndEnd().Len()!=64)
        { Reason=TEXT("Regional inventory authority unavailable.");return false; }
        Request->SetHeader(TEXT("X-SSW-Regional"),Regional.TrimStartAndEnd());
    }
    const bool bProjection=Action==TEXT("npc_projection");
    // A command can wait behind a durable world save. Match the link's
    // response window without retrying a transaction or delaying heartbeats.
    constexpr float CommandWindow = 75.f;
    const float Deadline = bProjection ? FMath::Max(CommandWindow,65.f+5.f*ProjectionFailures) : CommandWindow;
    Request->SetActivityTimeout(Deadline);
    Request->SetTimeout(Deadline + 5.f);
    Request->SetHeader(TEXT("Authorization"),TEXT("Bearer ")+Key);Request->SetHeader(TEXT("Content-Type"),TEXT("application/json"));Request->SetContentAsString(Payload);Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);Requests.Add(Request);
    Request->OnProcessRequestComplete().BindLambda([Weak,bProjection,Reply=MoveTemp(Completed)](FHttpRequestPtr Finished,FHttpResponsePtr Response,bool Success)mutable{
        auto* Self=Weak.Get();if(!Self||Self->bStopping)return;Self->Requests.Remove(Finished);
        const bool HttpOk=Success&&Response&&Response->GetResponseCode()==200;
        auto Complete=[Weak,bProjection,Success,HttpOk,Reply=MoveTemp(Reply)](TSharedPtr<FJsonObject> Root) mutable {
        auto* Owner=Weak.Get();if(!Owner||Owner->bStopping)return;
        bool Accepted=false;
        const bool Good=HttpOk&&Root&&Root->TryGetBoolField(TEXT("ok"),Accepted)&&Accepted;
        FString Error;if(!Good){if(Root)Root->TryGetStringField(TEXT("error"),Error);if(Error.IsEmpty())Error=TEXT("Economy response unavailable; reconcile the receipt before retrying an exchange.");}
        if(!Success&&!bProjection)Owner->Disconnected(Error);if(Reply)Reply(Good,MoveTemp(Root),Error);
        };
        if(bProjection && HttpOk)
        {
            UE_LOG(LogTemp,Display,TEXT("[Economy] Decoding %d bytes of NPC data"),Response->GetContent().Num());
            AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,[Response,Complete=MoveTemp(Complete)]() mutable {
                const double DecodeStart=FPlatformTime::Seconds();
                auto Document=Decode(Response,MaxNpcReplyBytes);
                UE_LOG(LogTemp,Display,TEXT("[Economy] NPC JSON decoded=%d elapsed=%.3fs"),Document.IsValid()?1:0,FPlatformTime::Seconds()-DecodeStart);
                AsyncTask(ENamedThreads::GameThread,[Document=MoveTemp(Document),Complete=MoveTemp(Complete)]() mutable {
                    Complete(MoveTemp(Document));
                });
            });
            return;
        }
        Complete(Decode(Response));
    });
    if(!Request->ProcessRequest()){Requests.Remove(Request);Reason=TEXT("The economy request could not start.");return false;}return true;
}
