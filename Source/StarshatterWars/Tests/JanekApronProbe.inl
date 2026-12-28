#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
#include "../Actors/JanekStationShipActor.h"
#include "AirfieldATIS.h"
#include "../Display/MenuDlg.h"
#include "../Mission/MissionBriefingDlg.h"
#include "../System/SSWRuntimeSubsystem.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "WeatherController.h"
#include "Engine/LocalPlayer.h"
#include "../StarshatterWarsCharacter.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/CapsuleComponent.h"
TSharedPtr<SWidget> JanekConditionLayers(ULocalPlayer* Player,int32 Step);
#include "../Util/PerformanceCapture.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"
#include "RenderTimer.h"
#include "Sim.h"
#include "Ship.h"
#include "FlightDeck.h"
#include "RadioTraffic.h"
#include "RadioMessage.h"
#include "SSWGameInstance.h"
#include "PlayerCharacter.h"
#include "../Mission/FreeFlightAssignment.h"

// Isolated launcher QA. Follow the live station coordinate frame even if the
// terrain origin shifts. Keep captures and travel between stops out of timing.
static FAutoConsoleCommand JanekWalkCommand(TEXT("Janek.ApronWalk"),TEXT("Janek apron survey"),
    FConsoleCommandDelegate::CreateLambda([]
    {
        FString User;
        if (!FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")) ||
            !FParse::Value(FCommandLine::Get(),TEXT("UserDir="),User) || !User.EndsWith(TEXT("IsolatedUser"))) return;
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [Walker=TWeakObjectPtr<AStarshatterWarsCharacter>{}, LastLog=0., Hold=0., Panel=TSharedPtr<SWidget>{}, Condition=0, Menu=0., Start=0., Previous=0., Ramp=0., Transition=FString(TEXT("ms\n")), Leg=0, NextRadio=0., Returning=false, Shot=false, Frame=TWeakObjectPtr<UInstancedStaticMeshComponent>{},
             Camera=TWeakObjectPtr<ACameraActor>{}, Samples=FString(TEXT("stop,ms,game_ms,render_ms,gpu_ms,render_wait_ms,rhi_ms,present_ms\n"))](float) mutable
        {
            UWorld* W=GWorld;
            if (!W || W->WorldType!=EWorldType::Game || W->GetNetMode()!=NM_Standalone) return true;
            auto* PC=W->GetFirstPlayerController();
            if (!PC || !W->GetGameViewport() || !W->GetGameViewport()->Viewport) return true;
            const double Now=FPlatformTime::Seconds();
            if (Menu>=0.)
            {
                for (TObjectIterator<UMenuDlg> It;It;++It)
                {
                    if (It->GetWorld()!=W || !It->IsInViewport() || !It->IsVisible()) continue;
                    if (!Menu) Menu=Now;
                    if (Now-Menu<3.) break;
                    auto* Players=W->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
                    if (!Players) break;
                    auto& Pilot=Players->GetMutablePlayerInfo();
                    Pilot.Campaign=1;
                    Pilot.Empire=int32(EEMPIRE_NAME::Terellian);
                    Pilot.MarkMissionCompleted(1,103);
                    Menu=-1.;
                    UE_LOG(LogTemp,Display,TEXT("JanekWalk entering surface free flight"));
                    It->ProcessEvent(It->FindFunctionChecked(TEXT("OnStart")),nullptr);
                    break;
                }
                return true;
            }
            if (JanekOperations::ProbeDesign())
            {
                auto* S=Sim::GetSim();
                auto* Player=S ? S->GetPlayerShip() : nullptr;
                if (!Previous) Previous=Now;
                // Slow cold loads can consume the entire taxi budget. Give asset
                // loading its own deadline, then bound each observed phase.
                if (Now-Previous>(Leg==0 ? 300. : Start>0. ? 420. : 155.))
                {
                    UE_LOG(LogTemp,Error,TEXT("JanekDeparture timed out"));
                    FPlatformMisc::RequestExit(false);
                    return false;
                }
                if (!Player) return true;
                if (auto* Base=Player->GetCarrier() ? Cast<AJanekStationShipActor>(Player->GetCarrier()->GetNativePresentation()) : nullptr)
                {
                    if (Leg==0)
                    {
                        if (auto* Character=PlayerCharacter::GetCurrentPlayer())
                        {
                            auto& State=W->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>()->GetMutablePlayerInfo();
                            for (int Lesson=101;Lesson<=104;++Lesson) State.MarkMissionCompleted(1,Lesson);
                            Character->CompleteFlightTraining();
                            auto& Journal=CastChecked<USSWGameInstance>(W->GetGameInstance())->GetTrainingAgent();
                            const auto Key=AgentAI::PilotKey(*Character);
                            Journal.QueueFreeFlight(Key,FName(TEXT("Janek")));
                            Journal.Start(Key,FreeFlightAssignment::Id);
                            UE_LOG(LogTemp,Display,TEXT("JanekDeparture pilot clearance=%d"),S->CanRequestPlayerCarrierLaunch());
                        }
                    }
                    const FString Prompt=Base->DeparturePrompt(*Player);
                    const int32 Step=Prompt.StartsWith(TEXT("SHELTER")) ? 1 : Prompt.Contains(TEXT("Towing")) ? 2 :
                        Prompt.StartsWith(TEXT("APRON")) ? 3 : Prompt.StartsWith(TEXT("AUTO TAXI")) ? 4 :
                        Prompt.StartsWith(TEXT("HOLD SHORT")) ? 5 : Prompt.StartsWith(TEXT("TAXI IN")) ? 6 :
                        Prompt.StartsWith(TEXT("PICKUP")) ? 7 : Prompt.StartsWith(TEXT("PUSHBACK")) ? 8 :
                        Prompt.StartsWith(TEXT("PARKED")) ? 9 : 0;
                    if (Step>Leg)
                    {
                        Previous=Now;
                        if ((Step==1 || Step==5 || Step==9) && Player->GetRegion() && Player->GetRegion()->GetTerrain())
                        {
                            const auto Report=AirfieldATIS::Observe(*Player->GetRegion()->GetTerrain(),Player->GetCarrier()->GetLocation());
                            UE_LOG(LogTemp,Display,TEXT("[AirfieldATIS] %hs phase=%d %s"),Player->GetCarrier()->GetName(),Step,*FString::Join(Report,TEXT(" | ")));
                        }
                        Leg=Step;
                        Ramp=Now;
                    }
                    if (Step && Ramp>0. && Now-Ramp>(Step==6 ? 3. : .55) && !FScreenshotRequest::IsScreenshotRequested())
                    {
                        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                            FString::Printf(TEXT("Departure_%d.png"),Step)),true,false);
                        Ramp=0.;
                    }
                }
                if (Player->GetFlightPhase()==EOPSMode::TAKEOFF || Player->GetFlightPhase()==EOPSMode::LAUNCH)
                {
                    if (!Start) { Start=Now; Previous=Now; }
                }
                if (Start>0. && Now-Start>5.)
                {
                    if (!Returning && Player->CanAutoLand())
                    {
                        Returning=Player->SetAutoLand(true);
                        UE_LOG(LogTemp,Display,TEXT("SurfaceCircuit autoland accepted=%d"),Returning);
                    }
                    else if (!Returning && Now>=NextRadio && Player->GetFlightPhase()==EOPSMode::ACTIVE)
                    {
                        NextRadio=Now+10.;
                        auto* Arrival=Player->GetInbound();
                        auto* Home=Player->GetController();
                        if (!Home) Home=Player->GetCarrier();
                        if (Home && Home->IsGroundUnit())
                        {
                            const auto Call=Arrival ? RadioMessageAction::REQUEST_LANDING_CLEARANCE : RadioMessageAction::CALL_INBOUND;
                            UE_LOG(LogTemp,Display,TEXT("SurfaceCircuit station=%hs inbound=%d cleared=%d"),Home->GetName(),Arrival!=nullptr,Arrival && Arrival->Cleared());
                            RadioTraffic::Transmit(new RadioMessage(Home,Player,Call));
                        }
                        else UE_LOG(LogTemp,Warning,TEXT("SurfaceCircuit no ground controller"));
                    }
                    if (Returning && Leg>=6) Start=-1.;
                }
                // Free Flight can restage in the same simulation tick as NotifyPlayerDocked.
                if (Start<0. && (Player->GetFlightPhase()==EOPSMode::DOCKED || Player->GetFlightPhase()==EOPSMode::ALERT))
                {
                    if (Leg!=9) { UE_LOG(LogTemp,Error,TEXT("JanekDeparture premature recovery step=%d"),Leg); }
                    else { UE_LOG(LogTemp,Display,TEXT("JanekDeparture verified parked design=%hs"),Player->DesignName()); }
                    FPlatformMisc::RequestExit(false);
                    return false;
                }
                return true;
            }
            if (!Frame.IsValid())
            {
                for (TActorIterator<AJanekStationShipActor> It(W);It;++It)
                {
                    auto Parts=It->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("JanekAirbaseBuildings"));
                    if (Parts.IsEmpty()) continue;
                    Frame=Cast<UInstancedStaticMeshComponent>(Parts[0]);
                    UE_LOG(LogTemp,Display,TEXT("JanekWalk groups=%d viewport=%s"),Parts.Num(),*W->GetGameViewport()->Viewport->GetSizeXY().ToString());
                    break;
                }
                if (!Frame.IsValid()) return true;
            }
            if (!Camera.IsValid())
            {
                // The survey overrides the camera cache. Wait for normal flight
                // camera stabilisation and the loading fade before doing so.
                for (TObjectIterator<UMissionBriefingDlg> It; It; ++It)
                    if (It->GetWorld()==W && It->IsMissionSceneCovered()) return true;
                auto* Runtime=W->GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
                if (!Runtime) return true;
                Runtime->SetPaused(false);
                Camera=W->SpawnActor<ACameraActor>();
                if (!Camera.IsValid()) return true;
                Camera->GetCameraComponent()->SetFieldOfView(78.f);
                // Mission flight updates its own view target during actor tick.
                W->GetGameViewport()->OnBeginDraw().AddWeakLambda(Camera.Get(),[View=Camera]()
                {
                    if (!View.IsValid() || !View->GetWorld()) return;
                    auto* Controller=View->GetWorld()->GetFirstPlayerController();
                    if (!Controller || !Controller->PlayerCameraManager) return;
                    FMinimalViewInfo POV;
                    View->GetCameraComponent()->GetCameraView(0.f,POV);
                    POV.PerspectiveNearClipPlane=.05f;
                    Controller->PlayerCameraManager->SetCameraCachePOV(POV);
                });
            }
            static const bool RainWalk=FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_JANEK_RAIN_WALK"))==TEXT("1");
            if (RainWalk)
            {
                auto* Weather=W->GetSubsystem<UWeatherController>();
                auto* Runtime=W->GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
                if (!Weather || !Runtime) return true;
                const FTransform Basis=Frame->GetComponentTransform();
                const double Units=Basis.GetScale3D().GetAbsMax()*100.;
                const FVector Forward=-Basis.GetUnitAxis(EAxis::X);
                if (!Start)
                {
                    PC->ConsoleCommand(TEXT("t.MaxFPS 24"));
                    Start=Now;
                    auto* Class=LoadClass<AStarshatterWarsCharacter>(nullptr,TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C"));
                    if (!Class) { PC->ConsoleCommand(TEXT("quit")); return false; }
                    FActorSpawnParameters Params;
                    Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                    const FTransform Pose(Forward.Rotation(),Basis.TransformPosition(FVector(-16500,-21200,320)),FVector(Units/100.));
                    Walker=W->SpawnActor<AStarshatterWarsCharacter>(Class,Pose,Params);
                    if (!Walker.IsValid()) { PC->ConsoleCommand(TEXT("quit")); return false; }
                    PC->Possess(Walker.Get());
                    PC->SetControlRotation(Forward.Rotation());
                    auto* Motion=Walker->GetCharacterMovement();
                    Motion->MaxStepHeight=.35*Units;
                    Motion->GravityScale=Units/100.;
                    Motion->SetMovementMode(MOVE_Walking);
                    UE_LOG(LogTemp,Display,TEXT("RainWalk spawned %s units %.3f"),*Walker->GetName(),Units);
                }
                if (!Walker.IsValid() || PC->GetPawn()!=Walker.Get() || Now-Start>55.)
                {
                    UE_LOG(LogTemp,Warning,TEXT("RainWalk failed at step %d"),Leg);
                    PC->ConsoleCommand(TEXT("quit")); return false;
                }
                auto* Pilot=Walker.Get();
                auto* Motion=Pilot->GetCharacterMovement();
                const FVector Pos=Pilot->GetActorLocation();
                const FVector Feet=Basis.InverseTransformPosition(Pos)/100.;
                const FVector Eye=Pos-Forward*2.8*Units+FVector::UpVector*.82*Units;
                Camera->SetActorLocationAndRotation(Eye,(Forward-FVector::UpVector*.12).Rotation());
                Weather->ProbeEye=Eye;
                const auto Zone=Weather->At(Pos);
                const auto* Climate=Runtime->GetActiveGroundClimate();
                const float Wet=Climate ? Climate->RainExposure() : -1.f;
                const bool Walking=Motion->IsMovingOnGround();
                if (Now-LastLog>.5)
                {
                    LastLog=Now;
                    UE_LOG(LogTemp,Display,TEXT("RainWalk step=%d local=%s ground=%d base=%s area=%s cover=%d eye=%d rain=%.2f"),
                        Leg,*Feet.ToString(),Walking,*GetNameSafe(Pilot->GetMovementBase()),*Zone.Area.ToString(),Zone.bSheltered,Weather->At(Eye).bSheltered,Wet);
                }
                if (Shot)
                {
                    if (FScreenshotRequest::IsScreenshotRequested()) return true;
                    Shot=false; Hold=0.;
                    if (++Leg==3)
                    {
                        UE_LOG(LogTemp,Display,TEXT("RainWalk complete"));
                        PC->ConsoleCommand(TEXT("quit")); return false;
                    }
                }
                const bool Inside=Leg==1;
                const bool AtMark=Leg==0 || (Inside ? Feet.X<=-179. : Feet.X>=-166.);
                if (!AtMark)
                {
                    Motion->MinAnalogWalkSpeed=0.f;
                    const float Input=FMath::Min(1.f,float(1.6*Units)/FMath::Max(Motion->GetMaxSpeed(),.1f));
                    Pilot->AddMovementInput(Inside ? Forward : -Forward,Input,true);
                    Hold=0.;
                }
                else if (Walking && Zone.bSheltered==Inside && Weather->At(Eye).bSheltered==Inside &&
                         (Inside ? Wet==0.f : Wet>0.f))
                {
                    if (!Hold) Hold=Now;
                    if (Now-Hold>3.)
                    {
                        Shot=true;
                        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                            FString::Printf(TEXT("RainWalk_%d.png"),Leg)),true,false);
                    }
                }
                else Hold=0.;
                return true;
            }
            struct FStop {const TCHAR* Name; FVector From,To,Look;};
            static const FStop Stops[]={
                {TEXT("Tower"),{-4,34,1.72},{6,34,1.72},{3,66,11}},
                {TEXT("Generators"),{28,10,1.72},{39,10,1.72},{40,6,1.45}},
                {TEXT("Control"),{51,10,1.72},{62,10,1.72},{65,10,1.35}},
                {TEXT("Exit"),{62,10,1.72},{51,10,1.72},{36,10,1.6}},
                {TEXT("Freight"),{38,-83,1.72},{38,-71,1.72},{44,-72,1.2}},
                {TEXT("Apron"),{18,29,1.72},{28,29,1.72},{40,10,2}},
                {TEXT("HeavyHangar"),{-4,-73,1.72},{-16,-73,1.72},{-31,-75,3}},
                {TEXT("LightHangar"),{-4,-22,1.72},{-16,-22,1.72},{-28,-22,3}},
                {TEXT("LargeShelter"),{-166,-212,1.72},{-182,-212,1.72},{-250,-212,9}},
                {TEXT("ReadyRoom"),{-194,-168,1.72},{-194,-159,1.72},{-197,-153,1.35}},
                {TEXT("RepairBay"),{-224,-170,1.72},{-224,-155,1.72},{-224,-125,2.5}},
                {TEXT("GroundCrew"),{-177,-176,1.72},{-171,-170,1.72},{-167,-166,1.25}}
            };
            // Keep the full walking distance at a single stop, including shelter transitions.
            static const int32 SingleStop=[]()
            {
                int32 Index=-1;
                FParse::Value(FCommandLine::Get(),TEXT("JanekStop="),Index);
                return Index>=0 && Index<int32(UE_ARRAY_COUNT(Stops)) ? Index : -1;
            }();
            if (!Start)
            {
                if (SingleStop>=0) Leg=SingleStop;
                Start=Now;
            }
            const auto& Stop=Stops[Leg];
            const double T=Now-Start-(Leg==0 || SingleStop>=0 ? 6. : 2.);
            // Bring the limiter up during the stationary pre-roll. Keep the
            // transition for diagnosis without changing the timed walk.
            if (SingleStop>=0 && T>=-.75 && !Previous)
            {
                if (!Ramp) PC->ConsoleCommand(TEXT("t.MaxFPS 72"));
                else Transition+=FString::Printf(TEXT("%.5f\n"),(Now-Ramp)*1000.);
                Ramp=Now;
            }
            if (SingleStop>=0 && T>=0. && !Previous)
            {
                Previous=Now;
                return true;
            }
            static const bool Conditions=FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_JANEK_CONDITIONS"))==TEXT("1");
            constexpr double WalkSeconds=7.;
            const FVector Eye=Conditions ? Stop.To : FMath::Lerp(Stop.From,Stop.To,FMath::Clamp(T/WalkSeconds,0.,1.));
            const auto& Basis=Frame->GetComponentTransform();
            Camera->SetActorLocationAndRotation(Basis.TransformPosition(Eye*100.),FRotationMatrix::MakeFromXZ(
                Basis.TransformVectorNoScale(Stop.Look-Eye),Basis.GetUnitAxis(EAxis::Z)).Rotator());
            if (auto* WeatherSystem=W->GetSubsystem<UWeatherController>())
                WeatherSystem->ProbeEye=Camera->GetActorLocation();

            if (Conditions)
            {
                auto* Local=PC->GetLocalPlayer();
                if (!Local || !Local->ViewportClient || T<0.) return true;
                static const TCHAR* Names[]={TEXT("Clear"),TEXT("Rain"),TEXT("Sheltered"),TEXT("Cold"),TEXT("Heat"),TEXT("Illness")};
                if (!Panel)
                {
                    Panel=JanekConditionLayers(Local,Condition);
                    if (!Panel) { PC->ConsoleCommand(TEXT("quit")); return false; }
                    Previous=Now;
                }
                if (!Shot && Now-Previous>=2.)
                {
                    Shot=true;
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                        FString::Printf(TEXT("Janek_%s.png"),Names[Condition])),true,false);
                }
                else if (Shot && !FScreenshotRequest::IsScreenshotRequested())
                {
                    Local->ViewportClient->RemoveViewportWidgetForPlayer(Local,Panel.ToSharedRef());
                    Panel.Reset();
                    Shot=false;
                    if (++Condition==UE_ARRAY_COUNT(Names))
                    {
                        UE_LOG(LogTemp,Display,TEXT("Janek conditions complete"));
                        PC->ConsoleCommand(TEXT("quit"));
                        return false;
                    }
                }
                return true;
            }
            if (T>=0. && !Shot)
            {
                if (Previous)
                {
                    const auto Timings=SSWPerformanceCapture::ReadFrameTimings();
                    Samples+=FString::Printf(TEXT("%s,%.5f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n"),Stop.Name,(Now-Previous)*1000.,
                        Timings.GameMs,Timings.RenderMs,Timings.GpuMs,
                        FPlatformTime::ToMilliseconds(GRenderThreadWaitTime),FPlatformTime::ToMilliseconds(GRHIThreadTime),
                        FPlatformTime::ToMilliseconds(GSwapBufferTime));
                }
                Previous=Now;
                if (T>=WalkSeconds)
                {
                    Shot=true;
                    if (SingleStop>=0)
                        FFileHelper::SaveStringToFile(Transition,*(FPaths::ProjectLogDir()/TEXT("JanekRamp.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                    if (SingleStop>=0) PC->ConsoleCommand(TEXT("t.MaxFPS 15"));
                    FFileHelper::SaveStringToFile(Samples,*(FPaths::ProjectLogDir()/TEXT("JanekWalk.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                    UE_LOG(LogTemp,Display,TEXT("JanekWalk measured %s at %s"),Stop.Name,*Camera->GetActorLocation().ToString());
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                        FString::Printf(TEXT("Janek_%s.png"),Stop.Name)),false,false);
                }
            }
            if (T>=WalkSeconds+1. && Shot && !FScreenshotRequest::IsScreenshotRequested())
            {
                Shot=false;
                Previous=Start=0.;
                if (SingleStop>=0 || ++Leg==UE_ARRAY_COUNT(Stops))
                {
                    if (FFileHelper::SaveStringToFile(Samples,*(FPaths::ProjectLogDir()/TEXT("JanekWalk.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
                        UE_LOG(LogTemp,Display,TEXT("JanekWalk complete"));
                    PC->ConsoleCommand(TEXT("quit"));
                    return false;
                }
            }
            return true;
        }));
    }));
#endif
