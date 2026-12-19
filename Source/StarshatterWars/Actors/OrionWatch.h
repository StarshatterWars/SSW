#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "OrionWatch.generated.h"

class UOrionLaunchBayComponent;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;

// Hyper 5 observation controls. The station, never the selected index, defines access.
UCLASS()
class UOrionWatch final : public UUserWidget
{
    GENERATED_BODY()
public:
    static UOrionLaunchBayComponent* Locate(APawn& Pawn, int32& Circuit);
    static bool Authorized(const APawn& Pawn, int32 Circuit);
    void Open(UOrionLaunchBayComponent& Ship, int32 Circuit);
    virtual void NativeDestruct() override;
protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual FReply NativeOnKeyDown(const FGeometry&, const FKeyEvent&) override;
private:
    void Refresh();
    void Close();
    int32 Feed(int32 Tile) const;
    void Cycle(int32 Direction);
    TWeakObjectPtr<UOrionLaunchBayComponent> Bay;
    UPROPERTY(Transient) TObjectPtr<USceneCaptureComponent2D> Capture;
    UPROPERTY(Transient) TArray<TObjectPtr<UTextureRenderTarget2D>> Targets;
    FSlateBrush Images[9];
    TSharedPtr<class STextBlock> Labels[9];
    FTimerHandle Timer;
    int32 StationId = INDEX_NONE;
    bool bActive = false;
    int32 Offset = 0;
    int32 Slot = 0;
    int32 Prepared = INDEX_NONE;
    double FirstSeen = 0;
    double NextRotation = 0;
    FRotator Aim = FRotator::ZeroRotator;
};
