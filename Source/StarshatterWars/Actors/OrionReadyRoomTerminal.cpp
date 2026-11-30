#include "OrionReadyRoomTerminal.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/BoxComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/WidgetComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "Misc/Paths.h"
#include "Widgets/Images/SImage.h"
#include "UObject/ConstructorHelpers.h"
#include "AgentCatalogSubsystem.h"
#include "Engine/GameInstance.h"
#include "Ship.h"
#include "OrionSortieBoard.h"
#include "OpsTerminalDialogs.h"
#include "StarshatterAssetRegistrySubsystem.h"
#include "ShipActor.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "Weapon.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "MissionBriefingDlg.h"
#include "MissionWeaponDlg.h"
#include "ShipMFDPreview.h"
#include "ShipDesign.h"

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
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> HousingMesh(
        TEXT("/Game/Models/Orion/LaunchBay/SM_OfficeDesk_Screen_16x9.SM_OfficeDesk_Screen_16x9"));
    MonitorHousing->SetStaticMesh(HousingMesh.Object);
    // The source screen faces +Y. Rotate it into the aisle and center its glass on LiveDisplay.
    MonitorHousing->SetRelativeRotation(FRotator(0, 90, 0));
    MonitorHousing->SetRelativeLocation(FVector(42.0, 0, -19.75));
    MonitorHousing->SetRelativeScale3D(FVector(5.35, 1.0, 5.35));

    auto* HousingCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("HousingCollision"));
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
    Display->SetTickWhenOffscreen(true);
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
    return FrameDisplay(
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(10.f, 0.f, 10.f, 12.f)
        [
            SNew(STextBlock)
                .Text_Lambda([Title]() { return Title.IsValid() ? Title->Text : FText::GetEmpty(); })
                .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 38))
                .ColorAndOpacity(FLinearColor(.55f, .85f, .94f))
        ]
        + SVerticalBox::Slot().FillHeight(1.f)
        [Content]);
}

void AOrionReadyRoomTerminal::BeginPlay()
{
    Super::BeginPlay();
    if (Screen == EOrionReadyRoomScreen::Footage)
    {
        InteractionZone->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        StartFootage();
    }
    else
        UpdateLiveDisplay(nullptr);
}

void AOrionReadyRoomTerminal::StartFootage()
{
    FrameTitle->SetText(INVTEXT("FLIGHT FOOTAGE"));
    if (GetNetMode() == NM_DedicatedServer)
        return;

    FootagePlayer = NewObject<UMediaPlayer>(this);
    FootagePlayer->PlayOnOpen = true;
    FootagePlayer->SetLooping(true);
    FootagePlayer->SetNativeVolume(0.f);
    FootageTexture = NewObject<UMediaTexture>(this);
    FootageTexture->SetMediaPlayer(FootagePlayer);
    FootageTexture->UpdateResource();
    FootageBrush = MakeShared<FSlateBrush>();
    FootageBrush->DrawAs = ESlateBrushDrawType::Image;
    FootageBrush->SetResourceObject(FootageTexture);
    FootageBrush->SetImageSize(FVector2D(DisplayWidth, DisplayHeight));
    Display->SetTintColorAndOpacity(FLinearColor::White);
    Display->SetRedrawTime(0.f);
    Display->SetSlateWidget(FrameWallDisplay(
        SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
        [SNew(SImage).Image(FootageBrush.Get())]));
    FootagePlayer->OnMediaOpened.AddDynamic(this, &AOrionReadyRoomTerminal::OnFootageOpened);
    FootagePlayer->OnMediaOpenFailed.AddDynamic(this, &AOrionReadyRoomTerminal::OnFootageFailed);
    const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("Movies/Menu/BattleAttract.mp4"));
    if (!FootagePlayer->OpenFile(Path))
        OnFootageFailed(Path);
}

void AOrionReadyRoomTerminal::OnFootageOpened(FString)
{
    FootagePlayer->SelectTrack(EMediaPlayerTrack::Audio, INDEX_NONE);
    FootagePlayer->SetLooping(true);
    FootagePlayer->Play();
    Display->RequestRedraw();
}

void AOrionReadyRoomTerminal::OnFootageFailed(FString Url)
{
    UE_LOG(LogTemp, Warning, TEXT("Orion flight footage could not open %s"), *Url);
    Display->SetSlateWidget(FrameWallDisplay(
        SNew(STextBlock).Text(INVTEXT("Flight footage unavailable"))
            .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 34))));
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

void AOrionReadyRoomTerminal::UpdateLiveDisplay(Ship* Pilot)
{
    const TCHAR* Heading = TEXT("FLIGHT OPERATIONS");
    FString Data;
    const auto* Carrier = Cast<AShipActor>(GetOwner());
    Ship* Source = Pilot ? Pilot : Carrier ? Carrier->GetRuntimeShip() : nullptr;
    SimRegion* Region = Source ? Source->GetRegion() : nullptr;
    StarSystem* System = Region ? Region->GetSystem() : nullptr;
    switch (Screen)
    {
    case EOrionReadyRoomScreen::Loadout:
        UpdateLoadoutScreen(Pilot);
        return;
    case EOrionReadyRoomScreen::Agents:
    {
        Heading = TEXT("ORION MISSIONS");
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
        if (Data.IsEmpty())
            Data = TEXT("No Orion missions available");
        break;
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
        Heading = TEXT("SECTOR ORDER OF BATTLE");
        if (Source && Region)
        {
            Data = UTF8_TO_TCHAR(Region->GetName());
            const auto Rows = ReadOrionSectorOOB(*Source);
            for (int32 Index = 0; Index < FMath::Min(Rows.Num(), 6); ++Index)
                Data += TEXT("\n") + Rows[Index];
            if (Rows.IsEmpty()) Data += TEXT("\nNo allied forces in sector");
        }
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

    const FText Title = FText::FromString(Heading);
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
                [SAssignNew(DisplayData, STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), Screen == EOrionReadyRoomScreen::Agents ? 38 : 56))
                    .ColorAndOpacity(FLinearColor(.78f, .9f, 1.f))]
                + SVerticalBox::Slot().AutoHeight()
                [SNew(STextBlock).Text(INVTEXT("E  OPEN PANEL"))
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
    return InteractionZone->IsOverlappingActor(&Pawn);
}

void AOrionReadyRoomTerminal::ShowPrompt(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent*,
                                         int32, bool, const FHitResult&)
{
    const auto* Pawn = Cast<APawn>(Other);
    auto* Player = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
    auto* LocalPlayer = Player ? Player->GetLocalPlayer() : nullptr;
    if (!LocalPlayer || !LocalPlayer->ViewportClient || Prompt.IsValid())
        return;

    PromptPlayer = LocalPlayer;
    Prompt = SNew(SOverlay).Visibility(EVisibility::HitTestInvisible)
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
    ClearPrompt();
    if (FootagePlayer)
    {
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

bool AOrionReadyRoomTerminal::Activate(APlayerController& Player)
{
    if (!Player.GetPawn() || !IsInRange(*Player.GetPawn()))
        return false;

    TArray<UUserWidget*> Screens;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Screens, UMissionBriefingDlg::StaticClass(), false);
    for (UUserWidget* Widget : Screens)
        if (auto* Briefing = Cast<UMissionBriefingDlg>(Widget); Briefing && Briefing->GetOwningPlayer() == &Player)
            if (Briefing->OpenOrionReadyRoomTerminal(Screen))
            {
                ClearPrompt();
                return true;
            }

    if (PromptText)
        PromptText->SetText(INVTEXT("This console needs a live Orion pilot session."));
    return false;
}
