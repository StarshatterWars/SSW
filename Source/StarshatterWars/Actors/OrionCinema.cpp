#include "OrionCinema.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/WidgetComponent.h"
#include "GameFramework/PlayerController.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "MediaSoundComponent.h"
#include "Widgets/Images/SImage.h"
#include "TimerManager.h"
#include "Engine/World.h"

void UOrionCinema::BeginPlay()
{
    Super::BeginPlay();
    if (GetNetMode()!=NM_DedicatedServer && !GUsingNullRHI)
        GetWorld()->GetTimerManager().SetTimer(AudienceTimer,this,&UOrionCinema::UpdateAudience,.25f,true);
}

void UOrionCinema::UpdateAudience()
{
    const auto* PC=GetWorld()->GetFirstPlayerController();
    const APlayerCameraManager* Camera=PC ? PC->PlayerCameraManager.Get() : nullptr;
    const auto& Room=GetOwner()->GetActorTransform();
    const FVector Eye=Camera ? Room.InverseTransformPosition(Camera->GetCameraLocation()) : FVector::ZeroVector;
    const FVector Center(1484,0,305);
    const bool bVisible=Camera && Eye.X>-1590 && Eye.X<1480 && FMath::Abs(Eye.Y)<790
        && Eye.Z>0 && Eye.Z<600 && FVector::DotProduct(Room.TransformPosition(Center)-Camera->GetCameraLocation(),
           Camera->GetCameraRotation().Vector())>0;
    if (bVisible==bWatching) return;
    bWatching=bVisible;
    if (!Screen && bWatching)
    {
        Player=NewObject<UMediaPlayer>(this);
        Player->PlayOnOpen=false;
        Player->SetLooping(false);
        Player->OnEndReached.AddDynamic(this,&UOrionCinema::NextFilm);
        Player->OnMediaOpened.AddDynamic(this,&UOrionCinema::OnOpened);
        Player->OnMediaOpenFailed.AddDynamic(this,&UOrionCinema::OnFailed);
        Texture=NewObject<UMediaTexture>(this);
        Texture->SetMediaPlayer(Player);
        Texture->UpdateResource();
        Brush=MakeShared<FSlateBrush>();
        Brush->DrawAs=ESlateBrushDrawType::Image;
        Brush->SetResourceObject(Texture);
        Brush->SetImageSize(FVector2D(1920,1080));
        Screen=NewObject<UWidgetComponent>(GetOwner());
        Screen->SetupAttachment(GetOwner()->GetRootComponent());
        Screen->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Screen->SetRelativeLocationAndRotation(Center,FRotator(0,180,0));
        Screen->SetRelativeScale3D(FVector(.4));
        Screen->SetDrawSize(FVector2D(1920,1080));
        Screen->SetTickWhenOffscreen(false);
        Screen->SetCastShadow(false);
        Screen->RegisterComponent();
        Screen->SetSlateWidget(SNew(SImage).Image(Brush.Get()));
        Audio=NewObject<UMediaSoundComponent>(GetOwner());
        Audio->SetupAttachment(Screen);
        Audio->SetMediaPlayer(Player);
        Audio->RegisterComponent();
        Audio->Start();
        NextFilm();
        return;
    }
    if (!Screen) return;
    Screen->SetManuallyRedraw(!bWatching);
    Screen->SetTickMode(bWatching ? ETickMode::Enabled : ETickMode::Disabled);
    if (!bWatching)
    {
        Player->Pause();
        Audio->Stop();
    }
    else
    {
        Audio->Start();
        GetWorld()->GetTimerManager().ClearTimer(RetryTimer);
        if (Player->IsReady()) Player->Play();
        else if (!Player->IsPreparing()) NextFilm();
    }
}

void UOrionCinema::NextFilm()
{
    if (!bWatching) return;
    static const TCHAR* Films[]={TEXT("AfterGlow/LeaveALightOn.mp4"),TEXT("Campaign01/Intro.mp4"),
        TEXT("Campaign02/01-News-Start.mp4"),TEXT("Campaign03/01-Campaign-Start.mp4"),
        TEXT("Campaign04/01-Campaign-Start.mp4"),TEXT("Campaign05/01-Operation-Nightfall.mp4")};
    const FString Path=FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()/TEXT("Movies")/Films[Index]);
    Index=(Index+1)%UE_ARRAY_COUNT(Films);
    if (!Player->OpenFile(Path)) OnFailed(Path);
}

