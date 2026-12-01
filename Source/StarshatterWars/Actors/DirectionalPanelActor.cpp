#include "DirectionalPanelActor.h"

#include "Engine/World.h"
#include "TimerManager.h"

namespace
{
    constexpr float SecondsPerPage = 5.f;
}

ADirectionalPanelActor::ADirectionalPanelActor()
{
    Screen = EOrionReadyRoomScreen::Wayfinding;
    bDisplayOnly = true;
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
