#include "OrionReadyRoomTerminal.h"
#include "../Display/FleetRegister.h"
#include "OrionDeckGuide.h"
#include "../StarshatterWarsCharacter.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/BoxComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/WidgetComponent.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "SimSystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "RHI.h"
#include "Widgets/Images/SImage.h"
#include "UObject/ConstructorHelpers.h"
#include "AgentCatalogSubsystem.h"
#include "Engine/GameInstance.h"
#include "Ship.h"
#include "FlightDeck.h"
#include "FlightOpsDlg.h"
#include "DamagePanelData.h"
#include "SimContact.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"
#include "OrionSortieBoard.h"
#include "OpsTerminalDialogs.h"
#include "StarshatterAssetRegistrySubsystem.h"
#include "ShipActor.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "SimRegion.h"
#include "Sim.h"
#include "TimerManager.h"
#include "StarSystem.h"
#include "Weapon.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "MissionBriefingDlg.h"
#include "MissionWeaponDlg.h"
#include "ShipMFDPreview.h"
#include "ShipDesign.h"

class SOrionBridgeRadar : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionBridgeRadar) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&) {}

    void Refresh(Ship* Carrier)
    {
        Tracks.Reset();
        if (!Carrier)
            return;

        ListIter<SimContact> Contact = Carrier->GetContactList();
        while (++Contact)
        {
            const SimContact* Track = Contact.value();
            const Ship* Target = Track ? Track->GetShip() : nullptr;
            if (!Target || Target == Carrier || Target->GetRegion() != Carrier->GetRegion()
                || Target->IsDead() || Track->Age() <= 0.0)
                continue;

            constexpr double RangeMeters = 100000.0;
            const FVector Delta = Track->Location() - Carrier->GetLocation();
            const FVector2D Plot(Delta.X / RangeMeters, -Delta.Y / RangeMeters);
            if (!Plot.ContainsNaN() && Plot.SizeSquared() <= 1.0)
                Tracks.Emplace(Plot, FLinearColor(Ship::IFFColor(Track->GetIFF(Carrier))));
        }
    }

    int32 NumTracks() const { return Tracks.Num(); }

    FVector2D ComputeDesiredSize(float) const override { return FVector2D(560, 560); }

    int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
                  FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle&, bool) const override
    {
        const FVector2D Size = Geometry.GetLocalSize();
        const FVector2D Center = Size * .5;
        const double Radius = FMath::Min(Size.X, Size.Y) * .46;
        const FLinearColor GridColor(.12f, .48f, .54f, 1.f);
        const auto Line = [&](TArray<FVector2D> Points, FLinearColor Color, float Width)
        {
            FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(),
                                         MoveTemp(Points), ESlateDrawEffect::None, Color, true, Width);
        };
        for (int32 Ring = 1; Ring <= 4; ++Ring)
        {
            TArray<FVector2D> Points;
            for (int32 Step = 0; Step <= 64; ++Step)
            {
                const double Angle = 2.0 * UE_PI * Step / 64.0;
                Points.Add(Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * (Radius * Ring / 4));
            }
            Line(MoveTemp(Points), GridColor, 2.f);
        }
        for (const FVector2D Axis : {FVector2D(Radius, 0), FVector2D(0, Radius)})
            Line({Center - Axis, Center + Axis}, GridColor, 2.f);
        for (const auto& Track : Tracks)
        {
            const FVector2D Point = Center + Track.Key * Radius;
            Line({Point + FVector2D(-7, 0), Point + FVector2D(0, -7),
                  Point + FVector2D(7, 0), Point + FVector2D(0, 7),
                  Point + FVector2D(-7, 0)}, Track.Value, 3.f);
        }
        return Layer;
    }

private:
    TArray<TPair<FVector2D, FLinearColor>> Tracks;
};

AOrionReadyRoomTerminal::AOrionReadyRoomTerminal()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("ConsoleAnchor")));
    InteractionZone = CreateDefaultSubobject<UBoxComponent>(TEXT("InteractionZone"));
    InteractionZone->SetupAttachment(GetRootComponent());
    InteractionZone->InitBoxExtent(FVector(170.0, 165.0, 135.0));
    InteractionZone->SetRelativeLocation(FVector(-180.0, 0.0, -35.0));
    InteractionZone->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    InteractionZone->SetCollisionResponseToAllChannels(ECR_Ignore);
    InteractionZone->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    InteractionZone->SetGenerateOverlapEvents(true);
    InteractionZone->SetCanEverAffectNavigation(false);
    InteractionZone->OnComponentBeginOverlap.AddDynamic(this, &AOrionReadyRoomTerminal::ShowPrompt);
    InteractionZone->OnComponentEndOverlap.AddDynamic(this, &AOrionReadyRoomTerminal::HidePrompt);

    MonitorHousing = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MonitorHousing"));
    MonitorHousing->SetupAttachment(GetRootComponent());
    MonitorHousing->SetCollisionProfileName(TEXT("NoCollision"));
    MonitorHousing->SetCanEverAffectNavigation(false);
    // The thin, non-uniformly scaled housing needs no distance-field contribution.
    MonitorHousing->SetAffectDistanceFieldLighting(false);
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> HousingMesh(
        TEXT("/Game/Models/Orion/LaunchBay/SM_OfficeDesk_Screen_16x9.SM_OfficeDesk_Screen_16x9"));
    MonitorHousing->SetStaticMesh(HousingMesh.Object);
    // The source screen faces +Y. Rotate it into the aisle and center its glass on LiveDisplay.
    MonitorHousing->SetRelativeRotation(FRotator(0, 90, 0));
    MonitorHousing->SetRelativeLocation(FVector(42.0, 0, -19.75));
    MonitorHousing->SetRelativeScale3D(FVector(5.35, 1.0, 5.35));

    HousingCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("HousingCollision"));
    HousingCollision->SetupAttachment(GetRootComponent());
    HousingCollision->SetRelativeLocation(FVector(41, 0, 0));
    HousingCollision->InitBoxExtent(FVector(3, 162, 91));
    HousingCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    HousingCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
    HousingCollision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    HousingCollision->SetGenerateOverlapEvents(false);
    HousingCollision->SetCanEverAffectNavigation(false);

    Display = CreateDefaultSubobject<UWidgetComponent>(TEXT("LiveDisplay"));
    Display->SetupAttachment(GetRootComponent());
    Display->SetWidgetSpace(EWidgetSpace::World);
    Display->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    // Seat the live surface just in front of the monitor insert.
    Display->SetRelativeLocation(FVector(37.5, 0, 0));
    Display->SetRelativeRotation(FRotator(0, 180, 0));
    Display->SetRelativeScale3D(FVector(.21));
    Display->SetDrawSize(FVector2D(DisplayWidth, DisplayHeight));
    Display->SetTwoSided(true);
    Display->SetBlendMode(EWidgetBlendMode::Opaque);
    // Keep the terminal readable under the mezzanine camera exposure.
    Display->SetTintColorAndOpacity(FLinearColor(32.f, 32.f, 32.f, 1.f));
    Display->SetRedrawTime(1.f);
    Display->SetTickWhenOffscreen(false);
    Display->SetManuallyRedraw(false);
    Display->SetWindowFocusable(false);

    FrameTitle = CreateDefaultSubobject<UTextRenderComponent>(TEXT("FrameTitle"));
    FrameTitle->SetupAttachment(GetRootComponent());
    FrameTitle->SetRelativeLocation(FVector(35, 0, 105));
    FrameTitle->SetRelativeRotation(FRotator(0, 180, 0));
    FrameTitle->SetHorizontalAlignment(EHTA_Center);
    FrameTitle->SetVerticalAlignment(EVRTA_TextCenter);
    FrameTitle->SetWorldSize(13.f);
    FrameTitle->SetTextRenderColor(FColor(150, 220, 235));
    FrameTitle->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FrameTitle->SetCastShadow(false);
    FrameTitle->SetVisibility(false);
}