void UOrionCinema::OnOpened(FString Url)
{
    GetWorld()->GetTimerManager().ClearTimer(RetryTimer);
    UE_LOG(LogTemp,Display,TEXT("Orion cinema opened %s at %s"),*Url,*GetOwner()->GetActorLocation().ToString());
    if (bWatching) Player->Play();
}

void UOrionCinema::OnFailed(FString Url)
{
    UE_LOG(LogTemp,Warning,TEXT("Orion cinema failed to open %s"),*Url);
    if (bWatching) GetWorld()->GetTimerManager().SetTimer(RetryTimer,this,&UOrionCinema::NextFilm,3.f,false);
}

void UOrionCinema::EndPlay(const EEndPlayReason::Type Reason)
{
    bWatching=false;
    GetWorld()->GetTimerManager().ClearAllTimersForObject(this);
    if (Player)
    {
        Player->OnEndReached.RemoveAll(this);
        Player->OnMediaOpened.RemoveAll(this);
        Player->OnMediaOpenFailed.RemoveAll(this);
        Player->Close();
    }
    if (Audio) Audio->DestroyComponent();
    if (Screen) { Screen->SetSlateWidget(nullptr); Screen->DestroyComponent(); }
    Super::EndPlay(Reason);
}

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "OrionLaunchBayComponent.h"
#include "OrionOfficerQuarters.h"
#include "Camera/CameraActor.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "UnrealClient.h"

static FAutoConsoleCommandWithWorld CinemaReviewCmd(TEXT("Orion.CinemaReview"),TEXT("Review the two D09 theaters in Entry"),
    FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
    {
        if (!World || !World->IsGameWorld() || !World->GetMapName().EndsWith(TEXT("Entry"))) return;
        struct FReview { FTimerHandle Timer; int32 Step=0; };
        auto State=MakeShared<FReview>();
        World->GetTimerManager().SetTimer(State->Timer,FTimerDelegate::CreateWeakLambda(World,[World,State]()
        {
            auto* PC=World->GetFirstPlayerController();
            if (!PC) return;
            int32 Step=State->Step++;
            if (Step>=6)
            {
                World->GetTimerManager().ClearTimer(State->Timer);
                PC->ConsoleCommand(TEXT("quit"));
                return;
            }
            if (Step%3!=0)
            {
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Cinema%d.png"),Step)),true,false);
                return;
            }
            const FVector Origin(0,Step==0?-2600:2600,0);
            const FTransform Pose(Origin);
            auto* Section=LoadObject<UOrionRoomSection>(nullptr,Step==0?
                TEXT("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_P9_N1_P4"):
                TEXT("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_P9_P1_P4"));
            if (Section) for (const auto& Room:Section->Rooms)
            {
                if (!Room.Furnishings.ContainsByPredicate([](const FOrionQuarterProp& Prop)
                    {return Prop.Mesh && Prop.Mesh->GetFName()==TEXT("SM_OrionCinemaFrame");})) continue;
                auto* Review=World->SpawnActorDeferred<AOrionOfficerQuarters>(Room.RoomClass,Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
                if (Review)
                {
                    Review->Furnishings=Room.Furnishings;
                    Review->FinishSpawning(Pose);
                }
                break;
            }
            if (auto* Light=World->SpawnActor<APointLight>(Origin+FVector(300,0,370),FRotator::ZeroRotator))
            {
                auto* Bulb=CastChecked<UPointLightComponent>(Light->GetLightComponent());
                Bulb->SetMobility(EComponentMobility::Movable);
                Bulb->SetIntensity(5200.f);
            }
            const FVector Eye(-335,Step==0?255:-255,235);
            if (auto* Camera=World->SpawnActor<ACameraActor>(Origin+Eye,(FVector(970,0,184)-Eye).Rotation())) PC->SetViewTarget(Camera);
        }),3.f,true);
    }));
#endif
