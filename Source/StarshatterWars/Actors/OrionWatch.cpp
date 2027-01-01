#include "OrionWatch.h"
#include "../Display/FleetRegister.h"
#include "OrionDuty.h"
#include "OrionLaunchBayComponent.h"
#include "OrionShipActor.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"
#include "Widgets/SLeafWidget.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Text/STextBlock.h"

namespace OrionObservation
{
    // SceneCapturePixelShader writes zero alpha for BaseColor. These feeds are opaque.
    class SFeed : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(SFeed) {} SLATE_END_ARGS()
        void Construct(const FArguments&, const FSlateBrush* InImage) { Image=InImage; }
        FVector2D ComputeDesiredSize(float) const override { return FVector2D(480,270); }
        int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
            FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle&, bool) const override
        {
            FSlateDrawElement::MakeBox(Elements,Layer,Geometry.ToPaintGeometry(),Image,
                ESlateDrawEffect::IgnoreTextureAlpha|ESlateDrawEffect::NoBlending);
            return Layer;
        }
    private:
        const FSlateBrush* Image = nullptr;
    };
    struct FCamera { const TCHAR* Title; FVector Eye; double Heading; };
    // Deck-local centimetres. Keep the security circuit contiguous.
    constexpr int32 SecurityCount = 10;
    static const FCamera Cameras[] = {
        {TEXT("07  PORT ARMOURY"), {-72700,-520,4060}, -105},
        {TEXT("07  STBD ARMOURY"), {-72700,520,4060}, 105},
        {TEXT("07  PORT COURSE"), {-71350,-580,4050}, -90},
        {TEXT("07  STBD COURSE"), {-71350,580,4050}, 90},
        {TEXT("07  PORT RANGE"), {-74150,-2350,4060}, 48},
        {TEXT("07  STBD RANGE"), {-74150,2350,4060}, -48},
        {TEXT("07  PORT TRAINING"), {-71350,-2380,4050}, 90},
        {TEXT("07  STBD TRAINING"), {-71350,2380,4050}, -90},
        {TEXT("07  GROPOS ENTRY"), {-72900,170,4060}, 0},
        {TEXT("07  DUTY APPROACH"), {-68900,-170,4060}, 180},
        {TEXT("01  BRIDGE"), {3400,3020,17600}, -15},
        {TEXT("02  AFT WATCH"), {-70100,2640,19965}, -90},
        {TEXT("03  FLEET OPS"), {2200,135,14795}, 0},
        {TEXT("04  CORE ACCESS"), {-35700,-100,11160}, 180},
        {TEXT("05  FORWARD"), {-53500,0,7410}, 0},
        {TEXT("06  SPINE"), {-69100,175,5350}, 0},
        {TEXT("08  STARBOARD"), {46600,18600,3080}, 0},
        {TEXT("09  STARBOARD"), {53000,18600,2080}, 0},
        {TEXT("10  TRANSIT"), {55000,0,440}, 0},
        {TEXT("11  AFT"), {-65500,6700,25}, 180},
        {TEXT("12  READY"), {57000,7200,-350}, -90},
        {TEXT("13  FIGHTER BAY"), {57500,13090,-1680}, 90},
        {TEXT("14  PORT STAGING"), {62600,-5800,-4900}, 12},
        {TEXT("14  STBD STAGING"), {62600,5800,-4900}, -12},
        {TEXT("13  PORT RECOVERY"), {-50100,-26900,-1250}, 13},
        {TEXT("13  STBD RECOVERY"), {-50100,26900,-1250}, -13},
        {TEXT("13  PORT PARKING"), {60700,-13090,-1610}, -90},
        {TEXT("13  STBD PARKING"), {60700,13090,-1610}, 90},
        {TEXT("12  PORT READY"), {57000,-8200,-350}, 90},
        {TEXT("14  LAUNCH LIFT 2"), {63700,-3183,-4900}, 0},
        {TEXT("14  LAUNCH LIFT 3"), {63700,3183,-4900}, 0},
        {TEXT("13  PORT CATAPULT"), {82200,-6180,-1330}, 12},
        {TEXT("13  STBD CATAPULT"), {82200,6180,-1330}, -12}
    };
    constexpr int32 FlightStart = 20;
    static int32 Station(const FVector& P)
    {
        // Fleet coordination twin desks and the two port duty office desks.
        if (FMath::Abs(P.Z-19800)<115 && FMath::Abs(P.Y-2200)<224 &&
            FMath::Abs(FMath::Abs(P.X+69300)-155)<158) return 2;
        if (FMath::Abs(P.Z-16660)<115 &&
            ((FMath::Abs(P.X-4900)<230 && FMath::Abs(FMath::Abs(P.Y)-560)<215) ||
             (FMath::Abs(P.X-4000)<230 && FMath::Abs(FMath::Abs(P.Y)-600)<215))) return 1;
        if (FMath::Abs(P.Z-3900)<115 &&
            (FVector::DistSquared2D(P, FVector(-68850,-650,3800))<40000 ||
             FVector::DistSquared2D(P, FVector(-69350,-1100,3800))<40000)) return 0;
        return INDEX_NONE;
    }
}

