#include "OrionReadyRoomTerminal.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/BoxComponent.h"
#include "Components/WidgetComponent.h"
#include "AgentCatalogSubsystem.h"
#include "Engine/GameInstance.h"
#include "Ship.h"
#include "SimEvent.h"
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

    Display = CreateDefaultSubobject<UWidgetComponent>(TEXT("LiveDisplay"));
    Display->SetupAttachment(GetRootComponent());
    Display->SetWidgetSpace(EWidgetSpace::World);
    Display->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Display->SetRelativeLocation(FVector(27, 0, 0));
    Display->SetRelativeRotation(FRotator(0, 180, 0));
    Display->SetRelativeScale3D(FVector(.34));
    Display->SetDrawSize(FVector2D(900, 480));
    Display->SetTwoSided(true);
    Display->SetManuallyRedraw(true);
    Display->SetVisibility(false);
}

void AOrionReadyRoomTerminal::UpdateLiveDisplay(Ship* Pilot)
{
    Display->SetVisibility(Pilot != nullptr);
    if (!Pilot)
        return;

    const TCHAR* Heading = TEXT("FLIGHT OPERATIONS");
    FString Data;
    SimRegion* Region = Pilot->GetRegion();
    StarSystem* System = Region ? Region->GetSystem() : nullptr;
    switch (Screen)
    {
    case EOrionReadyRoomScreen::Loadout:
        Heading = TEXT("FIGHTER LOADOUT");
        Data = FString::Printf(TEXT("%s\nPrimary  %s\nSecondary  %s"),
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
        Heading = TEXT("SYSTEM VIEW");
        if (System)
            Data = FString::Printf(TEXT("%s\n%d charted regions"),
                UTF8_TO_TCHAR(System->GetName()), System->GetRegions().size());
        break;
    case EOrionReadyRoomScreen::Region:
        Heading = TEXT("REGION VIEW");
        if (Region)
            Data = FString::Printf(TEXT("%s\n%d tracked vessels"),
                UTF8_TO_TCHAR(Region->GetName()), Region->GetShips().size());
        break;
    case EOrionReadyRoomScreen::Sorties:
    {
        Heading = TEXT("SORTIE BOARD");
        int32 Launches = 0;
        int32 Kills = 0;
        for (int32 Index = 0; Index < ShipStats::NumStats(); ++Index)
            if (ShipStats* Stats = ShipStats::GetStats(Index); Stats && Stats->GetIFF() == Pilot->GetIFF())
                for (int32 EventIndex = 0; EventIndex < Stats->GetEvents().size(); ++EventIndex)
                    if (const auto* Event = Stats->GetEvents().at(EventIndex))
                    {
                        const auto Kind = Event->GetEvent();
                        Launches += Kind == ESimEvent::LAUNCH;
                        Kills += Kind == ESimEvent::GUNS_KILL || Kind == ESimEvent::MISSILE_KILL;
                    }
        Data = FString::Printf(TEXT("Allied sorties  %d\nAllied kills  %d"), Launches, Kills);
        break;
    }
    }

    if (!DisplayData.IsValid())
    {
        Display->SetSlateWidget(SNew(SBorder).Padding(42).BorderBackgroundColor(FLinearColor(.015f, .06f, .09f))
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 22)
                [SNew(STextBlock).Text(FText::FromString(Heading))
                    .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 45))
                    .ColorAndOpacity(FLinearColor(.38f, .88f, 1.f))]
                + SVerticalBox::Slot().FillHeight(1)
                [SAssignNew(DisplayData, STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 35))]
                + SVerticalBox::Slot().AutoHeight()
                [SNew(STextBlock).Text(INVTEXT("E  OPEN PANEL"))
                    .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 24))]
            ]);
    }

    const FText NewData = FText::FromString(Data.IsEmpty() ? TEXT("Awaiting navigation data") : Data);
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