TSharedRef<SWidget> AOrionReadyRoomTerminal::FrameDisplay(TSharedRef<SWidget> Content)
{
    static const FSlateRoundedBoxBrush Frame(FLinearColor(.018f, .034f, .048f),
        8.f, FLinearColor(.16f, .48f, .58f), 2.f);
    return SNew(SBorder).BorderImage(&Frame).Padding(22.f)[Content];
}

TSharedRef<SWidget> AOrionReadyRoomTerminal::FrameWallDisplay(TSharedRef<SWidget> Content)
{
    const TWeakObjectPtr<UTextRenderComponent> Title = FrameTitle;
    const AShipActor* HullActor = Cast<AShipActor>(GetOwner());
    const auto Identity = FleetRegister::CarrierPanel(HullActor ? HullActor->GetRuntimeShip() : nullptr);
    auto Badge = [](UTexture2D* Texture) -> TSharedRef<SWidget>
    {
        if (!Texture) return SNullWidget::NullWidget;
        // The widget owns the resource reference even when its terminal is refreshed.
        const auto Keep = MakeShared<TStrongObjectPtr<UTexture2D>>(Texture);
        const auto Image = MakeShared<FSlateBrush>();
        Image->DrawAs = ESlateBrushDrawType::Image;
        Image->SetResourceObject(Texture);
        return SNew(SBox).WidthOverride(64.f).HeightOverride(64.f)
            [SNew(SImage).Image_Lambda([Keep,Image]() -> const FSlateBrush*
            { return Keep->IsValid() ? &Image.Get() : nullptr; })];
    };
    UTexture2D* Logo = Identity.Insignia.IsNone() ? nullptr :
        LoadObject<UTexture2D>(nullptr,*Identity.Insignia.ToString());
    const TSharedRef<SWidget> Frame = FrameDisplay(
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(10.f, 0.f, 10.f, 12.f)
        [
            SNew(SHorizontalBox)
            +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Badge(FleetRegister::LoadCrest(Identity.Crest))]
            +SHorizontalBox::Slot().FillWidth(1.f).Padding(12.f,0.f).VAlign(VAlign_Center)
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
                [
                    SNew(STextBlock)
                    .Text_Lambda([Title,Identity]() {
                        const FString Caption=Title.IsValid() ? Title->Text.ToString() : FString();
                        return FText::FromString(Identity.Crest.IsNone() ? Caption : Identity.Label+TEXT("  /  ")+Caption);
                    })
                    .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"),38))
                    .ColorAndOpacity(FLinearColor(.55f,.85f,.94f))
                ]
            ]
            +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Badge(Logo)]
        ]
        + SVerticalBox::Slot().FillHeight(1.f)
        [Content]);
    if (Screen == EOrionReadyRoomScreen::Wayfinding)
        return SNew(SDPIScaler).DPIScale(.5f)[Frame];
    return Frame;
}

void AOrionReadyRoomTerminal::BeginPlay()
{
    Super::BeginPlay();
    // Keep the housing and collision in place. Skip distant text and widget
    // primitives beyond the display's own active range plus approach margin.
    const float DetailRange = FMath::Max(6000.f, DisplayRange + 500.f);
    Display->SetCullDistance(DetailRange);
    FrameTitle->SetCullDistance(DetailRange);
    if (Screen >= EOrionReadyRoomScreen::BridgeRadar && Screen <= EOrionReadyRoomScreen::BridgeSensors)
    {
        bDisplayOnly = true;
        bSelectableContent = false;
    }
    if (DisplayRange > 0.f)
    {
        MonitorHousing->SetVisibility(false);
        HousingCollision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Display->SetRelativeLocation(FVector::ZeroVector);
        Display->SetTickWhenOffscreen(false);
        Display->SetManuallyRedraw(true);
    }
    if (Screen == EOrionReadyRoomScreen::Wayfinding)
    {
        HousingCollision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        if (!bDisplayOnly)
        {
            // The wall board is scaled to fit beside a doorway. Keep its
            // interaction volume in centimetres on the corridor side.
            InteractionZone->SetAbsolute(false, false, true);
            InteractionZone->SetRelativeLocation(FVector(-240, 0, -80));
            InteractionZone->SetBoxExtent(FVector(85, 61, 90));
        }
    }
    if (bDisplayOnly || Screen == EOrionReadyRoomScreen::Footage)
        InteractionZone->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    if (Screen == EOrionReadyRoomScreen::Footage)
    {
        StartFootage();
    }
    else
    {
        UpdateLiveDisplay(nullptr);
        if (!GetOwner() && GetNetMode() != NM_DedicatedServer &&
            (Screen == EOrionReadyRoomScreen::System || Screen == EOrionReadyRoomScreen::Region ||
             Screen == EOrionReadyRoomScreen::SectorOOB))
        {
            // Authored room monitors load before the mission's player ship is ready.
            GetWorldTimerManager().SetTimer(StreamedMonitorRefresh,
                FTimerDelegate::CreateWeakLambda(this, [this]() { UpdateLiveDisplay(nullptr); }), 1.f, true);
        }
    }
}

