/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (c) 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         CampaignSceneDlg.h
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Campaign scene dialog widget responsible for driving cutscene playback,
    UI overlays, and routing mission events (including camera control) to
    runtime systems such as SystemSceneBuilder, CampaignSceneActor, and
    SSWCameraManager.
*/

#pragma once

#include "CoreMinimal.h"
#include "BaseScreen.h"
#include "GameStructs.h"
#include "CampaignSceneDlg.generated.h"

class UInputAction;
class UInputMappingContext;
class UEnhancedInputComponent;
class APlayerController;
class UBorder;
class UOverlay;
class UTextBlock;
class UFont;
class UCmpnScreen;
class USoundBase;
class UAudioComponent;
class UImage;
class UTexture2D;
class ASystemSceneBuilder;
class ACampaignSceneActor;
class ASSWCameraManager;

// +--------------------------------------------------------------------+

UCLASS()
class STARSHATTERWARS_API UCampaignSceneDlg : public UBaseScreen
{
    GENERATED_BODY()

public:
    UCampaignSceneDlg(const FObjectInitializer& ObjectInitializer);

    void SetManager(UCmpnScreen* InManager) { Manager = InManager; }

    // Safe additive setter for audio lookup:
    void SetCampaignNumber(int32 InCampaignNumber) { CurrentCampaignNumber = InCampaignNumber; }

    virtual void NativeConstruct() override;
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
    virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
        const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
        int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

    virtual FReply NativeOnKeyDown(
        const FGeometry& InGeometry,
        const FKeyEvent& InKeyEvent) override;

    void Show();
    void Hide();

    void LoadSceneFromMissionData(const FS_CampaignMission& MissionData);

    /** Position first shot without starting cutscene time/audio. */
    bool PrepareSceneCameraBeforeReveal();
    bool IsPreparedSceneReady(FString& OutStatus) const;

    // Backward-compatible wrapper:
    void LoadCaptionsFromMissionData(const FS_CampaignMission& MissionData)
    {
        LoadSceneFromMissionData(MissionData);
    }

    void BeginSceneByName(const FString& InSceneName, float InDurationSeconds);
    void AdvanceSceneFromTimer(float NowSeconds);

    bool IsSceneRunning() const { return bSceneRunning; }

    void SkipCutscene();
    void StopCutsceneAudio();
    TArray<TWeakObjectPtr<UAudioComponent>> CutsceneAudioComponents;
    virtual void NativeDestruct() override;
    void EnableCutsceneExitInput();
    void DisableCutsceneExitInput();
    void OnCutsceneExit();
    UPROPERTY(Transient) TObjectPtr<UInputAction> CutsceneExitAction;
    UPROPERTY(Transient) TObjectPtr<UInputMappingContext> CutsceneExitContext;
    UPROPERTY(Transient) TObjectPtr<UEnhancedInputComponent> CutsceneExitInput;
    TWeakObjectPtr<APlayerController> CutsceneInputOwner;

    void FinishCutscene();

protected:
    void BuildRuntimeWidgets();
    void ResetSceneState();
    void BuildSortedEventQueue();
    void ProcessPendingEvents(float ElapsedSeconds);

    void ExecuteDisplayBlockAtTime(double BlockTime);
    void ExecuteMessageEvent(const FS_MissionEvent& Event);

    FString BuildBodyTextFromDisplayBlock(const TArray<FString>& Lines) const;
    float ResolveSceneDurationSeconds() const;

    static FString FixEscapedText(const FString& InText);

    UFont* GetRegularLimerickFont() const;
    UFont* GetBoldLimerickFont() const;

    USoundBase* ResolveSceneSound(const FString& SoundToken) const;
    FString ResolveSceneSoundPath(const FString& SoundToken) const;
    int32 ResolveCampaignNumber() const;

protected:
    void ExecuteDisplayEvent(const FS_MissionEvent& Event);
    void UpdatePanelFade(float NowSeconds);
    void ClearPanelTexture();
    UTexture2D* ResolveScenePanelTexture(const FString& ImageToken) const;
    FString ResolveScenePanelPath(const FString& ImageToken) const;
    void ApplyPanelTexture(UTexture2D* Texture);

protected:
    void ExecuteCameraEvent(const FS_MissionEvent& Event);
    void DebugCameraEventTarget(const FS_MissionEvent& Event);

    ASystemSceneBuilder* ResolveSystemSceneBuilder() const;
    bool ResolveElementRegionForTarget(const FString& TargetName, FString& OutRegionName) const;

    ACampaignSceneActor* ResolveCampaignSceneActor() const;
    ASSWCameraManager* ResolveSceneCamera();

protected:
    UPROPERTY(meta = (BindWidgetOptional))
    UBorder* RuntimeHost = nullptr;

    UPROPERTY()
    UOverlay* RuntimeOverlay = nullptr;

    UPROPERTY()
    UTextBlock* HeaderText = nullptr;

    UPROPERTY()
    UTextBlock* MessageTitleText = nullptr;

    UPROPERTY()
    UTextBlock* MessageSubtitleText = nullptr;

    UPROPERTY()
    UTextBlock* CaptionTextBottom = nullptr;

protected:
    UPROPERTY()
    UImage* ScenePanelImage = nullptr;
    UPROPERTY(Transient)
    FSlateBrush CinematicILSBrush;
    UPROPERTY()
    UImage* NewsIntroImage = nullptr;
    UPROPERTY()
    UTextBlock* NewsChannelId = nullptr;
    float NewsIntroStart = 0.f;
    float NewsIntroEnd = 0.f;
    bool bPlayedNewsIntro = false;

    float PanelStartTime = 0.0f;
    float PanelFadeInTime = 0.0f;
    float PanelHoldTime = 0.0f;
    float PanelFadeOutTime = 0.0f;
    bool bPanelActive = false;

protected:
    UPROPERTY(Transient)
    TObjectPtr<UCmpnScreen> Manager = nullptr;

    UPROPERTY(Transient)
    TObjectPtr<ASSWCameraManager> SceneCamera = nullptr;

    UPROPERTY()
    FS_CampaignMission ActiveMissionData;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UObject>> PreparedSceneAssets;
    FString MissingSceneAsset;
    void PreloadSceneAssets();

    UPROPERTY()
    TArray<FS_MissionEvent> SortedEvents;
    TSet<int32> FiredSceneEventIds;
    bool IsSceneEventReady(const FS_MissionEvent& Event, float ElapsedSeconds) const;
    friend class FCampaignScenePresentationTest;

    TMap<double, TArray<FString>> DisplayBlocks;
    TArray<double> SortedDisplayTimes;
    int32 NextDisplayBlockIndex = 0;

    int32 NextMessageEventIndex = 0;

    FString ActiveSceneName;
    float SceneStartRealSeconds = 0.0f;
    float SceneDurationSeconds = 0.0f;

    bool bSceneRunning = false;

    // Trellis-only ring-reveal camera sweep. Does not alter camera manager state
    // for other targets or change any authored DataTable camera events.
    bool bTrellisCameraSweepActive = false;
    float TrellisSweepStartRealSeconds = 0.0f;
    double TrellisSweepLastOffsetDegrees = 0.0;

    bool bCutsceneTransitionStarted = false;
int32 CurrentCampaignNumber = 0;
};
