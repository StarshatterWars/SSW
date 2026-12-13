#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionReadyRoomTerminal.generated.h"

class UBoxComponent;
class UWidgetComponent;
class UStaticMeshComponent;
class UTextRenderComponent;
class UNavigationDlg;
class Ship;
class UPrimitiveComponent;
class ULocalPlayer;
class SWidget;
class STextBlock;

UENUM(BlueprintType)
enum class EOrionReadyRoomScreen : uint8
{
    Loadout,
    Agents,
    System,
    Region,
    Sorties,
    SectorOOB,
    Footage,
    BridgeRadar,
    BridgeFlightOps,
    BridgeSystems,
    BridgeWeapons,
    BridgeDamage,
    BridgeSensors,
    Wayfinding,
    CabinLibrary,
    ShipStore
};

UCLASS()
class STARSHATTERWARS_API AOrionReadyRoomTerminal : public AActor
{
    GENERATED_BODY()

public:
    AOrionReadyRoomTerminal();
    static constexpr double DisplayWidth = 1440.0;
    static constexpr double DisplayHeight = 810.0;
    static TSharedRef<SWidget> FrameDisplay(TSharedRef<SWidget> Content);
    bool Activate(APlayerController& Player, bool bSeatedAtTerminal = false);
    void UpdateLiveDisplay(Ship* Pilot);
    void SetBriefingPage(const FText& Page);
    void ClearBriefingPage();
    void SetCabinMap(bool bSector);
    bool IsInRange(const APawn& Pawn) const;

    UPROPERTY(EditAnywhere, Category = "Terminal")
    EOrionReadyRoomScreen Screen = EOrionReadyRoomScreen::Loadout;

    UPROPERTY(EditAnywhere, Category = "Terminal")
    bool bDisplayOnly = false;

    UPROPERTY(EditAnywhere, Category = "Terminal")
    bool bSelectableContent = false;

    bool bCabinLibrary = false;

    UPROPERTY(EditAnywhere, Category = "Terminal", meta = (ClampMin = "0"))
    float DisplayRange = 0.f;

protected:
    virtual FText GetWayfindingHeading() const { return INVTEXT("WAYFINDING"); }
    virtual FText GetWayfindingMessage() const { return FText::GetEmpty(); }
    virtual void BeginPlay() override;
    void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    FTimerHandle StreamedMonitorRefresh;
    FTimerHandle FootageVisibilityTimer;
    UPROPERTY(Transient)
    TObjectPtr<class UNiagaraComponent> DamageSparks;
    void UpdateElectricalDamageEffect(Ship& Carrier);
    void ClearPrompt();
    TSharedRef<SWidget> FrameWallDisplay(TSharedRef<SWidget> Content);
    void StartFootage();
    void RefreshFootageVisibility();
    void OpenFootage();
    void PlayWallClip(bool bConcert);
    UFUNCTION() void AdvanceWallClip();
    bool bConcertClip = false;
    bool bConcertUnavailable = false;
    void CycleContent();
    void UpdateWallRows(const FText& Title, const TArray<FString>& Rows);
    UFUNCTION() void OnFootageOpened(FString Url);
    UFUNCTION() void OnFootageFailed(FString Url);
    void UpdateLoadoutScreen(const Ship* Pilot);

    TWeakObjectPtr<class UMissionWeaponDlg> LoadoutEditor;
    TSharedPtr<class FShipMFDPreview> LoadoutPreview;

    UPROPERTY(Transient)
    TObjectPtr<class UMediaPlayer> FootagePlayer;
    UPROPERTY(Transient)
    TObjectPtr<class UMediaTexture> FootageTexture;
    bool bFootageActive = false;
    TSharedPtr<struct FSlateBrush> FootageBrush;
    TSharedPtr<class SVerticalBox> SortieTable;
    FString SortiePageKey;
    TSharedPtr<class SVerticalBox> WallRows;
    FString WallRowsKey;

    UPROPERTY(VisibleAnywhere, Category = "Terminal")
    TObjectPtr<UBoxComponent> InteractionZone;

    UPROPERTY(VisibleAnywhere, Category = "Terminal")
    TObjectPtr<UWidgetComponent> Display;

    UPROPERTY(VisibleAnywhere, Category = "Terminal")
    TObjectPtr<UStaticMeshComponent> MonitorHousing;

    UPROPERTY()
    TObjectPtr<UBoxComponent> HousingCollision;

    UPROPERTY(VisibleAnywhere, Category = "Terminal")
    TObjectPtr<UTextRenderComponent> FrameTitle;

    UPROPERTY(Transient)
    TObjectPtr<UNavigationDlg> LiveMap;

    TSharedPtr<class SOrionBridgeRadar> BridgeRadar;
    TSharedPtr<STextBlock> DisplayData;
    TSharedPtr<STextBlock> BriefingPage;
    TSharedPtr<SWidget> DisplayBeforeBriefing;
    TSharedPtr<SWidget> Prompt;
    TSharedPtr<STextBlock> PromptText;
    TWeakObjectPtr<ULocalPlayer> PromptPlayer;

    UFUNCTION()
    void HidePrompt(UPrimitiveComponent* Zone, AActor* Other, UPrimitiveComponent* OtherComponent, int32 BodyIndex);

    UFUNCTION()
    void ShowPrompt(UPrimitiveComponent* Zone, AActor* Other, UPrimitiveComponent* OtherComponent,
                    int32 BodyIndex, bool bFromSweep, const FHitResult& Hit);
};
