#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SimContact.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsTracking,"Starshatter.Operations.Tracking",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsTracking::RunTest(const FString&)
{
    TestTrue(TEXT("Before expiry"), SimContact::Freshness(9999,0,10.) > 0.);
    TestEqual(TEXT("At expiry"), SimContact::Freshness(10000,0,10.),0.);
    TestEqual(TEXT("After expiry"), SimContact::Freshness(10001,0,10.),0.);
    TestEqual(TEXT("Clock rollover"), SimContact::Freshness(250,0xffffff06u,1.),.5);
    SimContact Source, Shared;
    Source.sampled = Source.pending = true;
    Source.time = 100;
    Source.loc = FVector(10,20,30);
    TestTrue(TEXT("New report"),Source.ConsumeObservation());
    Shared.Merge(&Source);
    TestFalse(TEXT("No republishing"),Source.ConsumeObservation());
    Source.time = 90;
    Source.loc = FVector::ZeroVector;
    Shared.Merge(&Source);
    TestEqual(TEXT("No backwards time"),uint32(Shared.time),100u);
    TestTrue(TEXT("Preserve observed position"),Shared.Location().Equals(FVector(10,20,30)));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SimRegion.h"
#include "Sensor.h"
#include "Ship.h"
#include "ShipDesign.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsUncertainty,"Starshatter.Operations.Uncertainty",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsUncertainty::RunTest(const FString&)
{
    const FVector Origin(100,100,100);
    const auto A = SimContact::BearingEstimate(Origin,Origin+FVector(27000,0,0));
    const auto B = SimContact::BearingEstimate(Origin,Origin+FVector(47000,0,0));
    TestTrue(TEXT("Same bin reveals no exact range"), A.Equals(B));
    TestTrue(TEXT("Bearing retained"), (A-Origin).GetSafeNormal().Equals(FVector::ForwardVector));
    TestEqual(TEXT("No decoys"),SimContact::MaskReturn(.4,24000.,0),.4);
    TestEqual(TEXT("Burn through"),SimContact::MaskReturn(.4,1000.,2),.4);
    TestTrue(TEXT("Countermeasure breaks weak lock"),SimContact::MaskReturn(.4,24000.,1)<.25);
    TestTrue(TEXT("Uncertainty grows"),SimContact::ErrorRadius(0.,5.)>SimContact::ErrorRadius(0.,1.));
    SimContact Radar,Passive,First,Second;
    Radar.sampled=Passive.sampled=true;
    Radar.time=Passive.time=100;
    Radar.loc=FVector(27000,0,0);
    Radar.d_act=.8f;
    Passive.loc=A;
    Passive.error=12500.;
    Passive.d_pas=.9f;
    First.Merge(&Radar); First.Merge(&Passive);
    Second.Merge(&Passive); Second.Merge(&Radar);
    TestTrue(TEXT("Precision wins either order"), First.loc.Equals(Radar.loc) && Second.loc.Equals(Radar.loc));
    Passive.time=200;
    First.Merge(&Passive);
    TestEqual(TEXT("No radar refresh from passive"),First.activeTime,100u);
    TestEqual(TEXT("Passive updated"),First.passiveTime,200u);
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::FIGHTER);
    Hull.radius=10.;
    Ship Blue("Observer","",&Hull,1,0,nullptr,false);
    Ship Red("Contact","",&Hull,2,0,nullptr,false);
    struct FObservedRegion : SimRegion {
        using SimRegion::SimRegion;
        using SimRegion::UpdateTracking;
    };
    FObservedRegion Region(nullptr,"Observation test",SimRegion::REAL_SPACE);
    Blue.SetRegion(&Region);
    Red.SetRegion(&Region);
    SimContact Disconnected(&Red,0.f,1.f);
    Disconnected.UpdateTrack();
    Disconnected.time -= 2000;
    List<SimContact> Network;
    TestFalse(TEXT("Do not publish in silence"),Sensor::PublishReport(Disconnected,Network,1));
    TestEqual(TEXT("No remote sighting"),int(Network.size()),0);
    TestTrue(TEXT("Reconnect delivers pending report"),Sensor::PublishReport(Disconnected,Network,2));
    if (Network.size()!=1) return false;
    TestFalse(TEXT("Reconnect cannot grant a firing fix"),Network.at(0)->HasFix());
    TestEqual(TEXT("Observation timestamp preserved"),Network.at(0)->time,Disconnected.time);
    TestFalse(TEXT("No duplicate delivery"),Sensor::PublishReport(Disconnected,Network,3));
    Disconnected.UpdateTrack();
    TestTrue(TEXT("New scan updates original track"),Sensor::PublishReport(Disconnected,Network,3));
    TestEqual(TEXT("Only one network track"),int(Network.size()),1);
    TestTrue(TEXT("New scan restores firing fix"),Network.at(0)->HasFix());
    Network.destroy();
    auto* SelfReport = new SimContact(&Red,2.f,2.f);
    SelfReport->UpdateTrack();
    Region.GetTrackList(2).append(SelfReport);
    TestNull(TEXT("Enemy self-report invisible to observer"),Blue.FindContact(&Red));
    auto* LocalReport = new SimContact(&Red,0.f,1.f);
    LocalReport->UpdateTrack();
    Region.GetTrackList(1).append(LocalReport);
    TestTrue(TEXT("Own picture accessible"),Blue.FindContact(&Red)==LocalReport);
    Blue.SetEMCON(1);
    TestFalse(TEXT("Silent ship does not share reports"), Sensor::SharesPicture(Blue.GetEMCON()));
    TestNull(TEXT("Shared track unavailable in radio silence"),Blue.FindContact(&Red));
    Blue.SetEMCON(2);
    TestTrue(TEXT("Network picture restored"),Blue.FindContact(&Red)==LocalReport);
    LocalReport->time -= 11000;
    Region.UpdateTracking(.1);
    TestNull(TEXT("Region removes expired target"),Blue.FindContact(&Red));
    Region.GetTrackList(1).destroy();
    Region.GetTrackList(2).destroy();
    Blue.SetRegion(nullptr);
    Red.SetRegion(nullptr);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsEmissionControl,"Starshatter.Operations.EmissionControl",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsEmissionControl::RunTest(const FString&)
{
    Sensor Radar;
    Radar.SetEMCONPower(1,0);
    Radar.SetEMCONPower(2,50);
    Radar.SetEMCONPower(3,100);
    Radar.DoEMCON(1);
    TestFalse(TEXT("Authored silence powers down"),Radar.IsPowerOn());
    Radar.DoEMCON(2);
    TestTrue(TEXT("EMCON2 passive"),Radar.IsPowerOn() && Radar.GetMode()==ESensorMode::PAS);
    TestTrue(TEXT("Half power"),FMath::IsNearlyEqual(Radar.GetPowerLevel(),50.));
    Radar.DoEMCON(3);
    TestTrue(TEXT("EMCON3 restores search"),Radar.GetMode()==ESensorMode::STD && Sensor::SharesPicture(3));
    TestTrue(TEXT("Full power restored"),FMath::IsNearlyEqual(Radar.GetPowerLevel(),100.));
    Radar.SetMode(ESensorMode::ACM);
    Radar.DoEMCON(3);
    TestTrue(TEXT("Manual mode persists"),Radar.GetMode()==ESensorMode::ACM);
    Radar.SetMode(ESensorMode::CST);
    Radar.DoEMCON(2);
    TestTrue(TEXT("Silent track"),Radar.GetMode()==ESensorMode::PST);
    Radar.DoEMCON(3);
    TestTrue(TEXT("Combat scan restored"),Radar.GetMode()==ESensorMode::CST);
    Radar.DoEMCON(1);
    Radar.DoEMCON(3);
    TestTrue(TEXT("Direct 1 to 3 restores power and tracking"),Radar.IsPowerOn() && Radar.GetMode()==ESensorMode::CST);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "EscortTactics.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsEscortPairs,"Starshatter.Operations.EscortPairs",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsEscortPairs::RunTest(const FString&)
{
    using namespace SSWEscort;
    TestFalse(TEXT("Single survivor screens"), MayInvestigate(0,1));
    TestTrue(TEXT("First fighter investigates"), MayInvestigate(0,2));
    TestFalse(TEXT("Second fighter screens"), MayInvestigate(1,2));
    TestTrue(TEXT("Pair investigates in four ship"), MayInvestigate(1,4));
    TestFalse(TEXT("Second pair stays"), MayInvestigate(2,4));
    TestFalse(TEXT("Abort pursuit"), MayPursue(true,false,9000,10000,false));
    TestFalse(TEXT("Avoid boundary oscillation"), MayPursue(true,true,6500,10000,false));
    TestTrue(TEXT("Rejoined"), MayPursue(true,true,3000,10000,false));
    TestTrue(TEXT("Close defence override"), MayPursue(false,true,2000,10000,true));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SimElement.h"
#include "Instruction.h"
#include "FlightPlanner.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsCarrierPatrol,"Starshatter.Operations.CarrierPatrol",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsCarrierPatrol::RunTest(const FString&)
{
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::CARRIER); Hull.radius=200.; Hull.integrity=1000.;
    SimRegion Region(nullptr,"Carrier patrol",SimRegion::REAL_SPACE);
    Ship Home("Carrier","",&Hull,1,0,nullptr,false);
    Home.SetRegion(&Region);
    FlightPlanner Planner(&Home);
    FVector Stations[4];
    for (int32 Index=0;Index<4;++Index) {
        SimElement Flight("CAP",1,static_cast<int>(EMissionType::PATROL));
        Flight.SetCarrier(&Home);
        Planner.CreatePatrolRoute(&Flight,Index);
        auto& Route=Flight.GetFlightPlan();
        if (!TestEqual(TEXT("Four patrol points then recovery"),int32(Route.size()),5)) return false;
        auto* Point=Route.at(0);
        TestTrue(TEXT("Carrier anchor"),Point->GetRouteAnchor()==&Home);
        TestTrue(TEXT("Recovery leg"),Route.at(4)->GetAction()==EInstruction::RTB);
        Stations[Index]=Point->GetLocation();
        Home.MoveTo(FVector(3333,0,0));
        TestTrue(TEXT("Patrol moves with carrier"),FMath::IsNearlyEqual(FVector::Distance(Stations[Index],Point->GetLocation()),3333.,1.));
        Home.MoveTo(FVector::ZeroVector);
        for (int32 Prev=0;Prev<Index;++Prev)
            TestTrue(TEXT("Different sectors"),FVector::Distance(Stations[Index],Stations[Prev])>10000.);
    }
    Home.SetRegion(nullptr);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SalvoPolicy.h"
#include "SimShot.h"
#include "WeaponDesign.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsMissileAllocation,"Starshatter.Operations.MissileAllocation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsMissileAllocation::RunTest(const FString&)
{
    using namespace SSWSalvo;
    TestTrue(TEXT("Uncovered target"), HasSalvoCapacity(100,0,0,false,false));
    TestFalse(TEXT("Existing killing shot"), HasSalvoCapacity(100,100,1,false,false));
    TestTrue(TEXT("Emergency followup"), HasSalvoCapacity(100,100,1,false,true));
    TestFalse(TEXT("Hard limit on fighter"), HasSalvoCapacity(100,20,2,false,true));
    TestTrue(TEXT("Capital salvo"), HasSalvoCapacity(1000,200,2,true,false));
    TestFalse(TEXT("Stop capital salvo"), HasSalvoCapacity(1000,900,8,true,false));
    TestFalse(TEXT("Dead target"), HasSalvoCapacity(0,0,0,true,true));
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::FIGHTER); Hull.radius=10.;
    Hull.integrity=100.;
    Ship Shooter("Blue","",&Hull,1,0,nullptr,false);
    Ship Target("Red","",&Hull,2,0,nullptr,false);
    SimRegion Region(nullptr,"Salvo test",SimRegion::REAL_SPACE);
    Shooter.SetRegion(&Region);
    Target.SetRegion(&Region);
    WeaponDesign Round;
    Round.name="Salvo test missile"; Round.life=30.f; Round.damage=10000.f;
    Round.guided=1; Round.primary=false; Round.probe=false;
    TestFalse(TEXT("No blind launch"),AuthorizeAISalvo(&Shooter,&Target,&Round));
    auto* Track = new SimContact(&Target,0.f,1.f);
    Track->UpdateTrack();
    Region.GetTrackList(1).append(Track);
    TestTrue(TEXT("Initial shot cleared"),AuthorizeAISalvo(&Shooter,&Target,&Round));
    SimShot Shot(FVector::ZeroVector,Camera(),&Round,&Shooter);
    Shot.SeekTarget(&Target);
    TestFalse(TEXT("Inbound covers target"),AuthorizeAISalvo(&Shooter,&Target,&Round));
    Shot.SeekTarget(nullptr);
    TestTrue(TEXT("Retarget frees allocation"),AuthorizeAISalvo(&Shooter,&Target,&Round));
    Region.GetTrackList(1).destroy();
    Shooter.SetRegion(nullptr);
    Target.SetRegion(nullptr);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "PackageTiming.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsPackageTiming,"Starshatter.Operations.PackageTiming",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsPackageTiming::RunTest(const FString&)
{
    using namespace SSWPackage;
    FShipDesign Design;
    Design.ShipName=TEXT("Falcon"); Design.Vlimit=290.; Design.ShipType=static_cast<int32>(CLASSIFICATION::FIGHTER);
    Mission Assignment(Mission::FreeFlightId);
    Assignment.SetSource(EMissionSource::Template);
    auto Add=[&](const char* Name,int32 Side,double Range) {
        auto* E=new MissionElement();
        E->SetName(Name); E->SetIFF(Side); E->SetCount(2); E->SetShipDesign(&Design);
        E->SetLocation(FVector::ZeroVector);
        auto* Strike=new Instruction("Janek",FVector(Range,0,0),EInstruction::Strike);
        Strike->SetSpeed(500); Strike->SetTarget("Relay");
        E->NavList().append(Strike);
        Assignment.GetElements().append(E);
        return E;
    };
    auto* Lead=Add("Lead",1,50000.);
    auto* Wing=Add("Wing",1,35000.);
    Add("Hostile",2,40000.);
    auto* Guard=Add("Guard",1,5000.);
    Guard->NavList().at(0)->SetAction(EInstruction::Escort);
    Guard->NavList().at(0)->SetTarget("Lead");
    auto Plan=Build(Assignment,*Lead,30);
    if (!TestEqual(TEXT("Friendly package"),Plan.Flights.Num(),3)) return false;
    TestEqual(TEXT("Arrival deadline"),Plan.TimeOnTarget,130.);
    TestTrue(TEXT("Augmenter required"),Plan.Flights[0].Boost);
    TestEqual(TEXT("Short flight held"),Plan.Flights[1].Delay,60);
    TestEqual(TEXT("Escort departs with lead"),Plan.Flights[2].Delay,30);
    TestTrue(TEXT("Apply package"),Apply(Assignment,Plan));
    TestEqual(TEXT("Lead hold"),Lead->HoldTime(),30);
    TestEqual(TEXT("Wing hold"),Wing->HoldTime(),60);
    TestFalse(TEXT("Stale plan rejected"),Apply(Assignment,Plan));
    Wing->SetMaintCount(2);
    TestFalse(TEXT("Maintenance blocks dispatch"),Build(Assignment,*Lead,0).Ready);
    Wing->SetMaintCount(0);
    Plan=Build(Assignment,*Lead,0);
    for (auto& F:Plan.Flights) F.Hulls.Add(TEXT("CV6-001"));
    Plan.Schedule();
    TestFalse(TEXT("Duplicate allocation blocked"),Plan.Ready);
    Plan=Build(Assignment,*Lead,0);
    Plan.Flights[0].Hours=.04;
    Plan.Schedule(30);
    TestFalse(TEXT("Low return reserve"),Plan.Ready);
    Wing->NavList().at(0)->SetSpeed(750);
    TestFalse(TEXT("Infeasible speed"),Build(Assignment,*Lead,0).Ready);
    Wing->NavList().at(0)->SetSpeed(500);
    Assignment.SetStoryMission(10);
    TestFalse(TEXT("Story mission protected"),CanApply(Assignment,Build(Assignment,*Lead,0)));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsTimingUI,"Starshatter.Operations.TimingUI",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsTimingUI::RunTest(const FString&)
{
    using namespace SSWPackage;
    TestEqual(TEXT("Clock rollover"),Clock(3599.6),FString(TEXT("T+01:00:00")));
    TestEqual(TEXT("Unavailable ETA"),Clock(-1.),FString(TEXT("--")));
    FPlan Plan;
    FFlight Lead;
    Lead.Name=TEXT("Alpha"); Lead.Attack=90; Lead.Ready=2; Lead.Arrival.Add(90.);
    Plan.Flights.Add(Lead);
    Plan.Schedule(30);
    const FString Preview=DescribePlan(Plan,false,false);
    TestTrue(TEXT("Preview includes rank restriction"),Preview.Contains(TEXT("qualified flight lead")));
    TestTrue(TEXT("Timed ETA includes hold"),Preview.Contains(TEXT("T+00:02:00")));
    TestTrue(TEXT("Preview pending"),DescribePlan(Plan,true,true).Contains(TEXT("SYNC")));
    TestTrue(TEXT("Read only"),DescribePlan(Plan,true,false).Contains(TEXT("locked")));
    Plan.Flights[0].Ready=0;
    Plan.Schedule();
    TestTrue(TEXT("Blocking reason shown"),DescribePlan(Plan,true,false).Contains(TEXT("Insufficient ready")));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SeekerAI.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsRetarget,"Starshatter.Operations.Retarget",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsRetarget::RunTest(const FString&)
{
    struct FTestShip : Ship {
        using Ship::Ship;
        void DestroyForTest() { life=0.; Notify(); }
    };
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
    SimRegion Region(nullptr,"Retarget",SimRegion::REAL_SPACE);
    FTestShip Launcher("Blue","",&Hull,1,0,nullptr,false);
    FTestShip Red("Red","",&Hull,2,0,nullptr,false);
    FTestShip Red2("Second","",&Hull,2,0,nullptr,false);
    FTestShip Friend("Friend","",&Hull,1,0,nullptr,false);
    FTestShip Behind("Behind","",&Hull,2,0,nullptr,false);
    Launcher.SetRegion(&Region);
    Red.SetRegion(&Region);
    WeaponDesign Round;
    Round.name="Smart"; Round.life=30.f; Round.damage=10000.f; Round.speed=5000.f;
    Round.guided=2; Round.primary=false; Round.probe=false; Round.drone=false;
    SimShot Smart(FVector::ZeroVector,Camera(),&Round,&Launcher);
    WeaponDesign Dumb;
    Dumb.name="Simple"; Dumb.life=30.f; Dumb.guided=1; Dumb.primary=false;
    SimShot Simple(FVector::ZeroVector,Camera(),&Dumb,&Launcher);
    auto Mark=[&](Ship& Contact,double Range) {
        Contact.SetRegion(&Region);
        Contact.MoveTo(Smart.GetLocation()+Smart.GetCam().vpn()*Range);
        auto* Track=new SimContact(&Contact,0.f,1.f);
        Track->UpdateTrack();
        Region.GetTrackList(1).append(Track);
    };
    Mark(Friend,500.); Mark(Behind,-650.); Mark(Red2,2000.);
    Smart.SetRegion(&Region); Simple.SetRegion(&Region);
    Smart.SeekTarget(&Red); Simple.SeekTarget(&Red);
    TestTrue(TEXT("Existing seeker assignment"),Smart.HasSeekerAssignment(&Red));
    TestTrue(TEXT("Contact eligible"),SSWSalvo::AuthorizeAISalvo(&Launcher,&Red2,&Round,true));
    TestTrue(TEXT("Visible hostile"),Launcher.FindContact(&Red2) && Launcher.FindContact(&Red2)->GetIFF(&Launcher)==2);
    TestTrue(TEXT("Ship measurement is at target"),Launcher.FindContact(&Red2) &&
        Launcher.FindContact(&Red2)->Location().Equals(Red2.GetLocation(),.01));
    SimContact Bearing(&Red2,1.f,0.f);
    Bearing.error=12500.;
    Bearing.loc=SimContact::BearingEstimate(Launcher.GetLocation(),Red2.GetLocation());
    const FVector Bin=Bearing.loc;
    Bearing.UpdateTrack();
    TestTrue(TEXT("Passive track stays in range bin"),Bearing.Location().Equals(Bin) && !Bearing.HasFix());
    Red.DestroyForTest();
    static_cast<SeekerAI*>(Smart.GetDirector())->FindObjective();
    static_cast<SeekerAI*>(Simple.GetDirector())->FindObjective();
    TestTrue(TEXT("Replacement ahead, hostile and identified"),Smart.HasSeekerAssignment(&Red2));
    TestFalse(TEXT("Simple pursuit cannot switch"),Simple.HasSeekerAssignment(&Red2));
    TestTrue(TEXT("Threat list updated"),Red2.GetThreatList().contains(&Smart));
    Smart.SeekTarget(nullptr); Simple.SeekTarget(nullptr);
    Region.GetTrackList(1).destroy();
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsMovingReport,"Starshatter.Operations.MovingReport",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsMovingReport::RunTest(const FString&)
{
    WeaponDesign Design;
    Design.name="Moving test"; Design.life=30.f; Design.speed=5000.f;
    SimShot Missile(FVector(500,700,900),Camera(),&Design,nullptr);
    Missile.SetVelocity(FVector(4500,25,0));
    SimContact Local(&Missile,0.f,1.f), Shared(&Missile,0.f,0.f);
    Local.UpdateTrack();
    Shared.Merge(&Local);
    TestTrue(TEXT("Position captured at scan"),Shared.Location().Equals(Missile.GetLocation(),.1));
    TestTrue(TEXT("Velocity sent to shared picture"),Shared.EstimatedVelocity().Equals(Missile.GetVelocity()));
    Missile.MoveTo(FVector(99999,0,0));
    Missile.SetVelocity(FVector(0,0,-1000));
    TestFalse(TEXT("Unobserved turn stays hidden"),Shared.EstimatedVelocity().Equals(Missile.GetVelocity()));
    TestFalse(TEXT("No live position leak"),Shared.Location().Equals(Missile.GetLocation(),.1));
    Local.UpdateTrack();
    TestTrue(TEXT("Next scan corrects position"),Local.Location().Equals(Missile.GetLocation(),.1));
    TestTrue(TEXT("Next scan corrects velocity"),Local.EstimatedVelocity().Equals(Missile.GetVelocity()));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsCarrierPriority,"Starshatter.Operations.CarrierPriority",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsCarrierPriority::RunTest(const FString&)
{
    using SSWEscort::DispatchPriority;
    const FVector Range(20000,0,0), Inbound(-500,0,0), Still=FVector::ZeroVector;
    const double Closing=DispatchPriority(Range,Inbound,false,false);
    const double Strike=DispatchPriority(Range,Still,false,true);
    TestTrue(TEXT("Defend carrier before distant strike"),Closing>Strike);
    TestTrue(TEXT("Confirmed attacker first"),DispatchPriority(Range,Still,true,false)>Closing);
    TestTrue(TEXT("Passing aircraft is lower priority"),DispatchPriority(Range,FVector(-500,500,0),false,false)<Strike);
    TestTrue(TEXT("Receding aircraft is lower priority"),DispatchPriority(Range,-Inbound,false,false)<Strike);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsSensorScheduling,"Starshatter.Operations.SensorScheduling",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsSensorScheduling::RunTest(const FString&)
{
    Sensor A,B;
    TestTrue(TEXT("Initial scan"),A.SweepDue(0,0,false));
    TestTrue(TEXT("Initial wing scan"),B.SweepDue(0,1,false));
    TestFalse(TEXT("Skip repeat scan"),A.SweepDue(70,0,false));
    TestTrue(TEXT("Stagger wingman"),B.SweepDue(70,1,false));
    TestTrue(TEXT("Next window"),A.SweepDue(100,0,false));
    TestFalse(TEXT("Wingman already scanned"),B.SweepDue(100,1,false));
    TestTrue(TEXT("Immediate combat scan"),B.SweepDue(101,1,true));
    TestTrue(TEXT("Time acceleration"),A.SweepDue(10000,0,false));
    TestTrue(TEXT("Before rollover"),A.SweepDue(MAX_uint32,0,false));
    TestTrue(TEXT("Clock rollover"),A.SweepDue(0,0,false));
    return true;
}
#endif