UOrionLaunchBayComponent* UOrionWatch::Locate(APawn& Pawn, int32& Circuit)
{
    if (!Pawn.IsLocallyControlled()) return nullptr;
    for (TActorIterator<AOrionShipActor> It(Pawn.GetWorld()); It; ++It)
    {
        auto* Deck = It->FindComponentByClass<UOrionLaunchBayComponent>();
        if (!Deck || !Deck->IsRegistered() || It->IsHidden()) continue;
        const int32 Post = OrionObservation::Station(Deck->GetComponentTransform().InverseTransformPosition(Pawn.GetActorLocation()));
        if (Post != INDEX_NONE) { Circuit = Post; return Deck; }
    }
    return nullptr;
}

bool UOrionWatch::Authorized(const APawn& Pawn, int32 Circuit)
{
    const auto* Rule = FOrionDoorRule::Find(Circuit ? FVector(-69900,2400,19700) : FVector(-69100,-300,3800));
    return Rule && Rule->MinimumRank >= 2 && FName(Rule->Department)==(Circuit ? FName("Command") : FName("Security")) && Rule->Allows(Pawn);
}

int32 UOrionWatch::Feed(int32 Tile) const
{
    const int32 First = StationId==2 ? OrionObservation::FlightStart : 0;
    const int32 End = StationId==0 ? OrionObservation::SecurityCount : UE_ARRAY_COUNT(OrionObservation::Cameras);
    return First + (Offset-First+Tile+End-First)%(End-First);
}

void UOrionWatch::Open(UOrionLaunchBayComponent& Ship, int32 Circuit)
{
    auto* PC = GetOwningPlayer();
    if (!PC || !PC->GetPawn() || !Authorized(*PC->GetPawn(),Circuit) || bActive) return;
    StationId = Circuit;
    Bay = &Ship;
    Offset = Circuit==2 ? OrionObservation::FlightStart : Circuit==1 ? OrionObservation::SecurityCount : 0;
    Capture = NewObject<USceneCaptureComponent2D>(PC);
    Capture->bCaptureEveryFrame = false;
    Capture->bCaptureOnMovement = false;
    // Base colour remains available when the crew view streams remote fixtures out.
    Capture->CaptureSource = ESceneCaptureSource::SCS_BaseColor;
    Capture->FOVAngle = 89.f;
    Capture->MaxViewDistanceOverride = 8500.f;
    Capture->ShowFlags.SetMotionBlur(false);
    Capture->ShowFlags.SetDynamicShadows(false);
    Capture->ShowFlags.SetFog(false);
    Capture->RegisterComponent();
    for (int32 I=0; I<9; ++I)
    {
        auto* RT = NewObject<UTextureRenderTarget2D>(this);
        Targets.Add(RT);
        RT->RenderTargetFormat = RTF_RGBA8_SRGB;
        RT->ClearColor = FLinearColor::Black;
        RT->InitAutoFormat(480,270);
        Images[I].SetResourceObject(RT);
        Images[I].ImageSize = FVector2D(480,270);
    }
    SetIsFocusable(true);
    bActive = true;
    AddToPlayerScreen(230);
    FInputModeUIOnly Mode;
    Mode.SetWidgetToFocus(TakeWidget());
    PC->SetInputMode(Mode);
    PC->SetIgnoreMoveInput(true);
    PC->SetIgnoreLookInput(true);
    NextRotation = GetWorld()->GetTimeSeconds()+12.;
    Refresh();
    if (bActive) GetWorld()->GetTimerManager().SetTimer(Timer,this,&UOrionWatch::Refresh,.12f,true);
}

