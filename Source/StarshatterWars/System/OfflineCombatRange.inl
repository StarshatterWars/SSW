// Development-only, loopback-only. Never used in persistent player worlds.
#include "Game.h"
#include "ScreenStation.h"
namespace
{
struct FOfflineGuard
{
    uint32 Id=0;
    TArray<uint32> Escorts;
    TMap<uint32,FVector> Stations;
    FVector Centre=FVector(0.,0.,30000.);
    double Started=0.;
    int32 Wave=0, PriorHits=0, CurrentHits=0;
    double LostHull=0.;
    double InitialHull=0.;
    TSet<uint32> Seen, Gunners, Launchers;
    int32 Bolts=0, Missiles=0, Defense=0, Peak=0;
};

static int32 PrepareRangeDefender(Ship* Hull)
{
    Hull->SetNetworkPilot(true);
    Hull->SetFlightPhase(EOPSMode::ACTIVE);
    Hull->SetManualThrottle(0);
    Hull->SetVelocity(FVector::ZeroVector);
    Hull->SetEMCON(3);
    int32 Mounts=0;
    for (ListIter<WeaponGroup> Group=Hull->GetWeapons();++Group;)
        for (ListIter<Weapon> Gun=Group->GetWeapons();++Gun;)
            if (Gun->CanTarget(uint32(CLASSIFICATION::DRONE)))
            {
                Gun->SetPowerOn();
                Gun->SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
                ++Mounts;
            }
    return Mounts;
}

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
            const FVector Centre=Row.Centre;
            auto* Guard=Simulation->CreateShip(TCHAR_TO_UTF8(*Name),"",Design,Area->GetName(),OtherHand(Centre),2,0,nullptr);
            if (!Guard) continue;
            const double Range=FVector::Distance(Guard->GetLocation(),Pilot->GetLocation());
            if (!Guard->GetLocation().Equals(Centre,.1) || (!Row.Wave && FMath::Abs(Range-(FParse::Param(FCommandLine::Get(),TEXT("SSWOfflinePatrolRange")) ? 15000. : 4500.))>5.))
                UE_LOG(LogTemp,Error,TEXT("[Range] Invalid spawn distance %.3f"),Range);
            // Native point defence chooses its own tracks and fires.
            const int32 Mounts=PrepareRangeDefender(Guard);
            if (!Row.Wave && FParse::Param(FCommandLine::Get(),TEXT("SSWOfflineCVBG")))
            {
                // Alliance OOB, 4th CVBG. Opposite heights give overlapping
                // fields of fire without allowing any gun to fire through its deck.
                struct FScreen { const char* Name; const char* Number; const TCHAR* Class; };
                const FScreen Screen[]={
                    {"Courageous","100",TEXT("Courageous")},
                    {"Asher","300",TEXT("Asher")},
                    {"Shaw","301",TEXT("Asher")},
                    {"Wardstone","390",TEXT("Aegis")}
                };
                Row.Started=Now;
                uint16 Taken=0;
                for (const auto& Unit:Screen)
                {
                    auto* Hull=ShipDesignRegistry::FindLegacy(FName(Unit.Class));
                    Ship* Escort=Hull ? Simulation->CreateShip(Unit.Name,Unit.Number,Hull,Area->GetName(),
                        OtherHand(Centre),2,0,nullptr) : nullptr;
                    if (!Escort || Escort->GetRegion()!=Area)
                    {
                        UE_LOG(LogTemp,Error,TEXT("[Range] Invalid escort %hs"),Unit.Name);
                        continue;
                    }
                    const int32 Count=PrepareRangeDefender(Escort);
                    const int Sector=SSWEscort::ReserveStation(*Escort,0,Taken);
                    if (Sector<0) { UE_LOG(LogTemp,Error,TEXT("[Range] No station")); continue; }
                    const FVector Station=SSWEscort::StationOffset(*Escort,*Guard,Sector,
                        SSWEscort::Station(1,Guard->GetNavigationHullRadius()+Escort->GetNavigationHullRadius()).Size());
                    Escort->MoveTo(Centre+Station);
                    if (!Escort->GetLocation().Equals(Centre+Station,.1))
                        UE_LOG(LogTemp,Error,TEXT("[Range] Invalid screen position"));
                    Row.Escorts.Add(Escort->GetObjID());
                    Row.Stations.Add(Escort->GetObjID(),Station);
                    UE_LOG(LogTemp,Display,TEXT("[RangeEscort] name=%hs registry=%hs design=%s mounts=%d"),
                        Unit.Name,Unit.Number,Unit.Class,Count);
                }
            }
            // Rebind surviving escorts when the sustained load fixture replaces Orion.
            for (uint32 Id:Row.Escorts)
                if (Ship* Escort=Simulation->FindShipByObjID(Id)) Escort->SetWard(Guard);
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
        if (!Row.Stations.IsEmpty())
        {
            // Script the helm only. Physics integrates motion and each escort
            // corrects station error against the live lead, even after a loss.
            Row.Centre=Guard->GetLocation();
            const double Angle=(Now-Row.Started)*.065;
            const FVector Course(24.*FMath::Sin(Angle),0.,24.*FMath::Cos(Angle));
            if (!Guard->IsDying() && !Guard->IsDead()) Guard->SetVelocity(Course);
            if (Now>=Report)
                UE_LOG(LogTemp,Display,TEXT("[ScreenMotion] ship=Orion x=%.2f z=%.2f error=0"),Row.Centre.X,Row.Centre.Z);
            for (uint32 Id:Row.Escorts)
                if (Ship* Escort=Simulation->FindShipByObjID(Id); Escort && !Escort->IsDead() && !Escort->IsDying())
                {
                    const FVector Error=Row.Centre+Row.Stations.FindChecked(Id)-Escort->GetLocation();
                    Escort->SetVelocity(Course+(Error*.5).GetClampedToMaxSize(12.));
                    if (Now>=Report)
                        UE_LOG(LogTemp,Display,TEXT("[ScreenMotion] ship=%hs x=%.2f z=%.2f error=%.2f"),
                            Escort->GetName(),Escort->GetLocation().X,Escort->GetLocation().Z,Error.Size());
                }
        }
        if (Now>=Report)
        {
            int32 Hits=0,Locked=0,Tracking=0;
            for (ListIter<WeaponGroup> Group=Guard->GetWeapons();++Group;)
                for (ListIter<Weapon> Gun=Group->GetWeapons();++Gun;) { Hits+=Gun->GetInterceptCount(); if(Gun->GetTarget()) ++Tracking; }
            for (uint32 Id:Row.Escorts)
                if (Ship* Escort=Simulation->FindShipByObjID(Id))
                {
                    int32 Credits=0;
                    for (ListIter<WeaponGroup> Group=Escort->GetWeapons();++Group;)
                        for (ListIter<Weapon> Gun=Group->GetWeapons();++Gun;)
                            Credits+=Gun->GetInterceptCount();
                    UE_LOG(LogTemp,Display,TEXT("[RangeCredits] ship=%hs hits=%d hull=%.1f position=%s"),
                        Escort->GetName(),Credits,Escort->GetIntegrity(),*Escort->GetLocation().ToString());
                }
            for (ListIter<Ship> Fighter=Area->GetShips();++Fighter;)
            {
                if (Fighter->GetIFF()==Guard->GetIFF() || !Fighter->HasNetworkPilot()) continue;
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
