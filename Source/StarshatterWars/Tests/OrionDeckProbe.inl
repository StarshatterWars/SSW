#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "../StarshatterWarsCharacter.h"
#include "../Hyper/OrionMoverComponent.h"
#include "../Actors/OrionMovingWalkway.h"
#include "../Actors/OrionLaunchBayComponent.h"
#include "../Display/MenuDlg.h"
#include "PersonnelSlidingDoor.h"
#include "Components/CapsuleComponent.h"
#include "DefaultMovementSet/InstantMovementEffects/BasicInstantMovementEffects.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "InputKeyEventArgs.h"
#include "UnrealClient.h"
#include "Containers/Ticker.h"

// The profiling launcher supplies an isolated user directory and this flag.
// Keep this route out of packaged clients, PIE, network sessions and normal saves.
static FAutoConsoleCommand OrionDeckProbe(TEXT("Orion.DeckProbe"), TEXT("Orion isolated walkthrough"),
    FConsoleCommandDelegate::CreateLambda([] {
        FString User;
        if (!FParse::Param(FCommandLine::Get(), TEXT("OrionDeckProbe")) ||
            !FParse::Value(FCommandLine::Get(), TEXT("UserDir="), User) || !User.EndsWith(TEXT("IsolatedUser"))) return;
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [Menu=0., Start=0., Last=-1, Previous=0., Miss=0, Samples=TArray<double>()](float) mutable {
            UWorld* W = GWorld;
            if (!W || W->WorldType!=EWorldType::Game || W->GetNetMode()!=NM_Standalone) return true;
            const double Now = FPlatformTime::Seconds();
            auto* PC = W->GetFirstPlayerController();
            auto* P = PC ? Cast<AStarshatterWarsCharacter>(PC->GetPawn()) : nullptr;
            if (!P && !Start)
            {
                for (TObjectIterator<UMenuDlg> It; It; ++It)
                {
                    if (It->GetWorld()!=W || !It->IsInViewport() || !It->IsVisible()) continue;
                    if (!Menu) Menu=Now;
                    if (Now-Menu>3.)
                    {
                        Menu=1.e20;
                        It->ProcessEvent(It->FindFunctionChecked(TEXT("OnStart")),nullptr);
                    }
                    break;
                }
                return true;
            }
            if (!P) return false;
            auto* M = P->FindComponentByClass<UOrionMoverComponent>();
            if (!M) return true;
            static TWeakObjectPtr<UOrionLaunchBayComponent> Bay;
            if (!Bay.IsValid())
            {
                for (TActorIterator<AOrionMovingWalkway> It(W); It; ++It)
                    if (auto* A=Cast<UOrionLaunchBayComponent>(It->GetRootComponent()->GetAttachParent()))
                    { Bay=A; break; }
                if (!Bay.IsValid()) return true;
            }
            if (!Start) Start=Now;
            const int T=int(Now-Start);
            if ((T>=16 && T<30) || (T>=41 && T<55) || (T>=66 && T<80))
            {
                if (!FApp::HasFocus()) ++Miss;
                if (Previous>0.) Samples.Add(1000.*(Now-Previous));
                Previous=Now;
            }
            else if (Samples.Num())
            {
                Samples.Sort();
                double Total=0.;
                int Good=0;
                for (double Ms:Samples) { Total+=Ms; Good+=Ms<=1000./60.; }
                UE_LOG(LogTemp,Display,TEXT("OrionBudget t=%d frames=%d fps=%.2f p95=%.2f max=%.2f good=%d unfocused=%d"),
                    T,Samples.Num(),1000.*Samples.Num()/Total,Samples[FMath::CeilToInt(.95*Samples.Num())-1],Samples.Last(),Good,Miss);
                Previous=0.; Miss=0; Samples.Reset();
            }
            if (Last==T) return true;
            Last=T;
            auto B=Bay->GetComponentTransform();
            const auto Pos=B.InverseTransformPosition(P->GetActorLocation());
            UE_LOG(LogTemp,Display,TEXT("OrionProbe t=%d p=%s floor=%d focus=%d"),T,*Pos.ToString(),M->IsOnGround(),FApp::HasFocus());
            auto Key=[&](FKey K,bool Down) {
                PC->InputKey(FInputKeyEventArgs(nullptr,FInputDeviceId::CreateFromInternalId(0),K,
                    Down?IE_Pressed:IE_Released,Down?1.f:0.f,false,FPlatformTime::Cycles64()));
            };
            auto Look=[&](double Yaw) { PC->SetControlRotation(B.TransformRotation(FRotator(-6.,Yaw,0.).Quaternion()).Rotator()); };
            auto Place=[&](double X,double Y,double Z,double Yaw) {
                auto E=MakeShared<FTeleportEffect>();
                E->TargetLocation=B.TransformPosition(FVector(X,Y,Z+P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+5.));
                E->bUseActorRotation=false;
                E->TargetRotation=B.TransformRotation(FRotator(0.,Yaw,0.).Quaternion()).Rotator();
                Look(Yaw);
                M->QueueInstantMovementEffect(E);
            };
            if (T==6)
            {
                FVector2D Size;
                W->GetGameViewport()->GetViewportSize(Size);
                UE_LOG(LogTemp,Display,TEXT("OrionResolution %s"),*Size.ToString());
                PC->ConsoleCommand(TEXT("r.ScreenPercentage"));
                PC->ConsoleCommand(TEXT("r.DynamicRes.OperationMode"));
            }
            if (T==7) Place(-78800,-6700,-234.1747,0);
            if (T==32) Place(-70400,3100,-234.1747,90);
            if (T==57) Place(-65500,6700,-234.1747,180);
            if (T==15 || T==40 || T==65) Key(EKeys::W,true);
            if (T==30 || T==55 || T==80) Key(EKeys::W,false);
            if (T>=82 && T<130 && (T-82)%8==0)
            {
                int Slot=(T-82)/8;
                double Side=Slot<3 ? 1. : -1.;
                const double Shop[]={57500.,60700.,64000.};
                Place(Shop[Slot%3],Side*12090.,-2034.1747,Side*90.);
            }
            if (T==130 || T==149) Place(-52100.,180.,7200.,90.);
            if (T==138) { Key(EKeys::LeftShift,true); Key(EKeys::X,true); }
            if (T==139) { Key(EKeys::X,false); Key(EKeys::LeftShift,false); }
            if (T==141) Key(EKeys::W,true);
            if (T==143) Key(EKeys::W,false);
            if (T==145) Place(-52100.,-100.,7200.,90.);
            if (T>=136)
            {
                for (TActorIterator<APersonnelSlidingDoor> It(W);It;++It)
                {
                    const FVector Sill=B.InverseTransformPosition(It->GetActorLocation());
                    if (FVector::Dist(Sill,FVector(-52100.,300.,7200.))>10.) continue;
                    UE_LOG(LogTemp,Display,TEXT("OrionDoor t=%d open=%d reason=%s"),T,It->IsOpeningOrOpen(),*It->EntryFeedback(*P).ToString());
                }
            }
            if (T==30 || T==55 || T==80 || (T>=82 && T<130 && (T-82)%8==7) || T==137 || T==140 || T==154)
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/FString::Printf(TEXT("OrionReview%d.png"),T)),true,false);
            if (T==156) Place(-70900.,-2200.,19700.,-30.);
            if (T==165) Look(210.);
            if (T==172) Place(2200.,1100.,14545.,26.);
            if (T==181) Look(150.);
            if (T==188) Place(-56300.,2000.,10900.,5.);
            if (T==197) Place(-35200.,-2000.,10900.,-90.);
            if (T==164 || T==171 || T==180 || T==187 || T==196 || T==205)
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/FString::Printf(TEXT("OrionReview%d.png"),T)),true,false);
            if (T>=207) { PC->ConsoleCommand(TEXT("quit")); return false; }
            return true;
        }));
    }));
#endif