void AOrionReadyRoomTerminal::StartFootage()
{
    FrameTitle->SetText(INVTEXT("FLIGHT FOOTAGE"));
    if (GetNetMode() == NM_DedicatedServer || GUsingNullRHI)
        return;

    Display->SetManuallyRedraw(true);
    Display->SetTickMode(ETickMode::Disabled);
    GetWorldTimerManager().SetTimer(FootageVisibilityTimer, this,
        &AOrionReadyRoomTerminal::RefreshFootageVisibility, .25f, true);
    RefreshFootageVisibility();
}

void AOrionReadyRoomTerminal::RefreshFootageVisibility()
{
    const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager : nullptr;
    const float Range = DisplayRange > 0.f ? DisplayRange : 3000.f;
    const FVector ToScreen = Camera ? Display->GetComponentLocation() - Camera->GetCameraLocation() : FVector::ZeroVector;
    const bool bActive = !BriefingPage && Camera && Display->IsVisible()
        && ToScreen.SizeSquared() <= FMath::Square(Range)
        && FVector::DotProduct(ToScreen, Camera->GetCameraRotation().Vector()) > 0.0;
    if (bFootageActive == bActive)
        return;

    bFootageActive = bActive;
    Display->SetManuallyRedraw(!bActive);
    Display->SetTickMode(bActive ? ETickMode::Enabled : ETickMode::Disabled);
    if (!FootagePlayer && bActive)
        OpenFootage();
    else if (FootagePlayer && FootagePlayer->IsReady())
    {
        if (bActive)
            FootagePlayer->Play();
        else
            FootagePlayer->Pause();
    }
}

void AOrionReadyRoomTerminal::OpenFootage()
{
    FootagePlayer = NewObject<UMediaPlayer>(this);
    FootagePlayer->PlayOnOpen = false;
    FootagePlayer->SetLooping(false);
    FootagePlayer->SetNativeVolume(0.f);
    FootageTexture = NewObject<UMediaTexture>(this);
    FootageTexture->SetMediaPlayer(FootagePlayer);
    FootageTexture->UpdateResource();
    FootageBrush = MakeShared<FSlateBrush>();
    FootageBrush->DrawAs = ESlateBrushDrawType::Image;
    FootageBrush->SetResourceObject(FootageTexture);
    FootageBrush->SetImageSize(FVector2D(DisplayWidth, DisplayHeight));
    Display->SetTintColorAndOpacity(FLinearColor(4.f, 4.f, 4.f, 1.f));
    Display->SetRedrawTime(0.f);
    Display->SetSlateWidget(FrameWallDisplay(
        SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
        [SNew(SImage).Image(FootageBrush.Get())]));
    FootagePlayer->OnMediaOpened.AddDynamic(this, &AOrionReadyRoomTerminal::OnFootageOpened);
    FootagePlayer->OnMediaOpenFailed.AddDynamic(this, &AOrionReadyRoomTerminal::OnFootageFailed);
    FootagePlayer->OnEndReached.AddDynamic(this, &AOrionReadyRoomTerminal::AdvanceWallClip);
    PlayWallClip(false);
}

void AOrionReadyRoomTerminal::AdvanceWallClip()
{
    if (FootagePlayer)
        PlayWallClip(!bConcertClip && !bConcertUnavailable);
}

void AOrionReadyRoomTerminal::PlayWallClip(bool bConcert)
{
    bConcertClip = bConcert;
    FrameTitle->SetText(bConcert ? INVTEXT("AFTERGLOW  /  LEAVE A LIGHT ON") : INVTEXT("FLIGHT FOOTAGE"));
    const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() /
        (bConcert ? TEXT("Movies/AfterGlow/LeaveALightOn.mp4") : TEXT("Movies/Menu/BattleAttract.mp4")));
    if (!IFileManager::Get().FileExists(*Path) || !FootagePlayer->OpenFile(Path))
        OnFootageFailed(Path);
}

void AOrionReadyRoomTerminal::OnFootageOpened(FString Url)
{
    UE_LOG(LogTemp, Display, TEXT("Orion flight footage opened: %s"), *Url);
    FootagePlayer->SelectTrack(EMediaPlayerTrack::Audio, INDEX_NONE);
    FootagePlayer->SetLooping(false);
    if (bFootageActive)
    {
        FootagePlayer->Play();
        Display->RequestRenderUpdate();
    }
}

void AOrionReadyRoomTerminal::OnFootageFailed(FString Url)
{
    if (FootagePlayer && bConcertClip)
    {
        bConcertUnavailable = true;
        PlayWallClip(false);
        return;
    }
    UE_LOG(LogTemp, Warning, TEXT("Orion flight footage could not open %s"), *Url);
    Display->SetSlateWidget(FrameWallDisplay(
        SNew(STextBlock).Text(INVTEXT("Flight footage unavailable"))
            .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 34))));
    if (bFootageActive)
        Display->RequestRenderUpdate();
}

void AOrionReadyRoomTerminal::SetCabinMap(bool bSector)
{
    if (!bCabinLibrary)
        return;
    Screen = bSector ? EOrionReadyRoomScreen::Region : EOrionReadyRoomScreen::System;
    if (LiveMap) LiveMap->SetMapPresentationActive(false);
    LiveMap = nullptr;
    DisplayData.Reset();
    UpdateLiveDisplay(nullptr);
}

void AOrionReadyRoomTerminal::CycleContent()
{
    GetWorldTimerManager().ClearTimer(FootageVisibilityTimer);
    bFootageActive = false;
    if (FootagePlayer)
    {
        FootagePlayer->OnEndReached.RemoveDynamic(this, &AOrionReadyRoomTerminal::AdvanceWallClip);
        FootagePlayer->Close();
        FootagePlayer = nullptr;
    }
    if (LiveMap) LiveMap->SetMapPresentationActive(false);
    LiveMap = nullptr;
    DisplayData.Reset();
    WallRows.Reset();
    WallRowsKey.Reset();
    Display->SetRedrawTime(1.f);
    Display->SetTintColorAndOpacity(FLinearColor(32.f, 32.f, 32.f, 1.f));
    switch (Screen)
    {
    case EOrionReadyRoomScreen::System: Screen = EOrionReadyRoomScreen::Region; break;
    case EOrionReadyRoomScreen::Region: Screen = EOrionReadyRoomScreen::SectorOOB; break;
    case EOrionReadyRoomScreen::SectorOOB: Screen = EOrionReadyRoomScreen::Footage; break;
    default: Screen = EOrionReadyRoomScreen::System; break;
    }
    if (Screen == EOrionReadyRoomScreen::Footage)
    {
        StartFootage();
    }
    else
        UpdateLiveDisplay(nullptr);
}

