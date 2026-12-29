#pragma once
#include "AgentAI.h"
#include "SimEvent.h"
#include "DynamicMissionAI.h"
#include "TransactionAI.h"
#include "EconomyRuntime.h"
#include "Game.h"
#include "StarSystem.h"

// Standalone editor exercise. Keep the journal and wallet separate from the career.
namespace LastMileQA
{
inline bool Enabled()
{
    FString User;
    return FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_LAST_MILE_QA"))==TEXT("1") &&
        FParse::Param(FCommandLine::Get(),TEXT("SSWRelayReview")) &&
        FParse::Value(FCommandLine::Get(),TEXT("UserDir="),User) && User.EndsWith(TEXT("IsolatedUser"));
}

struct FRun
{
    FS_PlayerGameInfo Info;
    AgentAI Journal;
    FName Key=TEXT("LastMileQA");
    int32 Id=0, Frames=0, EndFrames=0;
    int64 Last=0, Reward=0;
    FVector End=FVector::ZeroVector;
    bool Escorting=false;
    int32 ResultFrame=0;
    bool Start(Sim& World,Ship& Pilot)
    {
        FDynamicAgentContext Desk;
        Desk.Empire=EEMPIRE_NAME::Terellian;
        Desk.System=TEXT("Solus");
        Desk.Region=UTF8_TO_TCHAR(Pilot.GetRegion()->GetName());
        Desk.Station=TEXT("Fleet command");
        Desk.Pools={FName(TEXT("AllianceWatch2"))};
        Info.Empire=int32(Desk.Empire);
        Info.Rank=1;
        auto& Hull=Info.HangarShips.AddDefaulted_GetRef();
        Hull.HullId=FGuid::NewGuid();
        Hull.Design=TEXT("Falcon");
        Info.SelectedHangarHull=Hull.HullId;
        Info.Economy.Wallets.Add(FEconomyLedger::Pilot(),50000);
        FText Why;
        for(int32 Trial=0;Trial<256 && !Id;++Trial)
        {
            Desk.Id=FName(*FString::Printf(TEXT("Watch%d"),Trial));
            Info.DynamicAssignmentsJson.Reset();
            const int64 Now=1800000000LL+Trial*300LL;
            if(!DynamicMissionAI::Generate(Info,Desk,Now,Why)) break;
            auto Jobs=DynamicMissionAI::Offers(Info,Desk.Id,Now);
            if(Jobs.Num()!=1 || !Info.DynamicAssignmentsJson.Contains(TEXT("AllianceWatch2SupplyEscort")))continue;
            Id=Jobs[0];
            Journal.Request(Key,Jobs,Desk.Id);
            Journal.Accept(Key,Id);
        }
        if(!Id || !DynamicMissionAI::Start(World,Info,Journal,Key,Id,Why))
        {
            UE_LOG(LogTemp,Error,TEXT("[LastMile] start failed %hs %s"),Pilot.DesignName(),*Why.ToString());
            return false;
        }
        Reward=DynamicMissionAI::Reward(Info,Id);
        Last=Game::GetGameTime();
        End=Pilot.GetLocation()+FVector(25000,1000,7000);
        Pilot.ClearFlightPlan();
        // Wait for the real job to spawn its courier before assigning the escort order.
        if (Pilot.IsAutoNavEngaged()) Pilot.SetAutoNav(false);
        UE_LOG(LogTemp,Display,TEXT("[LastMile] job=%d region=%s reward=%lld"),Id,*Desk.Region,Reward);
        return true;
    }
    void Tick(Sim& World, Ship* Pilot)
    {
        if(++Frames<12)return;
        if(!Id){if(!Pilot || !Pilot->GetRegion())return;if(!Start(World,*Pilot))FPlatformMisc::RequestExitWithStatus(false,3);return;}

        const int64 Now=Game::GetGameTime();
        if(Now<=Last)return;
        DynamicMissionAI::Advance(World,Info,Journal,Key,(Now-Last)*.001);
        Last=Now;
        const FString Prefix=FString::Printf(TEXT("Job%d-"),Id);
        Ship* Ward=World.FindShip(TCHAR_TO_UTF8(*(Prefix+TEXT("Ward"))));
        const double Range=Pilot?FVector::Distance(Pilot->GetLocation(),End):-1.;
        const bool Done=Journal.IsCompleted(Key,Id);
        const auto* Assignment=Journal.Find(Key);
        const bool Failed=!Done && (!Assignment || Assignment->State==AgentAI::EState::Failed);
        int32 Raiders=0;
        for(int32 I=0;I<4;++I)
        {
            auto* Raider=World.FindShip(TCHAR_TO_UTF8(*(Prefix+FString::FromInt(I))));
            if(Raider && !Raider->IsDying() && !Raider->IsDead()) ++Raiders;
        }
        if(Pilot && !Pilot->IsDead() && !Pilot->IsDying() && Ward && !Done && !Failed && !Escorting)
        {
            // Autonav steers only. Let the game's fighter AI screen the courier and defend itself.
            auto* Order=new Instruction(EInstruction::Escort,Ward->GetName());
            Order->SetTarget(Ward);
            Order->SetWeaponsFree(0);
            Pilot->AddNavPoint(Order);
            Pilot->SetWard(Ward);
            Pilot->SetEMCON(3);
            Pilot->SetSensorMode(ESensorMode::STD);
            Pilot->SetControls(nullptr);
            Escorting=true;
            UE_LOG(LogTemp,Display,TEXT("[LastMile] escort assigned to %hs"),Ward->GetName());
        }
        bool Jumped=false;
        if(Done || Failed)
        {
            const FString Receiver=FString::Printf(TEXT("Meridian Relief %d"),Id);
            if(auto* Log=ShipStats::Find(TCHAR_TO_UTF8(*Receiver)))
                for(ListIter<SimEvent> E=Log->GetEvents();++E;)
                    if(E->GetEvent()==ESimEvent::QUANTUM_JUMP)
                    {
                        Jumped=true;
                        UE_LOG(LogTemp,Display,TEXT("[LastMile] confirmed quantum departure %s to %hs"),*Receiver,E->GetTarget());
                        break;
                    }
            if(!ResultFrame) ResultFrame=Frames;
        }
        if(Frames%10==0 || ResultFrame==Frames || Jumped || (ResultFrame && Frames-ResultFrame>50))
        {
            for (int32 Index=0;Index<ShipStats::NumStats();++Index)
            {
                auto* Stats=ShipStats::GetStats(Index);
                if (!Stats || (!Stats->IsPlayer() && !FString(UTF8_TO_TCHAR(Stats->GetName())).StartsWith(Prefix) &&
                    (!Pilot || FCStringAnsi::Strcmp(Stats->GetName(),Pilot->GetName())!=0))) continue;
                UE_LOG(LogTemp,Display,TEXT("[MileStats] ship=%hs guns=%d hits=%d missiles=%d hits=%d collisions=%d deaths=%d"),
                    Stats->GetName(),Stats->GetGunShots(),Stats->GetGunHits(),Stats->GetMissileShots(),
                    Stats->GetMissileHits(),Stats->GetColls(),Stats->GetDeaths());
            }
            if (Pilot && !Pilot->IsDead())
                UE_LOG(LogTemp,Display,TEXT("[MileGuard] contacts=%d emcon=%d holdFire=%d ward=%hs target=%hs"),
                    Pilot->GetContactList().size(),int32(Pilot->GetEMCON()),Pilot->CheckFire(),
                    Pilot->GetWard()?Pilot->GetWard()->GetName():"none",
                    Pilot->GetTarget()?Pilot->GetTarget()->GetName():"none");
            FS_CampaignMission Brief;
            DynamicMissionAI::Preview(Info,Id,Brief);
            UE_LOG(LogTemp,Display,TEXT("[LastMile] hull=%d shield=%d wardHull=%d separation=%.0f target=%d failed=%d"),
                Pilot?Pilot->GetHullStrength():-1,Pilot?Pilot->GetShieldStrength():-1,Ward?Ward->GetHullStrength():-1,
                Pilot && Ward?FVector::Distance(Pilot->GetLocation(),Ward->GetLocation()):-1.,Pilot && Pilot->GetTarget()!=nullptr,Failed);
            UE_LOG(LogTemp,Display,TEXT("[LastMile] t=%d pilot=%.1f courier=%.1f raiders=%d paid=%lld points=%d done=%d %s"),
                Frames,Range,Ward?FVector::Distance(Ward->GetLocation(),End):-1.,Raiders,
                TransactionAI::Balance(Info.Economy)-50000,Info.PlayerPoints,Done,*Brief.Objective.Right(100).Replace(TEXT("\n"),TEXT(" ")));
            if(Done || Failed)
            {
                UE_LOG(LogTemp,Display,TEXT("[LastMile] report %s"),*Info.DynamicAssignmentsJson);
                if(Jumped || Frames-ResultFrame>50 || Info.DynamicAssignmentsJson.Contains(TEXT("\"wardLost\": true")))
                    EndFrames=Done && Jumped?1:-1;
            }
        }
    }
};
}
