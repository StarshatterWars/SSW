#pragma once

#include "OrionReadyRoomTerminal.h"
#include "DirectionalPanelActor.generated.h"

UCLASS(Blueprintable)
class STARSHATTERWARS_API ADirectionalPanelActor : public AOrionReadyRoomTerminal
{
    GENERATED_BODY()

public:
    ADirectionalPanelActor();

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wayfinding")
    FName PanelId;

    UPROPERTY(EditAnywhere, Category = "Wayfinding")
    TArray<FText> WayfindingPages;

protected:
    void BeginPlay() override;
    void EndPlay(EEndPlayReason::Type Reason) override;
    FText GetWayfindingMessage() const override;
    FText GetWayfindingHeading() const override;

private:
    FTimerHandle RefreshTimer;
};
