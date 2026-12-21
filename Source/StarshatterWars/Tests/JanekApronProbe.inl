#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
#include "../Actors/JanekStationShipActor.h"
#include "../Display/MenuDlg.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"

// Isolated launcher QA. Follow the live station coordinate frame even if the
// terrain origin shifts. Keep captures and travel between stops out of timing.
static FAutoConsoleCommand JanekWalkCommand(TEXT("Janek.ApronWalk"),TEXT("Janek apron survey"),
    FConsoleCommandDelegate::CreateLambda([]
    {
        FString User;
        if (!FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")) ||
            !FParse::Value(FCommandLine::Get(),TEXT("UserDir="),User) || !User.EndsWith(TEXT("IsolatedUser"))) return;
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [Menu=0., Start=0., Previous=0., Leg=0, Shot=false, Frame=TWeakObjectPtr<UInstancedStaticMeshComponent>{},
             Camera=TWeakObjectPtr<ACameraActor>{}, Samples=FString(TEXT("stop,ms\n"))](float) mutable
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
                Camera=W->SpawnActor<ACameraActor>();
                if (!Camera.IsValid()) return true;
                Camera->GetCameraComponent()->SetFieldOfView(78.f);
                PC->bAutoManageActiveCameraTarget=false;
            }
            struct FStop {const TCHAR* Name; FVector From,To,Look;};
            static const FStop Stops[]={
                {TEXT("Tower"),{-4,34,1.72},{6,34,1.72},{3,66,11}},
                {TEXT("Generators"),{28,10,1.72},{39,10,1.72},{40,6,1.45}},
                {TEXT("Control"),{49,10,1.72},{59,10,1.72},{65,10,1.35}},
                {TEXT("Freight"),{38,-83,1.72},{38,-71,1.72},{44,-72,1.2}},
                {TEXT("Apron"),{18,29,1.72},{28,29,1.72},{40,10,2}}
            };
            if (!Start) Start=Now;
            const auto& Stop=Stops[Leg];
            const double T=Now-Start-(Leg==0 ? 12. : 4.);
            const FVector Eye=FMath::Lerp(Stop.From,Stop.To,FMath::Clamp(T/7.,0.,1.));
            const auto& Basis=Frame->GetComponentTransform();
            Camera->SetActorLocationAndRotation(Basis.TransformPosition(Eye*100.),Basis.TransformVectorNoScale(Stop.Look-Eye).Rotation());
            PC->SetViewTarget(Camera.Get());
            if (T>=0. && !Shot)
            {
                if (Previous) Samples+=FString::Printf(TEXT("%s,%.5f\n"),Stop.Name,(Now-Previous)*1000.);
                Previous=Now;
                if (T>=7.)
                {
                    Shot=true;
                    UE_LOG(LogTemp,Display,TEXT("JanekWalk measured %s at %s"),Stop.Name,*Camera->GetActorLocation().ToString());
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                        FString::Printf(TEXT("Janek_%s.png"),Stop.Name)),false,false);
                }
            }
            if (T>=8. && Shot && !FScreenshotRequest::IsScreenshotRequested())
            {
                Shot=false;
                Previous=Start=0.;
                if (++Leg==UE_ARRAY_COUNT(Stops))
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
