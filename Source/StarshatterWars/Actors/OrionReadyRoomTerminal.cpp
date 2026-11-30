#include "OrionReadyRoomTerminal.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/BoxComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/WidgetComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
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
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "MissionBriefingDlg.h"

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
    // World-space screens are tone-mapped with the dim mezzanine camera.
    Display->SetTintColorAndOpacity(FLinearColor(4.f, 4.f, 4.f, 1.f));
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
}

TSharedRef<SWidget> AOrionReadyRoomTerminal::FrameDisplay(TSharedRef<SWidget> Content)
{
    static const FSlateRoundedBoxBrush Frame(FLinearColor(.018f, .034f, .048f),
        8.f, FLinearColor(.16f, .48f, .58f), 2.f);
    return SNew(SBorder).BorderImage(&Frame).Padding(22.f)[Content];
}

void AOrionReadyRoomTerminal::BeginPlay()
{
    Super::BeginPlay();
    UpdateLiveDisplay(nullptr);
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
        Heading = TEXT("FIGHTER LOADOUT");
        if (Pilot) Data = FString::Printf(TEXT("%s\nPrimary  %s\nSecondary  %s"),
            UTF8_TO_TCHAR(Pilot->GetShipClassName()),
            Pilot->GetPrimary() ? UTF8_TO_TCHAR(Pilot->GetPrimary()->GetName()) : TEXT("None"),
            Pilot->GetSecondary() ? UTF8_TO_TCHAR(Pilot->GetSecondary()->GetName()) : TEXT("None"));
        break;
    case EOrionReadyRoomScreen::Agents:
        Heading = TEXT("ORION ASSIGNMENTS");
        if (auto* Instance = GetGameInstance())
            if (const auto* Catalog = Instance->GetSubsystem<UAgentCatalogSubsystem>())
                Data = Catalog->GetCurrentOperationName().ToString();
        if (Data.IsEmpty()) Data = TEXT("Awaiting assignment");
        break;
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
    case EOrionReadyRoomScreen::Sorties:
    {
        Heading = TEXT("PILOT SORTIE BOARD");
        if (Source)
        {
            const TArray<FSortieRow> Rows = ReadOrionSortieBoard(Source->GetIFF(), GetGameInstance());
            Data = TEXT("PILOT                         KILLS   SORTIES");
            for (int32 Index = 0; Index < FMath::Min(Rows.Num(), 6); ++Index)
            {
                const FSortieRow& Row = Rows[Index];
                Data += FString::Printf(TEXT("\n%-24s   %5d   %7d"), *Row.Pilot.Left(24), Row.Kills, Row.Sorties);
            }
            if (Rows.IsEmpty()) Data += TEXT("\nNo sorties recorded");
        }
        break;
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
                Display->SetSlateWidget(FrameDisplay(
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
        Display->SetSlateWidget(FrameDisplay(
                SNew(SVerticalBox)
                + SVerticalBox::Slot().FillHeight(1)
                [SAssignNew(DisplayData, STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 56))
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