void AOrionReadyRoomTerminal::UpdateWallRows(const FText& Title, const TArray<FString>& Rows)
{
    if (!WallRows)
    {
        FrameTitle->SetText(Title);
        Display->SetSlateWidget(FrameWallDisplay(
            SNew(SVerticalBox)
            + SVerticalBox::Slot().FillHeight(1.f)[SAssignNew(WallRows, SVerticalBox)]
            + SVerticalBox::Slot().AutoHeight().Padding(10.f)
            [SNew(STextBlock).Text(bSelectableContent ? INVTEXT("E  NEXT VIEW") : INVTEXT("E  OPEN PANEL"))
                .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 27))
                .ColorAndOpacity(FLinearColor(.38f,.76f,.86f))]));
    }
    const FString Key = FString::Join(Rows, TEXT("\n"));
    if (Key == WallRowsKey)
        return;
    WallRowsKey = Key;
    static const FSlateRoundedBoxBrush RowBackground(FLinearColor(.040f,.095f,.125f), 6.f);
    WallRows->ClearChildren();
    for (int32 Index = 0; Index < Rows.Num(); ++Index)
    {
        WallRows->AddSlot().FillHeight(1.f).Padding(2.f)
        [
            SNew(SBorder).BorderImage(&RowBackground).Padding(FMargin(16, 5))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,24,0)
                [SNew(STextBlock).Text(FText::AsNumber(Index + 1))
                    .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 28))
                    .ColorAndOpacity(FLinearColor(.38f,.76f,.86f))]
                + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
                [SNew(STextBlock).Text(FText::FromString(Rows[Index]))
                    .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 34))
                    .ColorAndOpacity(FLinearColor(.81f,.92f,.96f))]
            ]
        ];
    }
    Display->RequestRedraw();
}

void AOrionReadyRoomTerminal::UpdateLoadoutScreen(const Ship* Pilot)
{
    FrameTitle->SetText(INVTEXT("FIGHTER LOADOUT"));
    APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    if (!Controller)
        return;

    if (!LoadoutEditor.IsValid() && Pilot)
    {
        TArray<UUserWidget*> Widgets;
        UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Widgets, UMissionBriefingDlg::StaticClass(), false);
        for (UUserWidget* Widget : Widgets)
            if (auto* Briefing = Cast<UMissionBriefingDlg>(Widget); Briefing && Briefing->GetOwningPlayer() == Controller)
                if (auto* Editor = Briefing->GetOrionLoadoutEditor())
                {
                    LoadoutEditor = Editor;
                    break;
                }
    }
    if (!LoadoutPreview)
    {
        // Widget components paint during the live world's tick. Use an image capture
        // so the wall cannot tick an embedded UViewport while that tick is active.
        LoadoutPreview = MakeShared<FShipMFDPreview>();
        const TSharedPtr<FShipMFDPreview> Preview = LoadoutPreview;
        Display->SetSlateWidget(FrameWallDisplay(
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(.47f).VAlign(VAlign_Center).Padding(12.f)
            [
                SAssignNew(DisplayData, STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 34))
                    .ColorAndOpacity(FLinearColor(.88f, .94f, 1.f)).AutoWrapText(true)
            ]
            + SHorizontalBox::Slot().FillWidth(.53f)
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
                [SNew(SImage).Image_Lambda([Preview]() -> const FSlateBrush*
                    { return Preview->IsReady() ? &Preview->GetBrush() : nullptr; })]
            ]));
    }

    UMissionWeaponDlg* Editor = LoadoutEditor.Get();
    LoadoutPreview->SetDesign(Pilot && Editor ? Editor->GetTerminalShipDesign() : nullptr);

    const FText LoadoutText = Pilot ? FText::Format(INVTEXT("{0}\n\nPRESET\n{1}\n\nPRIMARY\n{2}\n\nSECONDARY\n{3}"),
        FText::FromString(UTF8_TO_TCHAR(Pilot->Design() ? Pilot->Design()->DisplayName() : Pilot->GetShipClassName())),
        Editor ? Editor->GetTerminalCurrentPreset() : INVTEXT("Awaiting loadout"),
        Pilot->GetPrimary() ? FText::FromString(UTF8_TO_TCHAR(Pilot->GetPrimary()->GetName())) : INVTEXT("None"),
        Pilot->GetSecondary() ? FText::FromString(UTF8_TO_TCHAR(Pilot->GetSecondary()->GetName())) : INVTEXT("None"))
        : INVTEXT("No fighter assigned");
    if (!DisplayData->GetText().EqualTo(LoadoutText))
    {
        DisplayData->SetText(LoadoutText);
        Display->RequestRedraw();
    }
}

void AOrionReadyRoomTerminal::SetBriefingPage(const FText& Page)
{
    if (!BriefingPage)
    {
        if (LiveMap) LiveMap->SetMapPresentationActive(false);
        DisplayBeforeBriefing = Display->GetSlateWidget();
        Display->SetSlateWidget(FrameWallDisplay(
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(52.f, 40.f, 52.f, 28.f)
            [
                SNew(STextBlock).Text(INVTEXT("SQUADRON BRIEFING"))
                .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 56))
            ]
            + SVerticalBox::Slot().FillHeight(1.f).VAlign(VAlign_Center).Padding(52.f, 0.f, 52.f, 40.f)
            [
                SAssignNew(BriefingPage, STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 44))
                .WrapTextAt(1120.f)
            ]));
    }
    BriefingPage->SetText(Page);
    Display->RequestRedraw();
}

void AOrionReadyRoomTerminal::ClearBriefingPage()
{
    if (!BriefingPage)
        return;

    Display->SetSlateWidget(MoveTemp(DisplayBeforeBriefing));
    BriefingPage.Reset();
    UpdateLiveDisplay(nullptr);
}

