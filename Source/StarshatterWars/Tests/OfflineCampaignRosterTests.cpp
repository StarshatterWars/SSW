#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "EconomyServiceEndpoint.h"
#include "OOBJsonCatalog.h"
#include "StarshatterGameDataSubsystem.h"
#include "GameStructs.h"

// Opt in only on an isolated, disposable service. Never fall back to a player's config.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOfflineRosterTest,"Starshatter.Integration.OfflineCampaignRoster",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWOfflineRosterTest::RunTest(const FString&)
{
    FString Fixture;
    if (!FParse::Value(FCommandLine::Get(),TEXT("SSWOfflineRoster="),Fixture))
    {
        AddInfo(TEXT("No disposable campaign fixture requested"));
        return true;
    }
    const auto Endpoint=FEconomyServiceEndpoint::Load(Fixture/TEXT("services.json"));
    FString Key;
    if (!Endpoint.bValid || !Endpoint.bLoopback || Endpoint.bAutoStartLocal ||
        !Endpoint.Url.StartsWith(TEXT("http://127.0.0.1:")) ||
        !FFileHelper::LoadFileToString(Key,*(Fixture/TEXT("authority.key"))) || Key.TrimStartAndEnd().Len()!=64)
    {
        AddError(TEXT("Missing isolated loopback authority"));
        return false;
    }
    Key.TrimStartAndEndInline();
    const FString Pilot=TEXT("offline-roster");
    FString Session;
    auto Call=[&](const FString& Op,const FString& Data,TSharedPtr<FJsonObject>& Out)
    {
        auto Req=FHttpModule::Get().CreateRequest();
        Req->SetURL(Endpoint.Url+TEXT("/v2/campaigns/")+Op);
        Req->SetVerb(TEXT("POST"));
        Req->SetHeader(TEXT("Content-Type"),TEXT("application/json"));
        Req->SetHeader(TEXT("Authorization"),TEXT("Bearer ")+Key);
        Req->SetHeader(TEXT("X-SSW-Graduate"),Pilot);
        if (!Session.IsEmpty()) Req->SetHeader(TEXT("X-SSW-Session"),Session);
        Req->SetContentAsString(Data);
        Req->SetTimeout(15.f);
        Req->ProcessRequestUntilComplete();
        const auto Reply=Req->GetResponse();
        Out.Reset();
        if (!Reply || Reply->GetResponseCode()!=200 ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Reply->GetContentAsString()),Out) || !Out)
        {
            AddError(FString::Printf(TEXT("Loopback operation %s failed (%d)"),*Op,Reply?Reply->GetResponseCode():0));
            return false;
        }
        return true;
    };
    const FString Base=FPaths::ProjectContentDir()/TEXT("GameData/Campaigns");
    TMap<FName,FS_CombatGroup> Groups;
    FString Error;
    if (!OOBJsonCatalog::LoadDirectory(Groups,Base/TEXT("OOB"),Error)){AddError(Error);return false;}
    TMap<int32,const FS_CombatGroup*> Squadrons;
    TSet<FName> Names;
    for (const auto& Pair:Groups)
    {
        const auto& G=Pair.Value;
        if (!StaticEnum<ECOMBATGROUP_TYPE>()->GetNameStringByValue(int64(G.Type)).EndsWith(TEXT("_SQUADRON"))) continue;
        if (Squadrons.Contains(G.Id) || Names.Contains(FName(*G.Name))){AddError(G.DisplayName);return false;}
        Squadrons.Add(G.Id,&G);
        Names.Add(FName(*G.Name));
    }
    TestTrue(TEXT("Full squadron catalog loaded"),Squadrons.Num()>=199);
    int32 References=0,Sorties=0;
    for(int32 I=1;I<=5;++I)
    {
        FS_Campaign Campaign;
        if (!TestTrue(TEXT("Read campaign"),UStarshatterGameDataSubsystem::ReadCampaignJsonDirectory(
            Base/FString::Printf(TEXT("%02d"),I),Campaign))) return false;
        Session.Empty();
        TSharedPtr<FJsonObject> Reply;
        if (!Call(TEXT("create"),FString::Printf(TEXT("{\"pilotId\":\"%s\",\"campaignId\":\"%d\",\"mode\":\"coop\"}"),*Pilot,I),Reply))return false;
        const FString World=Reply->GetStringField(TEXT("worldId"));
        const FString Prefix=FString::Printf(TEXT("{\"worldId\":\"%s\""),*World);
        if (!Call(TEXT("join"),Prefix+TEXT(",\"pilotId\":\"offline-roster\"}"),Reply))return false;
        Session=Reply->GetStringField(TEXT("session"));
        int32 Step=0;
        for(const auto& Action:Campaign.Action)
        {
            for(bool Target:{false,true})
            {
                const int32 Number=Target?Action.TargetId:Action.AssetId;
                const FString Kind=Target?Action.TargetType:Action.AssetType;
                if(Number<=0 || !Kind.EndsWith(TEXT("_squadron"),ESearchCase::IgnoreCase))continue;
                const auto* Found=Squadrons.Find(Number);
                if(!Found || !Kind.Equals(StaticEnum<ECOMBATGROUP_TYPE>()->GetNameStringByValue(int64((*Found)->Type)),ESearchCase::IgnoreCase))
                {
                    AddError(FString::Printf(TEXT("Campaign %d action %d cannot resolve %s %d"),I,Action.Id,*Kind,Number));
                    return false;
                }
                ++References;
                if(Target || !Action.Type.Equals(TEXT("mission"),ESearchCase::IgnoreCase))continue;
                const auto& Group=**Found;
                const FString Attempt=Prefix+FString::Printf(TEXT(",\"missionId\":\"C%d-A%d\",\"attemptId\":\"try-%d\",\"expectedStep\":%d"),I,Action.Id,Step,Step);
                const FString Flight=Attempt+FString::Printf(TEXT(",\"aircraft\":[\"%d-%s-1\",\"%d-%s-2\"]}"),Number,*Group.Name,Number,*Group.Name);
                if(!Call(TEXT("sortie"),Flight,Reply))return false;
                const auto Locked=Reply->GetObjectField(TEXT("campaign"))->GetObjectField(TEXT("sortie"));
                if(!TestEqual(TEXT("Two test seats locked"),Locked->GetArrayField(TEXT("slots")).Num(),2))return false;
                if(!Call(TEXT("complete"),Attempt+TEXT("}"),Reply))return false;
                ++Step;
                ++Sorties;
            }
        }
        if(!Call(TEXT("state"),Prefix+TEXT("}"),Reply))return false;
        TestEqual(TEXT("Completed campaign steps"),Reply->GetObjectField(TEXT("campaign"))->GetArrayField(TEXT("missions")).Num(),Step);
        AddInfo(FString::Printf(TEXT("WSL campaign %d loaded %d actions, %d squadron test sorties"),I,Campaign.Action.Num(),Step));
    }
    AddInfo(FString::Printf(TEXT("WSL roster %d groups, %d squadrons, %d action references, %d sorties"),Groups.Num(),Squadrons.Num(),References,Sorties));
    return TestTrue(TEXT("Exercised live mission references"),References>0 && Sorties>0);
}
#endif
