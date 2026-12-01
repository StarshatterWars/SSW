#include "DirectionalPanelActor.h"

#include "Engine/World.h"
#include "Components/WidgetComponent.h"
#include "TimerManager.h"

namespace
{
    constexpr float SecondsPerPage = 5.f;
}

ADirectionalPanelActor::ADirectionalPanelActor()
{
    Screen = EOrionReadyRoomScreen::Wayfinding;
    bDisplayOnly = true;
    if (auto* ScreenComponent = FindComponentByClass<UWidgetComponent>())
    {
        ScreenComponent->SetDrawSize(FVector2D(DisplayWidth * .5, DisplayHeight * .5));
        ScreenComponent->SetRelativeScale3D(FVector(.42));
        ScreenComponent->SetTickWhenOffscreen(false);
    }
}

void ADirectionalPanelActor::BeginPlay()
{
    Super::BeginPlay();

    // Installed panels refresh through Orion's layout. Standalone review levels
    // and editor-placed panels need their own refresh.
    if (!GetOwner())
    {
        GetWorldTimerManager().SetTimer(RefreshTimer,
            FTimerDelegate::CreateWeakLambda(this, [this]() { UpdateLiveDisplay(nullptr); }), 1.f, true);
    }
}

void ADirectionalPanelActor::EndPlay(EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(RefreshTimer);
    Super::EndPlay(Reason);
}

FText ADirectionalPanelActor::GetWayfindingMessage() const
{
    if (WayfindingPages.IsEmpty())
        return FText::GetEmpty();

    const int32 Index = FMath::FloorToInt(GetWorld()->GetTimeSeconds() / SecondsPerPage)
        % WayfindingPages.Num();
    return WayfindingPages[Index];
}

FText ADirectionalPanelActor::GetWayfindingHeading() const
{
    return PanelId.IsNone() ? Super::GetWayfindingHeading()
        : FText::Format(INVTEXT("WAYFINDING  /  {0}"), FText::FromName(PanelId));
}