void AOrionReadyRoomTerminal::UpdateElectricalDamageEffect(Ship& Carrier)
{
    if (GetNetMode() == NM_DedicatedServer || GUsingNullRHI)
        return;

    bool bElectricalFault = false;
    for (ListIter<SimSystem> System = Carrier.GetSystems(); ++System;)
    {
        if ((System->GetType() == SYSTEM_CATEGORY::POWER_SOURCE || System->GetType() == SYSTEM_CATEGORY::SENSOR) &&
            (System->GetStatus() == SYSTEM_STATUS::CRITICAL || System->GetStatus() == SYSTEM_STATUS::DESTROYED))
        {
            bElectricalFault = true;
            break;
        }
    }
    if (bElectricalFault && !DamageSparks)
    {
        static const TSoftObjectPtr<UNiagaraSystem> Sparks(FSoftObjectPath(
            TEXT("/Game/Advanced_Space_Fx_Pack1/FX/Sparks_Fuze/NS_Fuse_01.NS_Fuse_01")));
        if (auto* Effect = Sparks.LoadSynchronous())
            DamageSparks = UNiagaraFunctionLibrary::SpawnSystemAttached(Effect, GetRootComponent(), NAME_None,
                FVector(10, 0, -20), FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, false);
    }
    else if (!bElectricalFault && DamageSparks)
    {
        DamageSparks->DestroyComponent();
        DamageSparks = nullptr;
    }
}

