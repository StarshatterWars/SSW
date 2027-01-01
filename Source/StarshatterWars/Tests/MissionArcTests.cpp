#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "MissionArcRules.h"
#include "AgentAI.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShortMissionArcTest,"Starshatter.Agents.ShortArcProgressionAndPersistence",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FShortMissionArcTest::RunTest(const FString&)
{
    FString Json; FMissionArcCatalog Catalog; FText Error;
    if(!TestTrue(TEXT("Authored arc JSON is staged"),FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("GameData/Agents/mission_arcs.json"))))) return false;
    if(!TestTrue(TEXT("Authored arcs validate"),Catalog.LoadJson(Json,Error)))return false;
    TestEqual(TEXT("Regional, faction and Endgame arcs"),Catalog.GetArcs().Num(),14);
    for(int32 Id : {910064,910065})
    {
        const auto None=[](int32){return false;};
        const auto Recon=[Id](int32 M){return M==Id+2;};
        const auto Both=[Id](int32 M){return M==Id+2 || M==Id+4;};
        TestTrue(TEXT("Reconnaissance opens first"),Catalog.Requirement(Id+2,None).IsEmpty());
        TestFalse(TEXT("Escort waits for reconnaissance"),Catalog.Requirement(Id+4,None).IsEmpty());
        TestTrue(TEXT("Reconnaissance unlocks escort"),Catalog.Requirement(Id+4,Recon).IsEmpty());
        TestFalse(TEXT("Strike waits for escort"),Catalog.Requirement(Id,Recon).IsEmpty());
        TestTrue(TEXT("Both victories unlock Endgame"),Catalog.Requirement(Id,Both).IsEmpty());

        // Exercise the real offer journal across a failed attempt and a fresh agent instance.
        const FName Cadet(TEXT("Endgame QA"));
        const FName Issuer(Id==910064 ? TEXT("EndgameOrion") : TEXT("EndgameDragon"));
        FString Journal;
        for (const int32 Step : {Id+2, Id+4, Id})
        {
            AgentAI Desk;
            if (!Journal.IsEmpty() && !TestTrue(TEXT("Restore prior victories"),Desk.RestoreJournal(Journal))) return false;
            const int32 Offer[]={Step};
            if (!TestNotNull(TEXT("Next operation offered"),Desk.Request(Cadet,Offer,Issuer))) return false;
            TestTrue(TEXT("Accept operation"),Desk.Accept(Cadet,Step));
            TestTrue(TEXT("Launch operation"),Desk.Start(Cadet,Step));
            TestTrue(TEXT("Settle failure"),Desk.Resolve(Cadet,Step,false));
            AgentAI Retry;
            if (!TestTrue(TEXT("Restore after failure"),Retry.RestoreJournal(Desk.SaveJournal()))) return false;
            TestFalse(TEXT("Loss never counts as a victory"),Retry.IsCompleted(Cadet,Step));
            if (Step!=Id) TestFalse(TEXT("Next operation stays locked"),Retry.ArcRequirement(Cadet,Step==Id+2?Id+4:Id).IsEmpty());
            if (!TestNotNull(TEXT("Replay failed operation"),Retry.Request(Cadet,Offer,Issuer,true))) return false;
            TestTrue(TEXT("Accept replay"),Retry.Accept(Cadet,Step));
            TestTrue(TEXT("Launch replay"),Retry.Start(Cadet,Step));
            TestTrue(TEXT("Complete replay"),Retry.Resolve(Cadet,Step,true));
            TestFalse(TEXT("Duplicate debrief rejected"),Retry.Resolve(Cadet,Step,true));
            Journal=Retry.SaveJournal();
        }
        // Optional two-process check. No access to a player's save slot.
        const FString Fixture = FPaths::ProjectSavedDir()/TEXT("Automation")/FString::Printf(TEXT("Endgame-%d.json"),Id);
        if (FParse::Param(FCommandLine::Get(),TEXT("SSWWriteArcFixture")))
        {
            if (!TestTrue(TEXT("Persist isolated agent journal"),FFileHelper::SaveStringToFile(Journal,*Fixture))) return false;
        }
        else if (FParse::Param(FCommandLine::Get(),TEXT("SSWReadArcFixture")))
        {
            Journal.Reset();
            if (!TestTrue(TEXT("Read previous process journal"),FFileHelper::LoadFileToString(Journal,*Fixture))) return false;
        }
        AgentAI Reloaded;
        TestTrue(TEXT("Restore completed arc"),Reloaded.RestoreJournal(Journal));
        for(const int32 Step : {Id+2,Id+4,Id})
            TestTrue(TEXT("Victory survives journal reload"),Reloaded.IsCompleted(Cadet,Step));
        TestFalse(TEXT("Other navy remains untouched"),Reloaded.IsCompleted(Cadet,Id==910064?910065:910064));
    }
    constexpr int32 First=910017, Second=910015, Third=910016;
    const FName Pilot(TEXT("Arc Test Pilot")); AgentAI Agent;
    TestTrue(TEXT("T1 retains its own progression"),Agent.ArcRequirement(Pilot,101).IsEmpty());
    const int32 Future[]={Second,Third};
    TestNull(TEXT("Future steps cannot be offered"),Agent.Request(Pilot,Future,TEXT("JanekTraffic")));
    TestFalse(TEXT("Locked step explains its prerequisite"),Agent.ArcRequirement(Pilot,Second).IsEmpty());
    const int32 Start[]={First};
    TestNotNull(TEXT("First step can be offered"),Agent.Request(Pilot,Start,TEXT("JanekFleet")));
    TestTrue(TEXT("First step can be accepted"),Agent.Accept(Pilot,First));
    TestFalse(TEXT("Accept is idempotent against duplicate queues"),Agent.Accept(Pilot,First));
    Agent.Start(Pilot,First); Agent.Resolve(Pilot,First,false);
    TestFalse(TEXT("Failure does not unlock the next step"),Agent.ArcRequirement(Pilot,Second).IsEmpty());
    Agent.Request(Pilot,Start,TEXT("JanekFleet"),true); Agent.Accept(Pilot,First); Agent.Start(Pilot,First);
    TestTrue(TEXT("Success records the first step"),Agent.Resolve(Pilot,First,true));
    TestFalse(TEXT("Duplicate results cannot settle twice"),Agent.Resolve(Pilot,First,true));
    TestTrue(TEXT("Second step unlocks after successful result"),Agent.ArcRequirement(Pilot,Second).IsEmpty());
    TestFalse(TEXT("Third step still requires second"),Agent.ArcRequirement(Pilot,Third).IsEmpty());
    AgentAI Restored;
    TestTrue(TEXT("Arc progress uses the existing saved journal"),Restored.RestoreJournal(Agent.SaveJournal()));
    TestTrue(TEXT("Previous success survives restart"),Restored.IsCompleted(Pilot,First));
    TestTrue(TEXT("Next step stays unlocked after restart"),Restored.ArcRequirement(Pilot,Second).IsEmpty());
    TestNotNull(TEXT("Next agent can offer the unlocked step"),Restored.Request(Pilot,Future,TEXT("JanekTraffic")));
    Restored.Accept(Pilot,Second); Restored.Start(Pilot,Second); Restored.Interrupt(Pilot,Second);
    TestTrue(TEXT("Interruption requeues the same step"),Restored.GetQueue(Pilot)[0].State==AgentAI::EState::Accepted);
    Restored.Start(Pilot,Second); Restored.Resolve(Pilot,Second,true);
    TestTrue(TEXT("Final step unlocks in order despite nonascending IDs"),Restored.ArcRequirement(Pilot,Third).IsEmpty());
    const int32 Finish[]={Third};
    Restored.Request(Pilot,Finish,TEXT("JanekMaterials")); Restored.Accept(Pilot,Third); Restored.Start(Pilot,Third); Restored.Resolve(Pilot,Third,true);
    const auto Done=Catalog.Evaluate(Third,[&](int32 Id){return Restored.IsCompleted(Pilot,Id);});
    TestEqual(TEXT("All three steps complete"),Done.Completed,3);
    TestEqual(TEXT("Complete arc has no next step"),Done.Current,INDEX_NONE);
    TestNull(TEXT("Completed arcs do not offer repeat rewards"),Restored.Request(Pilot,Start,TEXT("JanekFleet"),true));
    AgentAI Migrated;
    const auto History=[](int32 Id){return Id==First;};
    TestNotNull(TEXT("Preexisting saved mission history unlocks the next offer"),Migrated.Request(Pilot,Future,TEXT("JanekTraffic"),true,History));
    TestTrue(TEXT("History-only prerequisite remains valid on acceptance"),Migrated.Accept(Pilot,Second,History));
    TestTrue(TEXT("Description includes agent handoff and current step"),Migrated.ArcStatus(Pilot,Second,History).ToString().Contains(TEXT("CURRENT:")));
    const int32 Before=Catalog.GetArcs().Num();
    FString Duplicate=Json;
    Duplicate.ReplaceInline(TEXT("910015"),TEXT("910017"));
    TestFalse(TEXT("Duplicate mission in arc data rejected atomically"),Catalog.LoadJson(Duplicate,Error));
    TestEqual(TEXT("Bad catalog cannot erase valid arcs"),Catalog.GetArcs().Num(),Before);
    return true;
}
#endif