TSharedRef<SWidget> UOrionWatch::RebuildWidget()
{
    auto Grid = SNew(SGridPanel);
    for (int32 I=0; I<9; ++I)
    {
        Grid->AddSlot(I%3,I/3).Padding(3)
        [SNew(SOverlay)
          + SOverlay::Slot()[SNew(OrionObservation::SFeed,&Images[I])]
          + SOverlay::Slot().VAlign(VAlign_Bottom)
          [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.01f,.04f,.09f,.88f))
          [SAssignNew(Labels[I],STextBlock).Text(INVTEXT("ACQUIRING")).ColorAndOpacity(FLinearColor(.49f,.85f,1.f))]]];
    }
    return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.006f,.017f,.038f))
    [SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
     [SNew(SVerticalBox)
      + SVerticalBox::Slot().AutoHeight().Padding(8)
        [SNew(STextBlock).Text(FText::FromString(FleetRegister::CarrierPanel().Label +
            (StationId==2 ? TEXT("  /  FLEET COORDINATION  /  FLIGHT DECKS") :
             StationId ? TEXT("  /  BRIDGE WATCH  /  ALL DECKS") : TEXT("  /  GROPOS  /  SECURITY"))))]
      + SVerticalBox::Slot().AutoHeight()[Grid]
      + SVerticalBox::Slot().AutoHeight().Padding(8)
        [SNew(STextBlock).Text(INVTEXT("AUTO SCAN      [PgUp / PgDn] Cycle cameras      [Arrows] Aim feed 01      [Esc] Exit"))]]];
}

void UOrionWatch::Cycle(int32 Direction)
{
    Offset = Feed(Direction);
    Aim = FRotator::ZeroRotator;
    Slot = 0;
    Prepared = INDEX_NONE;
    NextRotation = GetWorld()->GetTimeSeconds()+12.;
}

void UOrionWatch::Refresh()
{
    APawn* P = GetOwningPlayerPawn();
    int32 Circuit = INDEX_NONE;
    if (!P || !Bay.IsValid() || Locate(*P,Circuit)!=Bay.Get() || Circuit!=StationId ||
        !Authorized(*P,Circuit) || !IsInViewport())
    {
        Close();
        return;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now>=NextRotation) Cycle(1);
    const int32 Index = Feed(Slot);
    const auto& Cam = OrionObservation::Cameras[Index];
    if (Prepared!=Index)
    {
        Prepared = Index;
        FirstSeen = Now;
        Bay->WatchEye = Cam.Eye;
        return;
    }
    if (Now-FirstSeen<.32) return;
    const FTransform Frame = Bay->GetComponentTransform();
    const FRotator Heading = FRotator(-15,Cam.Heading,0)+(Slot==0 ? Aim : FRotator::ZeroRotator);
    Capture->SetWorldLocationAndRotation(Frame.TransformPosition(Cam.Eye),Frame.TransformRotation(Heading.Quaternion()));
    Capture->TextureTarget = Targets[Slot];
    Capture->bCameraCutThisFrame = true;
    Capture->CaptureScene();
    Labels[Slot]->SetText(FText::FromString(FString::Printf(TEXT("%02d   /   %s"), Slot+1, Cam.Title)));
    Slot = (Slot+1)%9;
    Prepared = INDEX_NONE;
}

FReply UOrionWatch::NativeOnKeyDown(const FGeometry&,const FKeyEvent& Event)
{
    const FKey K = Event.GetKey();
    if (K==EKeys::Escape || K==EKeys::Gamepad_FaceButton_Right) Close();
    else if (K==EKeys::PageUp || K==EKeys::Gamepad_LeftShoulder) Cycle(-1);
    else if (K==EKeys::PageDown || K==EKeys::Gamepad_RightShoulder) Cycle(1);
    else if (K==EKeys::Left || K==EKeys::Right || K==EKeys::Up || K==EKeys::Down)
    {
        Aim.Yaw = FMath::Clamp(Aim.Yaw+(K==EKeys::Left ? -5. : K==EKeys::Right ? 5. : 0.),-60.,60.);
        Aim.Pitch = FMath::Clamp(Aim.Pitch+(K==EKeys::Down ? -5. : K==EKeys::Up ? 5. : 0.),-45.,20.);
        if (Slot!=0) { Slot=0; Prepared=INDEX_NONE; }
        NextRotation = GetWorld()->GetTimeSeconds()+12.;
    }
    return FReply::Handled();
}

void UOrionWatch::Close()
{
    RemoveFromParent();
}

void UOrionWatch::NativeDestruct()
{
    if (bActive)
    {
        bActive = false;
        if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Timer);
        if (Bay.IsValid()) Bay->WatchEye.Reset();
        if (IsValid(Capture))
        {
            Capture->TextureTarget = nullptr;
            Capture->DestroyComponent();
        }
        Capture = nullptr;
        for (auto& Image : Images) Image.SetResourceObject(nullptr);
        Targets.Reset();
        if (auto* PC = GetOwningPlayer())
        {
            PC->SetIgnoreLookInput(false);
            PC->SetIgnoreMoveInput(false);
            PC->SetInputMode(FInputModeGameOnly());
        }
    }
    Super::NativeDestruct();
}