void AOrionReadyRoomTerminal::UpdateLiveDisplay(Ship* Pilot)
{
    if (BriefingPage)
        return;
    // A room's live chart can own a separate 3D preview scene. Suspend it
    // once the cockpit camera leaves the room, even while the carrier is loaded.
    constexpr float ChartRange = 3000.f;
    const bool bChart = Screen == EOrionReadyRoomScreen::System ||
        Screen == EOrionReadyRoomScreen::Region || Screen == EOrionReadyRoomScreen::SectorOOB;
    // Initial construction still fills the board. Skip later background
    // rebuilds of distant ship-owned displays, including fleet radar queries.
    // Explicitly ranged charts must keep receiving their deactivation update.
    if (!bChart && DisplayRange <= 0.f && HasActorBegunPlay() && GetOwner() &&
        GetNetMode() == NM_Standalone && GetWorld()->GetNumPlayerControllers() == 1)
    {
        const auto* LocalPC = GetWorld()->GetFirstPlayerController();
        if (LocalPC && LocalPC->PlayerCameraManager &&
            FVector::DistSquared(LocalPC->PlayerCameraManager->GetCameraLocation(), GetActorLocation()) >
                FMath::Square(7000.))
            return;
    }
    const float ActiveRange = DisplayRange > 0.f ? DisplayRange : (bChart ? ChartRange : 0.f);
    const APlayerController* Controller = ActiveRange > 0.f ? GetWorld()->GetFirstPlayerController() : nullptr;
    const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager : nullptr;
    const bool bInRange = ActiveRange <= 0.f || (Camera &&
        FVector::DistSquared(Camera->GetCameraLocation(), GetActorLocation()) <= FMath::Square(ActiveRange));
    if (bChart)
    {
        Display->SetTickWhenOffscreen(false);
        Display->SetManuallyRedraw(true);
        const FVector FromCamera = Camera ? GetActorLocation() - Camera->GetCameraLocation() : FVector::ZeroVector;
        const bool bActive = bInRange && Camera &&
            FVector::DotProduct(FromCamera, Camera->GetCameraRotation().Vector()) > 0.0;
        Display->SetTickMode(bActive ? ETickMode::Enabled : ETickMode::Disabled);
        if (LiveMap)
            LiveMap->SetMapPresentationActive(bActive);
        if (!bActive)
            return;
    }
    else if (DisplayRange > 0.f)
    {
        Display->SetVisibility(bInRange);
        if (!bInRange)
            return;
    }

    const TCHAR* Heading = TEXT("FLIGHT OPERATIONS");
    FString Data;
    const auto* Carrier = Cast<AShipActor>(GetOwner());
    Ship* CarrierShip = Carrier ? Carrier->GetRuntimeShip() : nullptr;
    if (!CarrierShip && !Pilot &&
        (Screen == EOrionReadyRoomScreen::System || Screen == EOrionReadyRoomScreen::Region ||
         Screen == EOrionReadyRoomScreen::SectorOOB))
    {
        if (auto* Simulation = Sim::GetSim())
            if (Ship* ActivePilot = Simulation->GetPlayerShip())
                if (const auto* Presentation = ActivePilot->GetNativePresentation();
                    Presentation && Presentation->GetWorld() == GetWorld())
                {
                    Pilot = ActivePilot;
                    CarrierShip = Pilot->GetCarrier();
                }
    }
    Ship* Source = ((bDisplayOnly || bSelectableContent) && CarrierShip) ? CarrierShip : Pilot ? Pilot : CarrierShip;
    SimRegion* Region = Source ? Source->GetRegion() : nullptr;
    StarSystem* System = Region ? Region->GetSystem() : nullptr;
    switch (Screen)
    {
    case EOrionReadyRoomScreen::ShipStore:
        UpdateWallRows(INVTEXT("SHIP STORE"), {TEXT("D11-F07-P-17"), TEXT("E  Browse ship supplies")});
        return;
    case EOrionReadyRoomScreen::Loadout:
        UpdateLoadoutScreen(Pilot);
        return;
    case EOrionReadyRoomScreen::Agents:
    {
        Heading = TEXT("MISSIONS");
        TArray<int32> MissionIds;
        auto* Instance = GetGameInstance();
        auto* Catalog = Instance ? Instance->GetSubsystem<UAgentCatalogSubsystem>() : nullptr;
        if (Catalog)
        {
            for (const auto& Entry : Catalog->GetCatalog())
            {
                if (!Catalog->CanContact(Entry.Key))
                    continue;
                const auto Offered = Entry.Value.Class == EAgentClass::Training
                    ? Entry.Value.MissionIds : Catalog->GetEligibleMissions(Entry.Key);
                for (int32 Id : Offered)
                    if (!MissionIds.Contains(Id) && Catalog->IsOrionMission(Id))
                        MissionIds.Add(Id);
            }
            MissionIds.Sort();
            constexpr int32 MissionsPerPage = 10;
            const int32 Pages = FMath::Max(1, FMath::DivideAndRoundUp(MissionIds.Num(), MissionsPerPage));
            const int32 Page = FMath::FloorToInt(GetWorld()->GetTimeSeconds() / 8.0) % Pages;
            const int32 End = FMath::Min(MissionIds.Num(), (Page + 1) * MissionsPerPage);
            for (int32 Index = Page * MissionsPerPage; Index < End; ++Index)
            {
                if (!Data.IsEmpty())
                    Data += TEXT("\n");
                Data += Catalog->GetMissionTitle(MissionIds[Index]).ToString();
            }
        }
        TArray<FString> Rows;
        Data.ParseIntoArrayLines(Rows);
        if (Rows.IsEmpty())
            Rows.Add(TEXT("No Orion missions available"));
        UpdateWallRows(INVTEXT("MISSIONS"), Rows);
        return;
    }
    case EOrionReadyRoomScreen::System:
        Heading = TEXT("SYSTEM MAP");
        if (System)
            Data = FString::Printf(TEXT("%s\n%d charted regions"),
                UTF8_TO_TCHAR(System->GetName()), System->GetRegions().size());
        break;
    case EOrionReadyRoomScreen::Region:
        Heading = TEXT("SECTOR MAP");
        if (Region)
            Data = FString::Printf(TEXT("%s\n%d tracked vessels"),
                UTF8_TO_TCHAR(Region->GetName()), Region->GetShips().size());
        break;
    case EOrionReadyRoomScreen::SectorOOB:
    {
        auto Rows = Source && Region ? ReadOrionSectorOOB(*Source) : TArray<FString>();
        Rows.SetNum(FMath::Min(Rows.Num(), 8));
        if (Rows.IsEmpty())
            Rows.Add(Region ? TEXT("No allied forces in sector") : TEXT("Awaiting sector data"));
        UpdateWallRows(INVTEXT("SECTOR ORDER OF BATTLE"), Rows);
        return;
    }
    case EOrionReadyRoomScreen::BridgeRadar:
        FrameTitle->SetText(INVTEXT("TACTICAL RADAR"));
        if (!BridgeRadar)
        {
            Display->SetSlateWidget(FrameWallDisplay(
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [SAssignNew(DisplayData, STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 36))]
                + SVerticalBox::Slot().FillHeight(1.f)[SAssignNew(BridgeRadar, SOrionBridgeRadar)]));
        }
        BridgeRadar->Refresh(CarrierShip);
        DisplayData->SetText(CarrierShip
            ? FText::Format(INVTEXT("100 KM  /  {0} TRACKS"), FText::AsNumber(BridgeRadar->NumTracks()))
            : INVTEXT("100 KM  /  SENSOR LINK OFFLINE"));
        Display->RequestRedraw();
        return;

    case EOrionReadyRoomScreen::BridgeFlightOps:
    {
        TArray<FString> Rows;
        if (!CarrierShip)
        {
            Rows.Add(TEXT("Flight operations link offline"));
        }
        else
        {
            Ship* Fighter = Pilot != CarrierShip ? Pilot : nullptr;
            int32 Ready = 0, Queued = 0, Launching = 0, Inbound = 0;
            ListIter<FlightDeck> Deck = CarrierShip->GetFlightDecks();
            while (++Deck)
            {
                FlightDeck& Flight = *Deck.value();
                Inbound += Flight.GetRecoveryQueue().size();
                for (int32 Slot = 0; Slot < Flight.NumSlots(); ++Slot)
                {
                    const int32 State = Flight.State(Slot);
                    Ready += State == FlightDeck::READY;
                    Queued += State == FlightDeck::QUEUED || State == FlightDeck::LOCKED;
                    Launching += State == FlightDeck::LAUNCH;
                }
            }
            if (Fighter)
            {
                Rows.Add(FString::Printf(TEXT("TRACKING  %s"), UTF8_TO_TCHAR(Fighter->GetName())));
                Rows.Add(DescribeFlightOpsLocation(*CarrierShip, *Fighter));
                if (Fighter->GetRegion() && Fighter->GetRegion() == CarrierShip->GetRegion())
                    Rows.Add(FString::Printf(TEXT("RANGE FROM %s  %.1f km"), *FleetRegister::CarrierPanel(CarrierShip).Label,
                        FVector::Distance(Fighter->GetLocation(), CarrierShip->GetLocation()) / 1000.0));
            }
            else
            {
                Rows.Add(TEXT("No player aircraft tracked"));
            }
            Rows.Add(FString::Printf(TEXT("READY %02d    QUEUED %02d"), Ready, Queued));
            Rows.Add(FString::Printf(TEXT("LAUNCHING %02d    INBOUND %02d"), Launching, Inbound));
        }
        UpdateWallRows(INVTEXT("FLIGHT OPERATIONS"), Rows);
        return;
    }

    case EOrionReadyRoomScreen::BridgeSystems:
        Heading = TEXT("SHIP SYSTEMS");
        if (CarrierShip)
        {
            auto& Queue = CarrierShip->RepairQueue();
            const int32 Assigned = CarrierShip->AutoRepair() ? FMath::Min(Queue.size(), CarrierShip->RepairTeams()) : 0;
            Data = FString::Printf(TEXT("HULL INTEGRITY       %d%%\nSHIELD STRENGTH      %d%%\nREACTORS FITTED     %d\n"
                "DAMAGE CONTROL   %d ACTIVE / %d WAITING"),
                CarrierShip->GetHullStrength(), CarrierShip->GetShieldStrength(), CarrierShip->GetReactors().size(),
                Assigned, Queue.size() - Assigned);
            if (Assigned && Queue[0])
                Data += FString::Printf(TEXT("\n%hs   %.0f%% AVAILABLE"), Queue[0]->GetName(), Queue[0]->GetAvailability());
        }
        break;

    case EOrionReadyRoomScreen::BridgeWeapons:
    case EOrionReadyRoomScreen::BridgeDamage:
        Heading = Screen == EOrionReadyRoomScreen::BridgeWeapons ? TEXT("WEAPONS STATUS") : TEXT("DAMAGE CONTROL");
        if (CarrierShip)
        {
            TArray<SSWDamagePanel::FCell> Cells;
            SSWDamagePanel::Build(CarrierShip, Cells);
            TArray<FString> Rows;
            if (Screen == EOrionReadyRoomScreen::BridgeDamage)
            {
                UpdateElectricalDamageEffect(*CarrierShip);
                Rows.Add(FString::Printf(TEXT("HULL %d%%   SHIELDS %d%%   REPAIR TEAMS %d"),
                    CarrierShip->GetHullStrength(), CarrierShip->GetShieldStrength(), CarrierShip->RepairTeams()));
                auto& Queue = CarrierShip->RepairQueue();
                for (int32 Index = 0; Index < Queue.size(); ++Index)
                    if (const auto* Repair = Queue[Index])
                        Rows.Add(FString::Printf(TEXT("%hs / %.0f%% / %s"), Repair->GetName(), Repair->GetAvailability(),
                            CarrierShip->AutoRepair() && Index < CarrierShip->RepairTeams()
                            ? TEXT("TEAM WORKING") : TEXT("WAITING")));
            }
            for (const auto& Cell : Cells)
            {
                if (Cell.Status < 0 || (Cell.WeaponSlot > 0) != (Screen == EOrionReadyRoomScreen::BridgeWeapons))
                    continue;
                const TCHAR* Status = TEXT("NOMINAL");
                switch (static_cast<SYSTEM_STATUS>(Cell.Status))
                {
                case SYSTEM_STATUS::DESTROYED: Status = TEXT("DESTROYED"); break;
                case SYSTEM_STATUS::CRITICAL: Status = TEXT("CRITICAL"); break;
                case SYSTEM_STATUS::DEGRADED: Status = TEXT("DEGRADED"); break;
                case SYSTEM_STATUS::MAINT: Status = TEXT("MAINTENANCE"); break;
                default: break;
                }
                Rows.Add(FString::Printf(TEXT("%s   /   %s"), *Cell.Label, Status));
            }
            if (Rows.IsEmpty())
                Data = TEXT("No systems fitted");
            else
            {
                constexpr int32 RowsPerPage = 8;
                const int32 Pages = FMath::DivideAndRoundUp(Rows.Num(), RowsPerPage);
                const int32 Page = FMath::FloorToInt(GetWorld()->GetTimeSeconds() / 8.0) % Pages;
                const int32 First = Page * RowsPerPage;
                for (int32 Index = First; Index < FMath::Min(First + RowsPerPage, Rows.Num()); ++Index)
                {
                    if (!Data.IsEmpty())
                        Data += TEXT("\n");
                    Data += Rows[Index];
                }
                if (Pages > 1)
                    Data += FString::Printf(TEXT("\nPAGE %d / %d"), Page + 1, Pages);
            }
        }
        break;

    case EOrionReadyRoomScreen::BridgeSensors:
        Heading = TEXT("SENSOR MONITOR");
        if (CarrierShip)
            Data = FString::Printf(TEXT("%s\nDETECTED CONTACTS   %02d\nSECTOR   %s"),
                CarrierShip->GetSensor() ? TEXT("SENSOR ARRAY FITTED") : TEXT("NO SENSOR ARRAY"),
                CarrierShip->GetNumContacts(), Region ? UTF8_TO_TCHAR(Region->GetName()) : TEXT("UNAVAILABLE"));
        break;

    case EOrionReadyRoomScreen::Wayfinding:
        Heading = TEXT("WAYFINDING");
        Data = GetWayfindingMessage().ToString();
        break;

    case EOrionReadyRoomScreen::Footage:
        return;
    case EOrionReadyRoomScreen::Sorties:
    {
        FrameTitle->SetText(INVTEXT("PILOT SORTIE BOARD"));
        const TArray<FSortieRow> Rows = Carrier && Carrier->GetRuntimeShip()
            ? ReadOrionSortieBoard(*Carrier->GetRuntimeShip(), GetGameInstance()) : TArray<FSortieRow>();
        constexpr int32 RowsPerPage = 12;
        const int32 Pages = FMath::Max(1, FMath::DivideAndRoundUp(Rows.Num(), RowsPerPage));
        const int32 Page = FMath::FloorToInt(GetWorld()->GetTimeSeconds() / 8.0) % Pages;
        FString Key = FString::Printf(TEXT("%d/%d"), Page, Pages);
        for (int32 Index = Page * RowsPerPage; Index < FMath::Min(Rows.Num(), (Page + 1) * RowsPerPage); ++Index)
        {
            const FSortieRow& Row = Rows[Index];
            Key += FString::Printf(TEXT("\n%s|%s|%s|%s|%s|%d|%d"), *Row.Pilot, *Row.Callsign, *Row.Rank, *Row.Fighter, *Row.Status, Row.Kills, Row.Sorties);
        }
        if (!SortieTable)
            Display->SetSlateWidget(FrameWallDisplay(SAssignNew(SortieTable, SVerticalBox)));
        if (SortiePageKey == Key)
            return;
        SortiePageKey = MoveTemp(Key);
        const int32 First = Page * RowsPerPage;
        FillOrionRosterTable(*SortieTable, MakeArrayView(Rows).Slice(First, FMath::Min(Rows.Num() - First, RowsPerPage)));
        SortieTable->AddSlot().FillHeight(1.f).VAlign(VAlign_Bottom).Padding(14.f, 4.f)
        [
            SNew(STextBlock).Text(FText::Format(INVTEXT("PAGE {0} / {1}"), FText::AsNumber(Page + 1), FText::AsNumber(Pages)))
                .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 30))
        ];
        Display->RequestRedraw();
        return;
    }
    }

    const FText Title = Screen == EOrionReadyRoomScreen::Wayfinding
        ? GetWayfindingHeading() : FText::FromString(Heading);
    if (!FrameTitle->Text.EqualTo(Title))
        FrameTitle->SetText(Title);

    if (Region && (Screen == EOrionReadyRoomScreen::System || Screen == EOrionReadyRoomScreen::Region))
    {
        if (!LiveMap && GetWorld()->GetFirstPlayerController())
        {
            UClass* MapClass = Screen == EOrionReadyRoomScreen::Region
                ? UOpsSectorMapDlg::StaticClass() : UOpsSystemMapDlg::StaticClass();
            const FName Key = Screen == EOrionReadyRoomScreen::Region
                ? TEXT("UI.OpsSectorMapPopupClass") : TEXT("UI.OpsSystemMapPopupClass");
            if (auto* Instance = GetGameInstance())
                if (auto* Registry = Instance->GetSubsystem<UStarshatterAssetRegistrySubsystem>())
                    if (UClass* Registered = Registry->GetWidgetClass(Key).Get();
                        Registered && Registered->IsChildOf(MapClass) && !Registered->HasAnyClassFlags(CLASS_Abstract))
                        MapClass = Registered;
            LiveMap = CreateWidget<UNavigationDlg>(GetWorld()->GetFirstPlayerController(), MapClass);
            if (LiveMap)
            {
                LiveMap->SetTerminalView(Screen == EOrionReadyRoomScreen::Region);
                Display->SetSlateWidget(FrameWallDisplay(
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(4.f, 2.f, 4.f, 8.f)
                        [SAssignNew(DisplayData, STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 38))
                            .ColorAndOpacity(FLinearColor(.78f, .9f, 1.f))]
                        + SVerticalBox::Slot().FillHeight(1.f)[LiveMap->MakeWallDisplay()]
                    ));
            }
        }
        if (LiveMap)
        {
            if (DisplayData) DisplayData->SetText(FText::FromString(Data.Replace(TEXT("\n"), TEXT("  /  "))));
            LiveMap->RefreshTerminalMap();
            Display->RequestRedraw();
            return;
        }
    }

    if (!DisplayData.IsValid())
    {
        Display->SetSlateWidget(FrameWallDisplay(
                SNew(SVerticalBox)
                + SVerticalBox::Slot().FillHeight(1)
                [SAssignNew(DisplayData, STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), Screen == EOrionReadyRoomScreen::Wayfinding ? 68 :
                        (bDisplayOnly || Screen == EOrionReadyRoomScreen::Agents ? 38 : 56)))
                    .ColorAndOpacity(FLinearColor(.78f, .9f, 1.f))]
                + SVerticalBox::Slot().AutoHeight()
                [SNew(STextBlock).Text(bDisplayOnly ? FText::GetEmpty() : INVTEXT("E  OPEN PANEL"))
                    .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 38))
                    .ColorAndOpacity(FLinearColor(.5f, .8f, .94f))]
            ));
    }

    const FText NewData = FText::FromString(Data.IsEmpty() ? TEXT("Awaiting live data") : Data);
    if (!DisplayData->GetText().EqualTo(NewData))
    {
        DisplayData->SetText(NewData);
        Display->RequestRedraw();
    }
}

