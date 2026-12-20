#include "AudioMixerBlueprintLibrary.h"
#include "Drive.h"
#include "AgentCatalogSubsystem.h"
#include "MenuScreen.h"
#include "MissionBriefingDlg.h"
#include "MissionDebriefDlg.h"
#include "SSWGameInstance.h"
#include "SSWRuntimeSubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "OrionShipActor.h"
#include "FighterActor.h"
#include "Ship.h"
#include "Sim.h"

// Called only after the isolated-user and development probe checks.
static void RunOrionQualification()
{
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
        [Start=FPlatformTime::Seconds(), Committed=0., Active=0., BoardingReady=0., Approach=0., Last=-1, Phase=-1,
         Movie=FParse::Param(FCommandLine::Get(),TEXT("OrionMovie")), Exported=0., Launched=false, RouteStarted=false, Returning=false, Debrief=0., Boarded=false, Walking=false, WalkDone=false, Interacted=false](float) mutable
    {
        UWorld* W=GWorld;
        if (!W || W->WorldType!=EWorldType::Game || W->GetNetMode()!=NM_Standalone) return true;
        const double Now=FPlatformTime::Seconds();
        auto* PC=W->GetFirstPlayerController();
        auto* Game=Cast<USSWGameInstance>(W->GetGameInstance());
        if (!PC || !Game) return true;
        const int Sec=int(Now-Start);
        auto Shot=[Sec,Movie](const TCHAR* Name)
        {
            if (Movie) return;
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                FPaths::ProjectLogDir()/FString::Printf(TEXT("Sortie_%03d_%s.png"),Sec,Name)),true,false);
        };
        if (Sec>780 || (!Committed && Sec>90) || (Committed && !Active && Now-Committed>240.))
        {
            UE_LOG(LogTemp,Warning,TEXT("OrionSortie timed out at phase %d"),Phase);
            PC->ConsoleCommand(TEXT("quit"));
            return false;
        }
        if (!Committed)
        {
            if (Last==Sec) return true;
            Last=Sec;
            auto* Players=Game->GetSubsystem<UStarshatterPlayerSubsystem>();
            if (Sec<6 || !Players || !Players->HasLoaded()) return true;
            for (TObjectIterator<UMenuScreen> It; It; ++It)
            {
                if (It->GetWorld()!=W || !It->IsVisible()) continue;
                auto* Catalog=Game->GetSubsystem<UAgentCatalogSubsystem>();
                auto* Runtime=Game->GetSubsystem<USSWRuntimeSubsystem>();
                if (!Catalog || !Runtime) return true;
                Game->BeginTrainingTest();
                auto* Scenario=Catalog->GetMission(101);
                auto* Repo=Catalog->GetRepository(101);
                if (!Scenario || !Repo) return true;
                Runtime->SetGameMode(EGameMode::PREP);
                TGuardValue<bool> Skip(It->bSkipMissionPreparation,true);
                It->ShowStandaloneMissionDlg(Scenario,Repo);
                if (auto* Brief=Cast<UMissionBriefingDlg>(It->GetCurrentDialog()))
                {
                    Committed=Now;
                    UE_LOG(LogTemp,Display,TEXT("OrionSortie T1 committed"));
                    if (Movie)
                    {
                        UAudioMixerBlueprintLibrary::StartRecordingOutput(W,480);
                        UE_LOG(LogTemp,Display,TEXT("OrionMovie audio ticks=%lld"),FDateTime::UtcNow().GetTicks());
                    }
                    Brief->OnCommit();
                }
                break;
            }
            return true;
        }
        if (Last==Sec) return true;
        Last=Sec;
        if (Active)
        {
            for (TObjectIterator<UMissionDebriefDlg> It; It; ++It)
                if (It->GetWorld()==W && It->IsVisible() && It->GetCachedGeometry().GetLocalSize().X>0)
                {
                    if (!Debrief) Debrief=Now;
                    if (Now-Debrief>0.8) Shot(TEXT("Debrief"));
                    if (Now-Debrief>2.8 && Boarded && Launched && Returning)
                    {
                        if (Movie && !Exported)
                        {
                            UAudioMixerBlueprintLibrary::StopRecordingOutput(W,EAudioRecordingExportType::WavFile,
                                TEXT("audio"),FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()));
                            Exported=Now;
                        }
                        if (Movie && Now-Exported<6.) return true;
                        UE_LOG(LogTemp,Display,TEXT("OrionSortie debrief visible"));
                        PC->ConsoleCommand(TEXT("quit"));
                        return false;
                    }
                    return true;
                }
        }
        Sim* S=Sim::GetSim();
        Ship* Pilot=S ? S->GetPlayerShip() : nullptr;
        if (!Pilot) return true;
        auto* Orion=Pilot->GetCarrier() ? Cast<AOrionShipActor>(Pilot->GetCarrier()->GetNativePresentation()) : nullptr;
        auto* Aircraft=Cast<AFighterActor>(Pilot->GetNativePresentation());
        auto* P=Cast<AStarshatterWarsCharacter>(PC->GetPawn());
        const int Current=int(Pilot->GetFlightPhase());
        if (RouteStarted || Pilot->IsAutoLandEngaged())
            UE_LOG(LogTemp,Display,TEXT("OrionControl sec=%d phase=%d speed=%.2f throttle=%.2f demand=%.2f boost=%d spooled=%d force=%.2f mass=%.2f drag=%.4f"),
                Sec,Current,Pilot->GetVelocity().Size(),Pilot->GetThrottle(),Pilot->GetThrottleRequest(),
                Pilot->GetAugmenter(),Pilot->GetMainDrive() && Pilot->GetMainDrive()->IsAugmenterOn(),Pilot->Physical::GetThrust(),Pilot->GetMass(),Pilot->GetDrag());
        if (Phase!=Current || Sec%5==0 || Pilot->GetFlightPhase()==EOPSMode::DOCKING)
        {
            UE_LOG(LogTemp,Display,TEXT("OrionSortie t=%d phase=%d walker=%d await=%d ready=%d inbound=%d auto=%d docked=%d loc=%s"),
                Sec,Current,!!P,Orion && Orion->IsAwaitingFighterBoarding(*Pilot),S->CanRequestPlayerCarrierLaunch(),
                Pilot->GetInbound()!=nullptr,Pilot->IsAutoLandEngaged(),S->HasPlayerDocked(),*Pilot->GetLocation().ToCompactString());
            Shot(*FString::Printf(TEXT("Phase%d"),Current));
            Phase=Current;
        }
        if (!Boarded && P && Orion && Aircraft && Aircraft->HasReadyLadder() && Orion->IsAwaitingFighterBoarding(*Pilot) && Now-Committed>36. && PC->GetViewTarget()==P && !PC->IsMoveInputIgnored())
        {
            // Capture enough continuous ready-room footage for the original
            // briefing soundtrack, regardless of time spent warming assets.
            if (Movie && FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_ORION_MOVIE_ROOM_HOLD")) == TEXT("1"))
            {
                if (!BoardingReady) BoardingReady = Now;
                if (Now - BoardingReady < 13.) return true;
            }
            const FTransform Ladder=Aircraft->GetBoardingLadderAnchor();
            if (!Approach)
            {
                auto* M=P->FindComponentByClass<UOrionMoverComponent>();
                if (!M) return true;
                auto E=MakeShared<FTeleportEffect>();
                E->TargetLocation=Ladder.GetLocation()-Ladder.GetUnitAxis(EAxis::X)*185.+
                    FVector::UpVector*(P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+5.);
                E->bUseActorRotation=false;
                E->TargetRotation=Ladder.Rotator();
                M->QueueInstantMovementEffect(E);
                PC->SetControlRotation(Ladder.Rotator());
                Approach=Now;
            }
            if (Now-Approach>=2. && !Walking && !WalkDone)
            {
                PC->InputKey(FInputKeyEventArgs(nullptr,FInputDeviceId::CreateFromInternalId(0),EKeys::W,IE_Pressed,1.f,false,FPlatformTime::Cycles64()));
                Walking=true;
                Shot(TEXT("Ladder"));
            }
            if (Now-Approach>5. && !Interacted)
            {
                Interacted=true;
                PC->InputKey(FInputKeyEventArgs(nullptr,FInputDeviceId::CreateFromInternalId(0),EKeys::E,IE_Pressed,1.f,false,FPlatformTime::Cycles64()));
                PC->InputKey(FInputKeyEventArgs(nullptr,FInputDeviceId::CreateFromInternalId(0),EKeys::E,IE_Released,0.f,false,FPlatformTime::Cycles64()));
            }
            if (P->GetActivePoseAction()==TEXT("BoardFighter")) Shot(TEXT("Climb"));
            UE_LOG(LogTemp,Display,TEXT("OrionSortie ladder delta=%s"),*(P->GetActorLocation()-Ladder.GetLocation()).ToCompactString());
        }
        if (Walking && (Now-Approach>4. || !P || P->HasBoardedOrionFighter()))
        {
            WalkDone=true;
            Walking=false;
            PC->InputKey(FInputKeyEventArgs(nullptr,FInputDeviceId::CreateFromInternalId(0),EKeys::W,IE_Released,0.f,false,FPlatformTime::Cycles64()));
        }
        if (!Boarded && Approach && Orion && !Orion->IsAwaitingFighterBoarding(*Pilot))
        {
            Boarded=true;
            Walking=false;
            UE_LOG(LogTemp,Display,TEXT("OrionSortie boarding complete"));
            Shot(TEXT("Boarded"));
        }
        if (Boarded && !Launched && S->CanRequestPlayerCarrierLaunch())
        {
            Launched=S->RequestPlayerCarrierLaunch();
            UE_LOG(LogTemp,Display,TEXT("OrionSortie launch accepted=%d"),Launched);
        }
        if (!Active && Pilot->GetFlightPhase()==EOPSMode::ACTIVE && Pilot->GetRegion()) Active=Now;
        // A website capture ends after clearing the catapult. Keep this
        // separate from the full qualification test and its debrief check.
        if (Movie && Boarded && Launched && Active && Now-Active>6. &&
            FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_ORION_LAUNCH_ONLY")) == TEXT("1"))
        {
            if (!Exported)
            {
                UAudioMixerBlueprintLibrary::StopRecordingOutput(W,EAudioRecordingExportType::WavFile,
                    TEXT("audio"),FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()));
                Exported=Now;
            }
            if (Now-Exported<6.) return true;
            UE_LOG(LogTemp,Display,TEXT("OrionSortie launch capture complete"));
            PC->ConsoleCommand(TEXT("quit"));
            return false;
        }
        // Fly the authored route. An immediate autoland request intentionally
        // bypasses vector legs, so let NavSystem hand off at the RTB marker.
        if (Active && Now-Active>3. && !RouteStarted && Pilot->GetNextNavPoint())
        {
            Pilot->SetAutoNav(true);
            RouteStarted=Pilot->IsAutoNavEngaged();
            UE_LOG(LogTemp,Display,TEXT("OrionSortie AutoNav=%d first=%d"),RouteStarted,
                Pilot->GetNavIndex(Pilot->GetNextNavPoint()));
        }
        if (RouteStarted && Pilot->IsAutoLandEngaged()) Returning=true;
        return true;
    }),.1f);
}
