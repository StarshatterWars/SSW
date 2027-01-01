#include "Sim.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Ship.h"
#include "Mission.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "OrbitalRegion.h"
#include "WeaponGroup.h"
#include "Weapon.h"
#include "SimShot.h"
#include "SimContact.h"
#include "GroundAI.h"
#include "Sensor.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "StarshatterShipDesignSubsystem.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "ShipDesignRegistry.h"
#include "WeaponDesignRegistry.h"
#include "Engine/GameInstance.h"
#include "Engine/DataTable.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FEndgameRange,"Starshatter.Endgame",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
void FEndgameRange::GetTests(TArray<FString>& Names,TArray<FString>& Commands) const
{
    Names={TEXT("Mixed"),TEXT("Squadron"),TEXT("Marak"),TEXT("Jarnell"),TEXT("ReconMarak"),TEXT("ReconJarnell"),TEXT("EscortMarak"),TEXT("EscortJarnell")};
    Commands=Names;
}

bool FEndgameRange::RunTest(const FString& Case)
{
    if (Sim::GetSim()) { AddError(TEXT("Range requires an idle editor")); return false; }
    if (UStarshatterEnvironmentSubsystem::Get()) { AddError(TEXT("Range requires an idle clock")); return false; }
    auto* Clock=NewObject<UStarshatterEnvironmentSubsystem>(NewObject<UGameInstance>());
    UStarshatterEnvironmentSubsystem::ActiveInstance=Clock;
    ON_SCOPE_EXIT { UStarshatterEnvironmentSubsystem::ActiveInstance=nullptr; };
    Clock->SetGameTime(60000);
    const bool Ships=ShipDesignRegistry::GetAll().IsEmpty(),Weapons=WeaponDesignRegistry::GetAll().IsEmpty();
    ON_SCOPE_EXIT { if(Ships)ShipDesignRegistry::Clear(); if(Weapons)WeaponDesignRegistry::Clear(); };
    if(Weapons)NewObject<UStarshatterWeaponDesignSubsystem>(NewObject<UGameInstance>())->LoadWeaponDesigns();
    if(Ships)NewObject<UStarshatterShipDesignSubsystem>(NewObject<UGameInstance>())->LoadAll(false);
    const bool Range=Case==TEXT("Squadron");
    const bool Recon=Case.StartsWith(TEXT("Recon"));
    const bool Escort=Case.StartsWith(TEXT("Escort"));
    const bool Jarnell=Case.EndsWith(TEXT("Jarnell"));
    const int32 Id=(Jarnell?65:64)+(Recon?2:Escort?4:0);
    const char* Home=Jarnell?"Jarnell":"Marak";
    StarSystem System(Home,FVector::ZeroVector);
    OrbitalRegion Region(&System,Home,0,1,1);
    Mission Scenario(Mission::RegionalAgentMissionOffset+Id);
    auto Session=MakeUnique<Sim>(nullptr);
    auto* Area=new SimRegion(Session.Get(),&Region);
    Session->GetRegions().append(Area);
    if(Case==TEXT("Mixed"))
    {
        Area->Activate();
        const auto Spawn=[&](const char* Name,const TCHAR* Model,FVector Position,int32 Side)
        {
            auto* Hull=Session->CreateShip(Name,"",ShipDesignRegistry::FindLegacy(FName(Model)),Home,Position,Side);
            if(Hull)
            {
                Hull->MoveTo(Position);
                Hull->SetFlightPhase(EOPSMode::ACTIVE);
                Hull->SetEMCON(3);
            }
            return Hull;
        };
        auto* Grid=Spawn("Grid",TEXT("GOD"),FVector::ZeroVector,2);
        auto* Fighter=Spawn("Fighter",TEXT("Falcon"),FVector(17000,1800,0),1);
        auto* Cruiser=Spawn("Cruiser",TEXT("Courageous"),FVector(0,3200,29000),1);
        auto* CV=Spawn("Flag",TEXT("Orion"),FVector(0,1200,-72000),1);
        if(!Grid || !Fighter || !Cruiser || !CV)return false;
        for(Ship* Craft:{Fighter,Cruiser,CV})
        {
            auto* Track=new SimContact(Craft,0.f,1.f);
            Track->UpdateTrack();
            Grid->GetContactList().append(Track);
        }
        GroundAI Director(Grid);
        Director.ExecFrame(.26);
        bool FighterLock=false,BeamLock=false,TorpedoLock=false,Close=false;
        for(ListIter<WeaponGroup> Group=Grid->GetWeapons();++Group;)
            for(ListIter<Weapon> Gun=Group->GetWeapons();++Gun;)
            {
                const FString Kind(UTF8_TO_TCHAR(Gun->Design()->name.data()));
                AddInfo(FString::Printf(TEXT("%s tracking %hs"),*Kind,Gun->GetTarget()?Gun->GetTarget()->GetName():"none"));
                if(Kind==TEXT("GOD Pulse Cannon"))FighterLock|=Gun->GetTarget()==Fighter;
                if(Kind==TEXT("GOD Heavy Beam"))BeamLock|=Gun->GetTarget()==Cruiser;
                if(Kind==TEXT("Fusion Torpedo"))TorpedoLock|=Gun->GetTarget()==CV;
                if(Kind==TEXT("Phalanx Cannon"))Close=Gun->GetFiringOrders()==WeaponsOrders::POINT_DEFENSE;
            }
        TestTrue(TEXT("Fighter tracked by pulse cannon"),FighterLock);
        TestTrue(TEXT("Cruiser tracked by heavy beam"),BeamLock);
        TestTrue(TEXT("Carrier tracked by torpedo bank"),TorpedoLock);
        TestTrue(TEXT("Close defence remains independent"),Close);
        if (!TestNotNull(TEXT("Orbital surveillance array"), Grid->GetSensor())) return false;
        TestEqual(TEXT("Long range scan in metres"),Grid->GetSensor()->GetBeamRange(),250000.);
        Grid->GetSensor()->SetPowerOn();
        const FVector StartPosition = Grid->GetLocation();
        const FVector OffAxis(70000., 24000., 0.);
        Cruiser->MoveTo(OffAxis);
        CV->MoveTo(FVector(0.,0.,400000.));
        for(ListIter<SimContact> Track=Grid->GetContactList();++Track;) Track->UpdateTrack();
        double MaximumStep=0.;
        for(int32 Tick=0;Tick<1200;++Tick)
        {
            const FVector Before=Grid->GetCam().vpn();
            Director.ExecFrame(1./30.);
            const FVector After=Grid->GetCam().vpn();
            MaximumStep=FMath::Max(MaximumStep,FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
                FVector::DotProduct(Before,After),-1.,1.))));
        }
        const double Alignment=FVector::DotProduct(Grid->GetCam().vpn(),OffAxis.GetSafeNormal());
        AddInfo(FString::Printf(TEXT("Attitude alignment %.6f peak step %.4f degrees"),Alignment,MaximumStep));
        TestTrue(TEXT("Pitch and yaw onto elevated broadside contact"),Alignment>.999);
        TestTrue(TEXT("Per-axis rate limited slew"),MaximumStep<.142);
        TestTrue(TEXT("Platform remains on station"),Grid->GetLocation().Equals(StartPosition));
        return true;
    }
    if(!Range)
    {
        auto* Table=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_SingleMissions.DT_SingleMissions"));
        const FName Key(*FString::Printf(TEXT("Mission_%03d"),Id));
        const auto* Data=Table?Table->FindRow<FS_CampaignMission>(Key,TEXT("Endgame")):nullptr;
        if(!TestNotNull(TEXT("Standalone scenario"),Data)||!TestTrue(TEXT("Provision"),Scenario.LoadFromCampaignMissionData(*Data)))return false;
        Session->LoadMission(&Scenario);
        Session->ExecMission();
        if(!TestNotNull(TEXT("Pilot aboard"),Session->GetPlayerShip()))return false;
    }
    else
    {
        Area->Activate();
        auto* Grid=Session->CreateShip("Vigil","",ShipDesignRegistry::FindLegacy(FName(TEXT("GOD"))),Home,FVector::ZeroVector,2);
        if(!TestNotNull(TEXT("Platform"),Grid))return false;
        int32 Rounds=0;
        for(ListIter<WeaponGroup> Group=Grid->GetWeapons();++Group;)
            for(ListIter<Weapon> Gun=Group->GetWeapons();++Gun;)
                if(Gun->Design()->name=="Fusion Torpedo")
                {
                    TestEqual(TEXT("Fitted bank"),Gun->Ammo(),24);
                    Rounds+=Gun->Ammo();
                }
        TestEqual(TEXT("Live platform complement"),Rounds,96);
        Grid->SetFlightPhase(EOPSMode::ACTIVE);
        Grid->SetEMCON(3);
        for(int32 I=0;I<12;++I)
        {
            // Three four-ship sections cross the authored radial gun bearings.
            const double Bearings[]={1.570796,-.773,-2.36};
            const double Angle=Bearings[I/4]+(I%4)*.11;
            // Keep the pass inside both the 10 km pulse minimum and the
            // Falcon's 12.8 km cannon maximum for the entire firing window.
            const FVector Position(11700.*FMath::Sin(Angle),I%2?-1500.:1500.,11700.*FMath::Cos(Angle));
            auto* Raider=Session->CreateShip(TCHAR_TO_UTF8(*FString::Printf(TEXT("Test %d"),I+1)),"",
                ShipDesignRegistry::FindLegacy(FName(TEXT("Falcon"))),Home,Position,1);
            if(!TestNotNull(TEXT("Falcon"),Raider))return false;
            Raider->MoveTo(Position);
            Raider->LookAt(FVector::ZeroVector);
            Raider->SetVelocity(-Position.GetSafeNormal()*40.);
            Raider->SetFlightPhase(EOPSMode::ACTIVE);
            Raider->SetEMCON(3);
            Raider->LockTarget(Grid);
            for(ListIter<WeaponGroup> Group=Raider->GetWeapons();++Group;)
                for(ListIter<Weapon> Gun=Group->GetWeapons();++Gun;)
                    if(Gun->Design()->primary)
                    {
                        Gun->SetPowerOn();
                        Gun->SetFiringOrders(WeaponsOrders::AUTO);
                        Gun->SetTarget(Grid,nullptr);
                    }
            // Only the attackers are scripted. The platform must acquire its own tracks.
            if(I==0)
                for(ListIter<WeaponGroup> Group=Grid->GetWeapons();++Group;)
                    for(ListIter<Weapon> Gun=Group->GetWeapons();++Gun;)
                    {
                        const bool Allowed=Gun->Design()->name=="GOD Pulse Cannon" ||
                            Gun->Design()->name=="Phalanx Cannon";
                        TestEqual(TEXT("Fighter eligibility"),Gun->CanTarget(uint32(Raider->GetClassification())),Allowed);
                    }
        }
    }
    TSet<int32> Platforms;
    int32 CVs=0;
    const auto* CarrierDesign=ShipDesignRegistry::FindLegacy(FName(Jarnell?TEXT("Dragon"):TEXT("Orion")));
    const auto* PlatformDesign=ShipDesignRegistry::FindLegacy(FName(TEXT("GOD")));
    for(ListIter<Ship> Hull=Area->GetShips();++Hull;)
    {
        if(Hull->Design()==PlatformDesign)Platforms.Add(Hull->GetIdentity());
        if(Hull->Design()==CarrierDesign)++CVs;
    }
    TestEqual(TEXT("Live grid"),Platforms.Num(),Range?1:24);
    if(!Range)TestEqual(TEXT("Live carriers"),CVs,Recon?1:2);
    int32 Out=0,Incoming=0,Hits=0,GridHits=0;
    int32 Tracks=0,Targets=0,Locks=0;
    TMap<FString,int32> Releases;
    uint64 Sequence=Area->LastCombatSequence();
    const double Start=FPlatformTime::Seconds();
    for(int32 Frame=0;Frame<30*(Range?25:32);++Frame)
    {
        Clock->SetGameTime(60000+(Frame+1)*1000/30);
        Area->ExecFrame(1./30.);
        if((Frame%30)==29)
        {
            for(ListIter<Ship> Hull=Area->GetShips();++Hull;)
            {
                if(!Platforms.Contains(Hull->GetIdentity()))continue;
                Tracks=FMath::Max(Tracks,int32(Hull->GetContactList().size()));
                if(!Range && Frame==119 && FString(UTF8_TO_TCHAR(Hull->GetName())).EndsWith(TEXT("23")))
                {
                    const auto* Carrier=Area->FindShip(!Jarnell?"Orion":"Dragon");
                    int32 Fixes=0,Hostiles=0,Automatic=0;
                    for(ListIter<SimContact> Report=Hull->GetContactList();++Report;)
                    {
                        if(!Report->GetShip() || !Hull->IsHostileTo(Report->GetShip()))continue;
                        ++Hostiles;
                        if(Report->HasFix())++Fixes;
                    }
                    for(ListIter<WeaponGroup> Groups=Hull->GetWeapons();++Groups;)
                        for(ListIter<Weapon> Gun=Groups->GetWeapons();++Gun;)
                            if(Gun->GetFiringOrders()==WeaponsOrders::AUTO)++Automatic;
                    if(Carrier)AddInfo(FString::Printf(TEXT("Forward grid fixes %d hostile %d auto %d vector %s heading %s"),
                        Fixes,Hostiles,Automatic,*(Carrier->GetLocation()-Hull->GetLocation()).ToString(),*Hull->GetCam().vpn().ToString()));
                }
                int32 Active=0,LockedCount=0;
                for(ListIter<WeaponGroup> Groups=Hull->GetWeapons();++Groups;)
                    for(ListIter<Weapon> Gun=Groups->GetWeapons();++Gun;)
                        if(Gun->GetTarget())
                        {
                            ++Active;
                            if(Gun->Locked())++LockedCount;
                        }
                Targets=FMath::Max(Targets,Active);
                Locks=FMath::Max(Locks,LockedCount);
            }
        }
        while(Sequence<Area->LastCombatSequence())
        {
            const auto* Record=Area->CombatRecord(++Sequence);
            if(!Record) return false;
            if(Record->Kind==SimRegion::ECombatKind::Release)
            {
                if(Platforms.Contains(Record->SourceId))
                {
                    ++Out;
                    for(ListIter<SimShot> Shot=Area->GetShots();++Shot;)
                        if(Shot->GetIdentity()==Record->ProjectileId)
                        {
                            ++Releases.FindOrAdd(FString(UTF8_TO_TCHAR(Shot->GetDesignName())));
                            break;
                        }
                }
                else ++Incoming;
            }
            if(Record->Kind==SimRegion::ECombatKind::Impact)
            {
                ++Hits;
                if(Platforms.Contains(Record->SourceId))++GridHits;
            }
        }
    }
    AddInfo(FString::Printf(TEXT("Mean region simulation time %.3f ms"),(FPlatformTime::Seconds()-Start)*1000./(30.*(Range?25.:32.))));
    AddInfo(FString::Printf(TEXT("%s: grid %d carriers %d platform releases %d opposing releases %d impacts %d"),
        *Case,Platforms.Num(),CVs,Out,Incoming,Hits));
    for(const auto& Entry:Releases)
        AddInfo(FString::Printf(TEXT("Platform weapon %s releases %d"),*Entry.Key,Entry.Value));
    AddInfo(FString::Printf(TEXT("Grid impacts %d peak tracks %d peak targets %d peak locks %d"),GridHits,Tracks,Targets,Locks));
    if(!Range && !Recon && !Escort)
    {
        TestTrue(TEXT("Platform acquires a target"),Targets>0);
        TestTrue(TEXT("Platform locks a target"),Locks>0);
        TestTrue(TEXT("Grid opens fire"),Out>0);
    }
    if(Range)
    {
        TestTrue(TEXT("Platform autonomously locks fighters"),Locks>0);
        TestTrue(TEXT("Pulse battery sustains fire across the pass"),Releases.FindRef(TEXT("GOD Pulse Cannon"))>=37);
        TestEqual(TEXT("No anti-ship torpedoes wasted"),Releases.FindRef(TEXT("Fusion Torpedo")),0);
        TestTrue(TEXT("Platform scores hits"),GridHits>0);
        TestTrue(TEXT("Fighters return fire"),Incoming>0);
    }
    return true;
}
#endif