bool AOrionReadyRoomTerminal::IsInRange(const APawn& Pawn) const
{
    return !bDisplayOnly && InteractionZone->IsOverlappingActor(&Pawn);
}

void AOrionReadyRoomTerminal::ShowPrompt(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent*,
                                         int32, bool, const FHitResult&)
{
    const auto* Pawn = Cast<APawn>(Other);
    auto* Player = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
    auto* LocalPlayer = Player ? Player->GetLocalPlayer() : nullptr;
    if (bDisplayOnly || !LocalPlayer || !LocalPlayer->ViewportClient || Prompt.IsValid())
        return;

    PromptPlayer = LocalPlayer;
    const TWeakObjectPtr<APlayerController> PromptController(Player);
    Prompt = SNew(SOverlay).Visibility_Lambda([PromptController]()
    {
        const auto* Controller = PromptController.Get();
        if (!Controller)
            return EVisibility::Collapsed;

        const auto* Pilot = Cast<AStarshatterWarsCharacter>(Controller->GetPawn());
        return Pilot && Pilot->IsOrionActionMenuOpen() ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
    })
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0, 0, 0, 40)
        [
            SNew(SBorder).Padding(FMargin(18, 8)).BorderBackgroundColor(FLinearColor(.025f, .045f, .06f, .95f))
            [SAssignNew(PromptText, STextBlock).Text(INVTEXT("Press E to interact"))]
        ];
    LocalPlayer->ViewportClient->AddViewportWidgetForPlayer(LocalPlayer, Prompt.ToSharedRef(), 10);
}

