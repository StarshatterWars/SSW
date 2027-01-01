// Game-thread adapter for the local Linux match supervisor. Only the supervisor
// has lease authority. Sim objects never cross the IPC boundary.
#include "Weapon.h"
#include "WeaponGroup.h"
#include "Power.h"
#include "SimRegion.h"

struct FRegionalFleet
{
    using Json = TSharedPtr<FJsonObject>;
    struct Entry
    {
        uint32 Object;
        double Full;
        FVector Last;
        bool Lost=false;
    };
    TMap<FString,Entry> Ships;
    FString Session;
    double NextRead=0, Deadline=0;
    bool Finished=false;

    static FVector Vector(const Json& Row,const TCHAR* Field)
    {
        const auto& A=Row->GetArrayField(Field);
        return FVector(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber());
    }
    static void Store(const Json& Row,const FVector& V)
    {
        TArray<TSharedPtr<FJsonValue>> Values;
        for(int I=0;I<3;++I) Values.Add(MakeShared<FJsonValueNumber>(V[I]));
        Row->SetArrayField(TEXT("positionM"),Values);
    }
    static void Ammunition(Ship& Vessel,Json Ammo,bool Restore)
    {
        for(ListIter<WeaponGroup> Groups=Vessel.GetWeapons();++Groups;)
            for(ListIter<Weapon> Weapons=Groups->GetWeapons();++Weapons;)
            {
                if (!Weapons->Design() || Weapons->Ammo()<0) continue;
                const FString Key=FString::Printf(TEXT("mount-%d"),Weapons->GetIndex());
                double Count=0;
                if (!Restore) Ammo->SetNumberField(Key,Weapons->Ammo());
                else if (Ammo->TryGetNumberField(Key,Count)) Weapons->SetAmmo(int(Count));
            }
    }
    void Retired(const Ship& Vessel)
    {
        for(auto& Pair:Ships)
            if (Pair.Value.Object==Vessel.GetObjID())
            {
                Pair.Value.Last=Vessel.GetLocation();
                Pair.Value.Lost=Vessel.IsDead() || Vessel.IsDying() || Vessel.GetIntegrity()<=0;
            }
    }
    bool Sync(const FString& Dir,const FString& Instance,const FString& Region,
              TFunctionRef<bool(FName,FName)> Ensure,bool Empty)
    {
        const double Now=FPlatformTime::Seconds();
        if(Finished || Now<NextRead) return true;
        NextRead=Now+1;
        if(Deadline && Now>=Deadline) return false;
        FString Text;
        if(!FFileHelper::LoadFileToString(Text,*(Dir/TEXT("deployment.json")))) return true;
        Json Order;
        if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Order) || !Order ||
           Order->GetStringField(TEXT("instance"))!=Instance) return true;
        const FString Id=Order->GetStringField(TEXT("session"));
        if(!Session.IsEmpty() && Session!=Id) return false;
        const double Left=Order->GetNumberField(TEXT("until"))-FDateTime::UtcNow().ToUnixTimestamp();
        if(Left<2) return false;
        Deadline=Now+Left;
        const bool Close=Order->GetBoolField(TEXT("close")) && Empty;
        auto& Formations=Order->GetArrayField(TEXT("formations"));
        for(const auto& Item:Formations)
        {
            const Json Group=Item->AsObject();
            if(Group->GetStringField(TEXT("region"))!=Region || Group->GetStringField(TEXT("worker"))!=Instance ||
               Group->GetStringField(TEXT("owner"))!=TEXT("regional")) return false;
            const FName System(*Group->GetStringField(TEXT("system")));
            if(!Ensure(System,FName(*Region))) return false;
            auto* Simulation=Sim::GetSim();
            if(!Simulation) return false;
            const FVector Center=Vector(Group,TEXT("positionM"));
            const auto Hulls=Group->GetObjectField(TEXT("hulls"));
            for(const auto& Pair:Hulls->Values)
            {
                const Json Row=Pair.Value->AsObject();
                Entry* Record=Ships.Find(FString(*Pair.Key));
                if(!Record)
                {
                    auto* Design=ShipDesignRegistry::FindLegacy(Row->GetStringField(TEXT("design")));
                    if(!Design) return false;
                    const FString Name=Row->GetStringField(TEXT("name"));
                    const FString Registry=Row->GetStringField(TEXT("registry"));
                    const FVector Pos=Center+Vector(Row,TEXT("offsetM"));
                    Ship* Vessel=Simulation->CreateShip(TCHAR_TO_UTF8(*Name),TCHAR_TO_UTF8(*Registry),
                        Design,TCHAR_TO_UTF8(*Region),Pos,int(Group->GetNumberField(TEXT("side"))),0,nullptr);
                    if(!Vessel || Vessel->GetIntegrity()<=0) return false;
                    Record=&Ships.Add(FString(*Pair.Key),Entry{uint32(Vessel->GetObjID()),double(Vessel->GetIntegrity()),Pos});
                    Vessel->SetIntegrity(float(Record->Full*(1.-Row->GetNumberField(TEXT("damage")))));
                    if(auto* Source=Vessel->GetPrimaryFuelSource()) Source->SetCapacity(100.*Row->GetNumberField(TEXT("fuel")));
                    Ammunition(*Vessel,Row->GetObjectField(TEXT("ammo")),true);
                    Vessel->SetFlightPhase(EOPSMode::ACTIVE);
                    UE_LOG(LogTemp,Display,TEXT("[RegionalFleet] Restored %s integrity=%.3f"),*Pair.Key,double(Vessel->GetIntegrity()));
                }
                Ship* Live=Simulation->FindShipByObjID(Record->Object);
                // Never report a transfer or an unload as a confirmed loss.
                if(!Live && !Record->Lost) return false;
                if(Live && !Record->Lost)
                {
                    Record->Last=Live->GetLocation();
                    Record->Lost=Live->IsDead() || Live->IsDying() || Live->GetIntegrity()<=0;
                    Row->SetNumberField(TEXT("damage"),FMath::Clamp(1.-Live->GetIntegrity()/Record->Full,0.,.999999999));
                    if(auto* Source=Live->GetPrimaryFuelSource())
                        Row->SetNumberField(TEXT("fuel"),FMath::Clamp(Source->GetCapacity()/100.,0.,1.));
                    Ammunition(*Live,Row->GetObjectField(TEXT("ammo")),false);
                    if(!Group->GetBoolField(TEXT("fixed")) && Row->GetNumberField(TEXT("slot"))==0)
                        Store(Group,Record->Last-Vector(Row,TEXT("offsetM")));
                }
                if(Record->Lost)
                {
                    Row->SetNumberField(TEXT("damage"),1.);
                    Row->SetStringField(TEXT("status"),TEXT("destroyed"));
                    Store(Row,Record->Last);
                }
            }
        }
        Session=Id;
        Order->SetBoolField(TEXT("close"),Close);
        FString Reply;
        if(!FJsonSerializer::Serialize(Order.ToSharedRef(),TJsonWriterFactory<>::Create(&Reply))) return false;
        const FString Pending=Dir/TEXT("combat.pending");
        if(!FFileHelper::SaveStringToFile(Reply,*Pending,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
           !IFileManager::Get().Move(*(Dir/TEXT("combat.json")),*Pending,true,true)) return false;
        Finished=Close;
        return true;
    }
};
