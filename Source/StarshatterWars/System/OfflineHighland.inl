// Development-only diagnostics for authored, AI-flown campaign sorties.
#include "StarshatterGameDataSubsystem.h"
#include "MissionElement.h"
#include "SimElement.h"
#include "SimEvent.h"
#include "Instruction.h"
namespace OfflineHighland
{
static bool Enabled()
{
    const auto* Args=FCommandLine::Get();
    FString Host;
    return FParse::Param(Args,TEXT("SSWOfflineHighland")) && FParse::Param(Args,TEXT("NullRHI")) &&
        FParse::Value(Args,TEXT("MULTIHOME="),Host) && Host==TEXT("127.0.0.1");
}
static bool Load(UGameInstance* GameInstance,Mission& Flight,const FString& Directory,FName Region)
{
    auto* Data=GameInstance->GetSubsystem<UStarshatterGameDataSubsystem>();
    FS_CampaignMission Row;
    if(!Data || !Data->ReadLooseMission(Directory/TEXT("highland.json"),Row) ||
        !Flight.LoadFromCampaignMissionData(Row) || !Flight.GetPlayer() ||
        FName(UTF8_TO_TCHAR(Flight.GetRegion()))!=Region)return false;
    Flight.GetPlayer()->SetPlayer(0);
    return true;
}
static void Report(Sim& Simulation,const FString& Directory)
{
    // The relay service code in Sim reads the pilot's actual proximity,
    // link state, hold timers and return fix. Never set objective status here.
    int32 Steps=0;
    if(Simulation.GetMission() && Simulation.GetMission()->GetIdentity()==2206)
    {
        auto* Flight=Simulation.FindElement("Avengers");
        auto* Node=Simulation.FindElement("Meridian Link");
        Ship* Pilot=Flight?Flight->GetShip(1):nullptr;
        Ship* Relay=Node?Node->GetShip(1):nullptr;
        if(Pilot && Relay && Pilot->GetRegion() && Pilot->GetRegion()==Relay->GetRegion() &&
           !Pilot->IsDead() && !Pilot->IsDying() && Flight->NumObjectives()==3)
        {
            static const FVector Origin=Pilot->GetLocation();
            Pilot->GetRegion()->SetPlayerShip(Pilot);
            while(Steps<3 && Flight->GetObjective(Steps)->GetStatus()==INSTRUCTION_STATUS::COMPLETE)++Steps;
            const FVector Offset=(Origin-Relay->GetLocation()).GetSafeNormal()*
                (Relay->GetRadius()+Pilot->GetRadius()+480.);
            const FVector Target=Steps<2?Relay->GetLocation()+Offset:Origin;
            const FVector Velocity=((Target-Pilot->GetLocation())*.4).GetClampedToMaxSize(100.);
            Pilot->SetVelocity(Velocity);
        }
    }
    static double Next=0;
    if(FPlatformTime::Seconds()<Next)return;
    Next=FPlatformTime::Seconds()+1;
    using Obj=TSharedPtr<FJsonObject>;
    auto Frame=MakeShared<FJsonObject>();
    Frame->SetNumberField(TEXT("time"),Game::GetGameTime());
    TArray<TSharedPtr<FJsonValue>> Ships;
    for(ListIter<SimElement> It=Simulation.GetElements();++It;)
    {
        for(int32 I=1;I<=It->GetNumShips();++I)
        {
            auto* Hull=It->GetShip(I);
            if(!Hull)continue;
            Obj Item=MakeShared<FJsonObject>();
            Item->SetStringField(TEXT("flight"),UTF8_TO_TCHAR(It->GetName().data()));
            Item->SetNumberField(TEXT("side"),Hull->GetIFF());
            Item->SetNumberField(TEXT("id"),Hull->GetObjID());
            Item->SetNumberField(TEXT("integrity"),Hull->GetIntegrity());
            Item->SetBoolField(TEXT("alive"),!Hull->IsDead() && !Hull->IsDying() && Hull->GetIntegrity()>0);
            Item->SetBoolField(TEXT("ai"),Hull->GetDirector()!=nullptr);
            Item->SetNumberField(TEXT("mode"),Hull->GetAIMode());
            Item->SetNumberField(TEXT("speed"),Hull->GetVelocity().Size());
            const FVector P=Hull->GetLocation();
            Item->SetNumberField(TEXT("x"),P.X);
            Item->SetNumberField(TEXT("y"),P.Y);
            Item->SetNumberField(TEXT("z"),P.Z);
            Ships.Add(MakeShared<FJsonValueObject>(Item));
        }
    }
    Frame->SetArrayField(TEXT("ships"),Ships);
    Frame->SetNumberField(TEXT("relaySteps"),Steps);
    int32 Shots=0,Hits=0,Missiles=0,EnemyLost=0;
    TArray<TSharedPtr<FJsonValue>> Losses;
    for(int32 I=0;I<ShipStats::NumStats();++I)if(auto* S=ShipStats::GetStats(I))
    {
        if(S->GetDeaths()>0)
        {
            Losses.Add(MakeShared<FJsonValueString>(UTF8_TO_TCHAR(S->GetName())));
            if(S->GetIFF()==2)EnemyLost+=S->GetDeaths();
        }
        Shots+=S->GetGunShots(); Hits+=S->GetGunHits(); Missiles+=S->GetMissileShots();
    }
    Frame->SetNumberField(TEXT("enemyLost"),EnemyLost);
    Frame->SetArrayField(TEXT("losses"),Losses);
    Frame->SetNumberField(TEXT("shots"),Shots);
    Frame->SetNumberField(TEXT("hits"),Hits);
    Frame->SetNumberField(TEXT("missiles"),Missiles);
    FString Text;
    const FString Tmp=Directory/TEXT("highland.pending");
    if(FJsonSerializer::Serialize(Frame,TJsonWriterFactory<>::Create(&Text)) &&
       FFileHelper::SaveStringToFile(Text,*Tmp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        IFileManager::Get().Move(*(Directory/TEXT("highland-state.json")),*Tmp,true,true);
}
}