void AOrionReadyRoomTerminal::HidePrompt(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent*, int32)
{
    const auto* Pawn = Cast<APawn>(Other);
    const auto* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
    if (Controller && Controller->GetLocalPlayer() == PromptPlayer.Get())
        ClearPrompt();
}

void AOrionReadyRoomTerminal::ClearPrompt()
{
    if (auto* Player = PromptPlayer.Get(); Player && Player->ViewportClient && Prompt.IsValid())
        Player->ViewportClient->RemoveViewportWidgetForPlayer(Player, Prompt.ToSharedRef());
    Prompt.Reset();
    PromptText.Reset();
    PromptPlayer.Reset();
}

void AOrionReadyRoomTerminal::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(StreamedMonitorRefresh);
    GetWorldTimerManager().ClearTimer(FootageVisibilityTimer);
    ClearPrompt();
    if (FootagePlayer)
    {
        FootagePlayer->OnEndReached.RemoveDynamic(this, &AOrionReadyRoomTerminal::AdvanceWallClip);
        FootagePlayer->Close();
        Display->SetSlateWidget(nullptr);
    }
    if (LoadoutPreview)
    {
        Display->SetSlateWidget(nullptr);
        LoadoutPreview.Reset();
    }
    Super::EndPlay(Reason);
}

bool AOrionReadyRoomTerminal::Activate(APlayerController& Player, bool bSeatedAtTerminal)
{
    if (bDisplayOnly || !Player.GetPawn() || (!bSeatedAtTerminal && !IsInRange(*Player.GetPawn())))
        return false;

    if (Screen == EOrionReadyRoomScreen::Wayfinding)
    {
        auto* Guide = Player.GetPawn()->FindComponentByClass<UOrionDeckGuide>();
        if (!Guide) return false;
        Guide->Toggle();
        return true;
    }

    if (bSelectableContent)
    {
        CycleContent();
        return true;
    }

    TArray<UUserWidget*> Screens;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Screens, UMissionBriefingDlg::StaticClass(), false);
    for (UUserWidget* Widget : Screens)
        if (auto* Briefing = Cast<UMissionBriefingDlg>(Widget); Briefing && Briefing->GetOwningPlayer() == &Player)
            if (Briefing->OpenOrionReadyRoomTerminal(bCabinLibrary ? EOrionReadyRoomScreen::CabinLibrary : Screen, this))
            {
                ClearPrompt();
                return true;
            }

    if (PromptText)
        PromptText->SetText(INVTEXT("This console needs a live Orion pilot session."));
    return false;
}
