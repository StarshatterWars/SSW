#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OrionCinema.generated.h"

UCLASS()
class UOrionCinema final : public UActorComponent
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    void UpdateAudience();
    UFUNCTION() void NextFilm();
    UFUNCTION() void OnOpened(FString Url);
    UFUNCTION() void OnFailed(FString Url);
    UPROPERTY(Transient) TObjectPtr<class UWidgetComponent> Screen;
    UPROPERTY(Transient) TObjectPtr<class UMediaPlayer> Player;
    UPROPERTY(Transient) TObjectPtr<class UMediaTexture> Texture;
    UPROPERTY(Transient) TObjectPtr<class UMediaSoundComponent> Audio;
    TSharedPtr<struct FSlateBrush> Brush;
    FTimerHandle AudienceTimer, RetryTimer;
    int32 Index = 0;
    bool bWatching = false;
};
