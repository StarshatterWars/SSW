// Development-only, loopback-only. Never used in persistent player worlds.
#include "Game.h"
namespace
{
struct FOfflineGuard
{
    uint32 Id=0;
    int32 Wave=0, PriorHits=0, CurrentHits=0;
    double LostHull=0.;
    double InitialHull=0.;
    TSet<uint32> Seen, Gunners, Launchers;
    int32 Bolts=0, Missiles=0, Defense=0, Peak=0;
};

void TickOfflineRange(const FString& Instance,const TMap<FName,uint32>& Pilots)
{
    static FString Session;
    static TMap<FName,FOfflineGuard> Guards;
    static double Report=0.;
    if (Session!=Instance) { Session=Instance; Guards.Reset(); Report=0.; }
    auto* Simulation=Sim::GetSim();
    if (!Simulation || !Simulation->HasSimulationAuthority()) return;
    const double Now=FPlatformTime::Seconds();
    if (Guards.IsEmpty() || Now>=Report)
    {
        auto* Design=ShipDesignRegistry::FindLegacy(FName(TEXT("Orion")));
        if (!Design) { UE_LOG(LogTemp,Error,TEXT("[Range] Orion unavailable")); return; }
        for (const auto& Pair:Pilots)
        {
            auto* Pilot=Simulation->FindShipByObjID(Pair.Value);
            if (!Pilot || !Pilot->GetRegion()) continue;
            auto* Area=Pilot->GetRegion();
            const FName Key(UTF8_TO_TCHAR(Area->GetName()));
            // A sustained capacity run must not silently shed clients on kills.
            // Only the offline attackers are protected. Defenders take full damage.
            Pilot->SetInvulnerable(true);
            auto& Row=Guards.FindOrAdd(Key);
            if (Row.Id && Simulation->FindShipByObjID(Row.Id)) continue;
            const FString Name=FString::Printf(TEXT("RangeGuard-%s-%d"),*Key.ToString(),Row.Wave+1);
            // CreateShip takes authored map axes. The pilot ring is in simulation axes.
            const FVector Centre(0,0,30000);
            auto* Guard=Simulation->CreateShip(TCHAR_TO_UTF8(*Name),"",Design,Area->GetName(),OtherHand(Centre),2,0,nullptr);
            if (!Guard) continue;
            const double Range=FVector::Distance(Guard->GetLocation(),Pilot->GetLocation());
            if (!Guard->GetLocation().Equals(Centre,.1) || (!Row.Wave && FMath::Abs(Range-(FParse::Param(FCommandLine::Get(),TEXT("SSWOfflinePatrolRange")) ? 15000. : 4500.))>5.))
                UE_LOG(LogTemp,Error,TEXT("[Range] Invalid spawn distance %.3f"),Range);
            // Hold station. Native point defence chooses its own tracks and fires.
            Guard->SetNetworkPilot(true);
            Guard->SetFlightPhase(EOPSMode::ACTIVE);
            Guard->SetManualThrottle(0);
            Guard->SetVelocity(FVector::ZeroVector);
            Guard->SetEMCON(3);
            int32 Mounts=0;
            for (ListIter<WeaponGroup> Group=Guard->GetWeapons();++Group;)
                for (ListIter<Weapon> Gun=Group->GetWeapons();++Gun;)
                    if (Gun->CanTarget(uint32(CLASSIFICATION::DRONE)))
                    {
                        Gun->SetPowerOn();
                        Gun->SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
                        ++Mounts;
                    }
            if (Row.Wave) { Row.PriorHits+=Row.CurrentHits; Row.LostHull+=Row.InitialHull; }
            ++Row.Wave;
            Row.CurrentHits=0;
            Row.Id=Guard->GetObjID();
            Row.InitialHull=Guard->GetIntegrity();
            UE_LOG(LogTemp,Display,TEXT("[RangeStart] region=%s mounts=%d hull=%.2f range=%.2f"),*Key.ToString(),Mounts,Row.InitialHull,Range);
        }
    }
    for (auto& Pair:Guards)
    {
        auto& Row=Pair.Value;
        Ship* Guard=Simulation->FindShipByObjID(Row.Id);
        if (!Guard || !Guard->GetRegion()) continue;
        auto* Area=Guard->GetRegion();
        if (Now>=Report)
        {
            int32 Hits=0,Locked=0,Tracking=0;
            for (ListIter<WeaponGroup> Group=Guard->GetWeapons();++Group;)
                for (ListIter<Weapon> Gun=Group->GetWeapons();++Gun;) { Hits+=Gun->GetInterceptCount(); if(Gun->GetTarget()) ++Tracking; }
            for (ListIter<Ship> Fighter=Area->GetShips();++Fighter;)
            {
                if (Fighter.value()==Guard || !Fighter->HasNetworkPilot()) continue;
                if (Fighter->GetTarget()!=Guard) { Fighter->SetEMCON(3); Fighter->LockTarget(Guard); }
                if (Fighter->GetTarget()==Guard) ++Locked;
            }
            Row.CurrentHits=Hits;
            UE_LOG(LogTemp,Display,TEXT("[Range] region=%s locks=%d gunners=%d launchers=%d bolts=%d missiles=%d defense=%d intercepts=%d damage=%.3f peak=%d tracks=%d aiming=%d"),
                *Pair.Key.ToString(),Locked,Row.Gunners.Num(),Row.Launchers.Num(),Row.Bolts,Row.Missiles,Row.Defense,Row.PriorHits+Hits,Row.LostHull+Row.InitialHull-Guard->GetIntegrity(),Row.Peak,Guard->GetContactList().size(),Tracking);
        }
        const auto Shots=Area->GetProjectiles();
        Row.Peak=FMath::Max(Row.Peak,Shots.Num());
        for (const auto* Shot:Shots)
        {
            if (!Shot || !Shot->Owner() || Shot->IsDecoy() || Shot->IsProbe() || !Shot->GetObjID() || Row.Seen.Contains(Shot->GetObjID())) continue;
            Row.Seen.Add(Shot->GetObjID());
            const uint32 OwnerId=Shot->Owner()->GetObjID();
            if (Shot->Owner()->GetIFF()==2) ++Row.Defense;
            else if (Shot->IsMissile()) { ++Row.Missiles; Row.Launchers.Add(OwnerId); }
            else { ++Row.Bolts; Row.Gunners.Add(OwnerId); }
        }
    }
    if (Now>=Report) Report=Now+1.;
}
}
