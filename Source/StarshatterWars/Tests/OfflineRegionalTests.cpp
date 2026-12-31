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
#include "Asteroid.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "SimRegion.h"
#include "RegionalBelt.h"
#include "SharedPrediction.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOfflineRegionalTest,"Starshatter.Integration.OfflineRegional",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOfflineRegionalTest::RunTest(const FString&)
{
    FString Dir,Key,Regional;
    if (!FParse::Value(FCommandLine::Get(),TEXT("SSWOfflineRoster="),Dir)) return true;
    const auto Endpoint=FEconomyServiceEndpoint::Load(Dir/TEXT("services.json"));
    if (!Endpoint.bValid || !Endpoint.bLoopback || Endpoint.bAutoStartLocal ||
        !Endpoint.Url.StartsWith(TEXT("http://127.0.0.1:")) ||
        !FFileHelper::LoadFileToString(Key,*(Dir/TEXT("authority.key"))) ||
        !FFileHelper::LoadFileToString(Regional,*(Dir/TEXT("regional.key")))) return false;
    using Obj=TSharedPtr<FJsonObject>;
    Obj Reply;
    auto Call=[&](FString Path,Obj Body=nullptr,int32 Expected=200)
    {
        auto Req=FHttpModule::Get().CreateRequest();
        Req->SetURL(Endpoint.Url+Path);
        Req->SetVerb(Body?TEXT("POST"):TEXT("GET"));
        Req->SetHeader(TEXT("Authorization"),TEXT("Bearer ")+Key.TrimStartAndEnd());
        if (Body)
        {
            FString Payload;
            if (!FJsonSerializer::Serialize(Body.ToSharedRef(),TJsonWriterFactory<>::Create(&Payload))) return false;
            Req->SetContentAsString(Payload);
            Req->SetHeader(TEXT("Content-Type"),TEXT("application/json"));
            Req->SetHeader(TEXT("X-SSW-Regional"),Regional.TrimStartAndEnd());
        }
        Req->SetTimeout(15.f);
        Req->ProcessRequestUntilComplete();
        const auto Response=Req->GetResponse();
        Reply.Reset();
        if (!TestEqual(*Path,Response?Response->GetResponseCode():0,Expected)) return false;
        return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()),Reply) && Reply.IsValid();
    };
    if (!Call(TEXT("/v1/universe"))) return false;
    const auto World=Reply->GetStringField(TEXT("worldId"));
    const auto Version=Reply->GetStringField(TEXT("catalogVersion"));
    const double Day=Reply->GetNumberField(TEXT("asteroidDay"));
    auto Command=[&](const TCHAR* Action)
    {
        auto Cmd=MakeShared<FJsonObject>();
        Cmd->SetStringField(TEXT("action"),Action);
        Cmd->SetStringField(TEXT("worldId"),World);
        Cmd->SetStringField(TEXT("id"),FGuid::NewGuid().ToString());
        return Cmd;
    };
    const FString Post=TEXT("/v1/commands");
    if (!Call(TEXT("/status"))) return false;
    const double Precise=Reply->GetNumberField(TEXT("serverUtcPrecise"));
    TestEqual(TEXT("Precise clock and epoch share a sample"),int64(Precise),int64(Reply->GetNumberField(TEXT("serverUtc"))));
    TestEqual(TEXT("UTC mapping"),int64(Precise)+6374505600LL,int64(Reply->GetObjectField(TEXT("universe"))->GetNumberField(TEXT("stardateSeconds")))-500000000LL);
    FString Peer;
    FParse::Value(FCommandLine::Get(),TEXT("SSWOfflinePeer="),Peer);
    const bool Standby=Peer==TEXT("standby");
    if (!Peer.IsEmpty())
    {
        if (!Standby && Peer!=TEXT("primary")) return false;
        const FString Other=Standby?TEXT("primary"):TEXT("standby");
        const auto Exchange=[&](FString Suffix,FString Mine,FString& Theirs)
        {
            auto Path=[&](const FString& Name){return Dir/(Name+Suffix);};
            if (!FFileHelper::SaveStringToFile(Mine,*Path(Peer))) return false;
            const double Until=FPlatformTime::Seconds()+60.;
            while (FPlatformTime::Seconds()<Until)
            {
                if (FPaths::FileExists(Path(Other)) && FFileHelper::LoadFileToString(Theirs,*Path(Other)) && !Theirs.IsEmpty()) return true;
                FPlatformProcess::Sleep(.05f);
            }
            return false;
        };
        FString Partner;
        if (!Exchange(TEXT(".ready"),World,Partner) || Partner!=World) return false;
        ssw::prediction::Clock Local;
        double Best=100.;
        for (int32 Sample=0; Sample<5; ++Sample)
        {
            const double Begin=FPlatformTime::Seconds();
            if (!Call(TEXT("/status"))) return false;
            const double End=FPlatformTime::Seconds();
            if (End-Begin<Best)
            {
                Best=End-Begin;
                Local={};
                if (!Local.Feed(Reply->GetNumberField(TEXT("serverUtcPrecise")),End,Best)) return false;
            }
        }
        // Both Windows processes sample the same monotonic performance counter.
        const double Offset=Local.Read(Local.Received)-Local.Received;
        if (!Exchange(TEXT(".offset"),FString::Printf(TEXT("%.9f"),Offset),Partner)) return false;
        const double Skew=FMath::Abs(Offset-FCString::Atod(*Partner));
        AddInfo(FString::Printf(TEXT("WSL %s offset difference %.3f ms"),*Peer,Skew*1000.));
        if (!TestTrue(TEXT("Two Unreal clocks within 25 ms"),Skew<.025)) return false;
        if (Standby)
        {
            const double Until=FPlatformTime::Seconds()+60.;
            while (!FPaths::FileExists(Dir/TEXT("orphan.ready")) && FPlatformTime::Seconds()<Until)
                FPlatformProcess::Sleep(.1f);
        }
    }
    auto View=Command(TEXT("fleet_view"));
    View->SetStringField(TEXT("region"),TEXT("Jarnell"));
    if (!Call(Post,View)) return false;
    Obj Group;
    for (auto& V:Reply->GetArrayField(TEXT("near")))
        if (V->AsObject()->GetStringField(TEXT("name"))==TEXT("Orison")) Group=V->AsObject();
    if (!Group || Group->GetObjectField(TEXT("hulls"))->Values.Num()!=(Standby?2:4)) return false;
    auto Order=[&](const TCHAR* Action)
    {
        auto Cmd=Command(Action);
        Cmd->SetStringField(TEXT("formationId"),Group->GetStringField(TEXT("id")));
        Cmd->SetNumberField(TEXT("version"),Group->GetNumberField(TEXT("version")));
        Cmd->SetStringField(TEXT("worker"),Standby?TEXT("ue-standby"):TEXT("ue-worker"));
        Cmd->SetStringField(TEXT("region"),TEXT("Jarnell"));
        return Cmd;
    };
    if (Standby)
    {
        const double Wait=Group->GetNumberField(TEXT("expires"))-Reply->GetNumberField(TEXT("at"));
        if (Wait<=0. || Wait>121.) return false;
        auto Early=Order(TEXT("handoff"));
        Early->SetBoolField(TEXT("recover"),true);
        if (!Call(Post,Early,400)) return false;
        FPlatformProcess::Sleep(float(Wait+.25));
    }
    for (auto Action:{TEXT("handoff"),TEXT("accept_handoff")})
    {
        auto Cmd=Order(Action);
        if (Standby && FCString::Strcmp(Action,TEXT("handoff"))==0) Cmd->SetBoolField(TEXT("recover"),true);
        if (!Call(Post,Cmd)) return false;
        Group=Reply->GetObjectField(TEXT("formation"));
    }
    if (!TestEqual(TEXT("Combat lease"),Group->GetStringField(TEXT("owner")),FString(TEXT("regional")))) return false;
    const auto Position=Group->GetArrayField(TEXT("positionM"));
    const Obj Hulls=Group->GetObjectField(TEXT("hulls"));
    if (!Standby)
    {
        int32 Index=0;
        for (auto& Pair:Hulls->Values)
        {
            if (++Index<=2)
            {
                auto Hull=Pair.Value->AsObject();
                Hull->SetNumberField(TEXT("damage"),1.);
                Hull->SetStringField(TEXT("status"),Index==1?TEXT("hulk"):TEXT("destroyed"));
                Hull->SetArrayField(TEXT("positionM"),Position);
            }
        }
        auto Damage=Order(TEXT("combat_checkpoint"));
        Damage->SetObjectField(TEXT("hulls"),Hulls);
        Damage->SetArrayField(TEXT("positionM"),Position);
        if (!Call(Post,Damage) || !Call(Post,Damage)) return false;
        Group=Reply->GetObjectField(TEXT("formation"));
        if (!TestEqual(TEXT("Two survivors after replay"),Group->GetObjectField(TEXT("hulls"))->Values.Num(),2)) return false;
        if (Peer==TEXT("primary"))
            return FFileHelper::SaveStringToFile(World,*(Dir/TEXT("orphan.ready")));
    }
    auto Back=Order(TEXT("return_fleet"));
    Back->SetArrayField(TEXT("positionM"),Position);
    Back->SetObjectField(TEXT("hulls"),Hulls);
    if (Standby) Back->SetStringField(TEXT("worker"),TEXT("ue-worker"));
    if (!Call(Post,Back,400)) return false;
    if (Standby) Back=Order(TEXT("return_fleet"));
    Back->SetArrayField(TEXT("positionM"),Position);
    Back->SetObjectField(TEXT("hulls"),Group->GetObjectField(TEXT("hulls")));
    if (!Call(Post,Back) || !Call(Post,View)) return false;
    TestEqual(TEXT("Single detached wreck"),Reply->GetArrayField(TEXT("hulks")).Num(),1);
    int32 Copies=0;
    for (auto& V:Reply->GetArrayField(TEXT("near")))
    {
        auto Row=V->AsObject();
        if (Row->GetStringField(TEXT("id"))!=Group->GetStringField(TEXT("id"))) continue;
        ++Copies;
        TestEqual(TEXT("Lease released"),Row->GetStringField(TEXT("owner")),FString(TEXT("universe")));
        TestEqual(TEXT("No resurrected ships"),Row->GetObjectField(TEXT("hulls"))->Values.Num(),2);
    }
    TestEqual(TEXT("One Orison formation"),Copies,1);
    auto Mine=Command(TEXT("extract_asteroid"));
    Mine->SetStringField(TEXT("fieldId"),TEXT("belt-001"));
    Mine->SetStringField(TEXT("catalogVersion"),Version);
    Mine->SetNumberField(TEXT("asteroidDay"),Day);
    Mine->SetNumberField(TEXT("rock"),0);
    Mine->SetNumberField(TEXT("fraction"),.875);
    Mine->SetNumberField(TEXT("expectedRemaining"),1);
    Mine->SetStringField(TEXT("actor"),TEXT("offline-miner"));
    if (!Call(Post,Mine)) return false;
    auto Award=Command(TEXT("redeem_ore"));
    Award->SetStringField(TEXT("actor"),TEXT("offline-miner"));
    Award->SetStringField(TEXT("extractionId"),Reply->GetStringField(TEXT("id")));
    Award->SetStringField(TEXT("cargoReceipt"),TEXT("offline-hold"));
    Award->SetStringField(TEXT("mineral"),Reply->GetStringField(TEXT("mineral")));
    Award->SetNumberField(TEXT("acceptedMass"),Reply->GetNumberField(TEXT("rawMass")));
    if (!Call(Post,Award) || !Call(Post,Award) || !Call(TEXT("/v1/universe/systems/Jarnell"))) return false;
    Asteroid::Initialize();
    SimRegion Region(nullptr,"Jarnell Outer Belt",SimRegion::REAL_SPACE);
    auto* Rock=new Asteroid(0,FVector::ZeroVector,5.e7);
    Region.InsertObject(Rock);
    const double Radius=Rock->GetRadius();
    TestFalse(TEXT("Foreign timeline refused"),RegionalBelt::Apply(Region,*Reply,TEXT("other"),Version));
    if (!TestTrue(TEXT("Apply WSL belt"),RegionalBelt::Apply(Region,*Reply,World,Version))) return false;
    TestTrue(TEXT("Half radius"),Radius>0 && FMath::IsNearlyEqual(Rock->GetRadius(),Radius*.5,1.e-5));
    TestTrue(TEXT("Half mesh scale"),FMath::IsNearlyEqual(Rock->GetOreScale(),.5,1.e-6));
    ShipDesign Design;
    Design.CargoCapacity.Tonnes=2.;
    Ship Miner("WSL prospecting","MS-A", &Design,0,0,nullptr,false);
    auto Transfer=Command(TEXT("mine_to_hold"));
    Transfer->SetStringField(TEXT("fieldId"),TEXT("belt-001"));
    Transfer->SetStringField(TEXT("region"),TEXT("Jarnell Outer Belt"));
    Transfer->SetStringField(TEXT("system"),TEXT("Jarnell"));
    Transfer->SetStringField(TEXT("catalogVersion"),Version);
    Transfer->SetNumberField(TEXT("asteroidDay"),Day);
    Transfer->SetNumberField(TEXT("rock"),1);
    Transfer->SetStringField(TEXT("actor"),TEXT("Pilot/Test"));
    Transfer->SetStringField(TEXT("hold"),TEXT("Ship/automation"));
    Transfer->SetStringField(TEXT("mineral"),TEXT("Olivine"));
    Transfer->SetNumberField(TEXT("capacityTonnes"),2.);
    Transfer->SetNumberField(TEXT("surveyTonnes"),8.);
    Transfer->SetNumberField(TEXT("holdVersion"),0);
    Transfer->SetNumberField(TEXT("expectedRemaining"),1.);
    Transfer->SetNumberField(TEXT("tonnes"),1.25);
    if (!Call(Post,Transfer) || !Call(Post,Transfer)) return false;
    TestEqual(TEXT("First accepted load"),Miner.LoadMinedOre(TEXT("Olivine"),Reply->GetNumberField(TEXT("acceptedTonnes")),false),1.25);
    Transfer->SetNumberField(TEXT("expectedRemaining"),Reply->GetNumberField(TEXT("remaining")));
    Transfer->SetNumberField(TEXT("holdVersion"),1);
    Transfer->SetStringField(TEXT("id"),FGuid::NewGuid().ToString());
    if (!Call(Post,Transfer)) return false;
    TestEqual(TEXT("Ship capacity respected"),Miner.LoadMinedOre(TEXT("Olivine"),Reply->GetNumberField(TEXT("acceptedTonnes")),false),.75);
    auto Read=Command(TEXT("mining_hold"));
    Read->SetStringField(TEXT("actor"),TEXT("Pilot/Test"));
    Read->SetStringField(TEXT("hold"),TEXT("Ship/automation"));
    if (!Call(Post,Read)) return false;
    Ship Rebound("WSL reconnect","MS-B",&Design,0,0,nullptr,false);
    const auto Inventory=Reply->GetObjectField(TEXT("inventory"));
    auto Restore=[&]() { return RegionalBelt::RestoreHold(Rebound,*Inventory,TEXT("Ship/automation"),TEXT("Pilot/Test")); };
    TestFalse(TEXT("Foreign pilot refused"),RegionalBelt::RestoreHold(Rebound,*Inventory,TEXT("Ship/automation"),TEXT("Pilot/Other")));
    TestTrue(TEXT("Restore empty hull and replay"),Restore() && Restore());
    TestEqual(TEXT("Exactly one balance"),Rebound.GetMinedOreTonnes(),2.);
    Inventory->SetNumberField(TEXT("tonnes"),2.5);
    TestFalse(TEXT("No partial restore beyond capacity"),Restore());
    Inventory->SetNumberField(TEXT("tonnes"),1.125);
    TestTrue(TEXT("Reconcile excess ore"),Restore());
    TestEqual(TEXT("Fractional balance"),Rebound.GetMinedOreTonnes(),1.125);
    Inventory->SetNumberField(TEXT("tonnes"),2.);
    TestEqual(TEXT("Persistent tonnes match ship manifest"),Reply->GetObjectField(TEXT("inventory"))->GetNumberField(TEXT("tonnes")),Miner.GetMinedOreTonnes());
    return true;
}
#endif
