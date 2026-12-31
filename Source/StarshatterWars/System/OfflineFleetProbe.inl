// Development-only packaged integration fixture. Synchronous requests are restricted
// to the disposable test service; no network RPC can trigger or select these hits.
#include "EconomyServiceEndpoint.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

namespace SSWOfflineFleet
{
static bool Exercise(const FString& Dir, const FString& Worker, SimRegion* Region)
{
    using Json = TSharedPtr<FJsonObject>;
    const auto Endpoint=FEconomyServiceEndpoint::Load(Dir/TEXT("services.json"));
    FString Key,Regional,ExpectedWorld;
    if (!Region || !Endpoint.bValid || !Endpoint.bLoopback || Endpoint.bAutoStartLocal ||
        !Endpoint.Url.StartsWith(TEXT("http://127.0.0.1:")) ||
        !FFileHelper::LoadFileToString(Key,*(Dir/TEXT("authority.key"))) ||
        !FFileHelper::LoadFileToString(Regional,*(Dir/TEXT("regional.key"))) ||
        !FFileHelper::LoadFileToString(ExpectedWorld,*(Dir/TEXT("fixture.world")))) return false;
    Json Reply;
    auto Call=[&](Json Body)
    {
        auto Req=FHttpModule::Get().CreateRequest();
        Req->SetURL(Endpoint.Url+(Body?TEXT("/v1/commands"):TEXT("/v1/universe")));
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
        if (!Response || Response->GetResponseCode()!=200)
        {
            UE_LOG(LogTemp,Error,TEXT("[FleetProbe] %s HTTP %d"),Body?*Body->GetStringField(TEXT("action")):TEXT("world"),Response?Response->GetResponseCode():0);
            return false;
        }
        return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()),Reply) && Reply.IsValid();
    };
    if (!Call(nullptr) || Reply->GetStringField(TEXT("worldId"))!=ExpectedWorld) return false;
    Json Group;
    auto Order=[&](const TCHAR* Action)
    {
        auto Cmd=MakeShared<FJsonObject>();
        Cmd->SetStringField(TEXT("action"),Action);
        Cmd->SetStringField(TEXT("worldId"),ExpectedWorld);
        Cmd->SetStringField(TEXT("id"),FGuid::NewGuid().ToString());
        Cmd->SetStringField(TEXT("region"),TEXT("Jarnell"));
        if (Group)
        {
            Cmd->SetStringField(TEXT("formationId"),Group->GetStringField(TEXT("id")));
            Cmd->SetNumberField(TEXT("version"),Group->GetNumberField(TEXT("version")));
            Cmd->SetStringField(TEXT("worker"),Worker);
        }
        return Cmd;
    };
    if (!Call(Order(TEXT("fleet_view")))) return false;
    for (auto& Value:Reply->GetArrayField(TEXT("near")))
        if (Value->AsObject()->GetStringField(TEXT("name"))==TEXT("Orison")) Group=Value->AsObject();
    const bool Recover=Worker==TEXT("standby");
    if (!Group || Group->GetObjectField(TEXT("hulls"))->Values.Num()!=(Recover?2:4)) return false;
    for (auto Action:{TEXT("handoff"),TEXT("accept_handoff")})
    {
        auto Cmd=Order(Action);
        if (Recover && FCString::Strcmp(Action,TEXT("handoff"))==0) Cmd->SetBoolField(TEXT("recover"),true);
        if (!Call(Cmd)) return false;
        Group=Reply->GetObjectField(TEXT("formation"));
        UE_LOG(LogTemp,Display,TEXT("[FleetProbe] %s %s version=%.0f"),*Worker,Action,Group->GetNumberField(TEXT("version")));
    }
    if (Group->GetStringField(TEXT("worker"))!=Worker || Group->GetStringField(TEXT("owner"))!=TEXT("regional")) return false;
    auto* Simulation=Sim::GetSim();
    const Json Hulls=Group->GetObjectField(TEXT("hulls"));
    const auto Position=Group->GetArrayField(TEXT("positionM"));
    for (auto& Entry:Hulls->Values)
    {
        auto Row=Entry.Value->AsObject();
        const FString Name=Row->GetStringField(TEXT("name"));
        auto* Design=ShipDesignRegistry::FindLegacy(Row->GetStringField(TEXT("design")));
        if (!Design) { UE_LOG(LogTemp,Error,TEXT("[FleetProbe] Unknown design %s"),*Name); return false; }
        const auto& Delta=Row->GetArrayField(TEXT("offsetM"));
        FVector Local(0.,0.,30000.);
        for (int32 Axis=0;Axis<3;++Axis) Local[Axis]+=Delta[Axis]->AsNumber();
        auto* Vessel=Simulation->CreateShip(TCHAR_TO_UTF8(*Name),"",Design,Region->GetName(),Local,1,0,nullptr);
        if (!Vessel || Vessel->GetIntegrity()<=0.) return false;
        const double Full=Vessel->GetIntegrity();
        const double Damage=Row->GetNumberField(TEXT("damage"));
        Vessel->SetIntegrity(float(Full*(1.-Damage)));
        const double Before=Vessel->GetIntegrity();
        // Two direct hull losses and one damaged survivor. The replacement
        // applies another hit to the same survivor before returning the fleet.
        const bool Fatal=Name==TEXT("Northwake") || Name==TEXT("Shearwater");
        if (Fatal || Name==TEXT("Halberd"))
        {
            // Match CombatDebugDamage for deterministic post-shield structural damage.
            Vessel->Physical::InflictDamage(Full*(Fatal?2.:.12),0);
            if (!Fatal && !Recover)
            {
                auto Ammo=MakeShared<FJsonObject>();
                Ammo->SetNumberField(TEXT("Mk7"),9);
                Row->SetObjectField(TEXT("ammo"),Ammo);
                Row->SetNumberField(TEXT("fuel"),.41);
            }
            if (Vessel->GetIntegrity()>=Before || Fatal!=(Vessel->GetIntegrity()<=0.)) return false;
            Row->SetNumberField(TEXT("damage"),FMath::Clamp(1.-Vessel->GetIntegrity()/Full,0.,1.));
            if (Fatal)
            {
                Row->SetStringField(TEXT("status"),Name==TEXT("Northwake")?TEXT("hulk"):TEXT("destroyed"));
                auto Site=Position;
                for (int32 Axis=0;Axis<3;++Axis)
                    Site[Axis]=MakeShared<FJsonValueNumber>(Position[Axis]->AsNumber()+Delta[Axis]->AsNumber());
                Row->SetArrayField(TEXT("positionM"),Site);
            }
        }
        UE_LOG(LogTemp,Display,TEXT("[FleetProbe] %s %s hull=%s integrity=%.3f->%.3f"),*Worker,*Name,*Entry.Key,Before,double(Vessel->GetIntegrity()));
    }
    auto Save=Order(Recover?TEXT("return_fleet"):TEXT("combat_checkpoint"));
    Save->SetObjectField(TEXT("hulls"),Hulls);
    Save->SetArrayField(TEXT("positionM"),Position);
    if (!Call(Save) || !Call(Save)) return false;
    const auto Result=Reply->GetObjectField(TEXT("formation"));
    return Result->GetObjectField(TEXT("hulls"))->Values.Num()==2 &&
        Result->GetStringField(TEXT("owner"))==(Recover?TEXT("universe"):TEXT("regional"));
}
}
