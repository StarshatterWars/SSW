// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SSWCharacterActor.h"
#include "Logging/LogMacros.h"
#include "Hyper/OrionDeckMotion.h"
#include "StarshatterWarsCharacter.generated.h"

class AOrionPoseAnchorActor;

class USpringArmComponent;
struct FMinimalViewInfo;
class UCameraComponent;
class SWidget;
class ULocalPlayer;
class UInputMappingContext;
class UInputAction;
class UOrionAnimationMenu;
class UOrionPilotWardrobeComponent;
struct FInputActionValue;

DECLARE_LOG_CATEGORY_EXTERN(LogTemplateCharacter, Log, All);

UENUM(BlueprintType)
enum class ESSWEquipmentMount : uint8
{
    RightHand,
    LeftHand,
    Back,
    Hip,
    Chest,
    LeftThigh,
    RightThigh
};

UCLASS(config=Game)
class AStarshatterWarsCharacter : public ASSWCharacterActor
{
	GENERATED_BODY()

	/** Camera boom positioning the camera behind the character */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Camera, meta = (AllowPrivateAccess = "true"))
	USpringArmComponent* CameraBoom;

	/** Follow camera */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Camera, meta = (AllowPrivateAccess = "true"))
	UCameraComponent* FollowCamera;
	
	/** MappingContext */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputMappingContext* DefaultMappingContext;

	UPROPERTY(Transient)
	TObjectPtr<UInputMappingContext> ActiveMappingContext;
    UPROPERTY(Transient)
    TObjectPtr<UInputAction> OrionInformationAction;
    UPROPERTY(Transient)
    TObjectPtr<UInputAction> OrionPerspectiveAction;
    UPROPERTY(Transient)
    TObjectPtr<UInputAction> OrionPrecisionWalkAction;
    UPROPERTY(Transient)
    TObjectPtr<UInputAction> OrionSprintAction;
    void ToggleOrionInformation();

	/** Jump Input Action */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputAction* JumpAction;

	/** Move Input Action */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputAction* MoveAction;

	/** Look Input Action */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputAction* LookAction;

public:
	AStarshatterWarsCharacter(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	void RemoveGroundInputMapping();

    UFUNCTION(BlueprintCallable, Category="Character|Equipment")
    bool AttachEquipment(USceneComponent* Equipment, ESSWEquipmentMount Mount, const FTransform& Offset);
    UFUNCTION(BlueprintCallable, Category = "Orion|Equipment")
    bool SetOrionCarryItemHolstered(bool bHolstered);
    void RestoreOrionCarryItem();
    bool CanChooseOrionCarryItem() const;
    bool CanCarryOrionSidearm() const;
    bool TransferOrionSidearmAtSafe();
    bool ChooseOrionCarryItem(bool bWeapon);
    bool ApplyOrionEquipmentPreset(const struct FOrionEquipmentPreset& Preset);
    bool IsOrionAimingSidearm() const;

    UFUNCTION(BlueprintCallable, Category = "Character|Actions")
    void UseReadyRoomTerminal();
    bool IsOrionActionMenuOpen() const { return OrionActionMenu.IsValid(); }
    UFUNCTION(BlueprintCallable, Category = "Orion|Camera")
    void ConfigureOrionWalkCamera();
    void RestoreOrionStandingView(const FRotator& PreferredView);

    UFUNCTION(BlueprintCallable, Category="Orion|Camera")
    void SetOrionFirstPerson(bool bEnabled);
    bool IsOrionProne() const { return bOrionProne; }
    float GetOrionLean() const { return OrionLean; }
    FVector GetOrionBeltOffset() const { return OrionBeltOffset; }

    virtual FVector GetPawnViewLocation() const override;
    enum class EOrionVital : uint8 { Pressure, Pulse, Temperature, Health, Stamina, Hunger, Hydration, Cold };
    FText GetOrionVital(EOrionVital Vital) const;
    float GetOrionPulse() const { return OrionPulse; }
    bool CanUseOrionStaminaAid(FName Item) const;
    bool UseOrionStaminaAid(FName Item);

    UFUNCTION(BlueprintCallable, Category = "Orion|Vitals")
    void SetOrionSickness(float Severity);

    UFUNCTION(BlueprintCallable, Category = "Orion|Vitals")
    void SetOrionHealthFraction(float HealthFraction);

    UFUNCTION(BlueprintCallable, Category = "Orion|Vitals")
    void SetOrionAmbientTemperature(float Celsius);

    UFUNCTION(BlueprintCallable, Category = "Orion|Vitals")
    void RestoreOrionNutrition(float Food, float Hydration);

private:
    void UpdateOrionVitals();
    void InitializeOrionHealthProfile();
    void SaveOrionHealthProfile();

    UFUNCTION()
    void HandleOrionHealthChanged(float PreviousHealth, float CurrentHealth);

    FTimerHandle OrionHealthSaveTimer;
    bool bHasOrionHealthProfile = false;
    bool bStaminaAidPending = false;
    float OrionResolvedAmbientCelsius = 21.f;
    void InitializeHyperOverlayAssets();
    void ShowHyperConditionOverlay();
    void HideHyperConditionOverlay();
    float GetHyperOverlayOpacity(int32 Layer) const;
    TSharedPtr<SWidget> HyperOverlay;
    TWeakObjectPtr<class ULocalPlayer> HyperOverlayPlayer;

    UPROPERTY()
    TArray<TObjectPtr<class UTexture2D>> HyperOverlayTextures;

    float OrionWetness = 0.f;
    float OrionSickness = 0.f;
    float OrionLocalCold = 0.f;
    float OrionHeat = 0.f;
    FTimerHandle OrionVitalsTimer;
    UPROPERTY(VisibleAnywhere, Category = "Hyper|Health")
    TObjectPtr<class UHyperHealthComponent> HyperHealth;

    UPROPERTY(VisibleAnywhere, Category = "Hyper|Health")
    TObjectPtr<class UHyperDamageComponent> HyperDamage;
    float OrionPulse = 68.f;
    float OrionSystolic = 118.f;
    float OrionDiastolic = 76.f;
    float OrionAmbientCelsius = 21.f;

public:

    UFUNCTION(BlueprintCallable, Category = "Orion|Pilot")
    bool PlayOrionPanelReach();

    UFUNCTION(BlueprintCallable, Category = "Orion|Pilot")
    bool PlayOrionPanelReachAt(FVector Point);

    UFUNCTION(BlueprintPure, Category = "Orion|Pilot")
    bool HasOrionPanelContact(FVector Point) const;

    double OrionWalkDeparturePhase(const FVector& TravelDirection) const;
    bool HasOrionPilotBody() const { return IsValid(PilotSleepBody); }

    UFUNCTION(BlueprintCallable, Category = "Orion|Pilot")
    bool UseOrionPilotAppearance();
    bool UseOrionCrewAppearance();
    bool ChangeOrionPilotOutfit(bool bDutyJumpsuit);
    bool RestoreOrionPilotOutfit();
    bool SetOrionWardrobeBoots(bool bWear);
    bool CanRemoveOrionWardrobeBoots() const { return bWearingOrionDutyJumpsuit; }
    bool IsOrionPilotDressed() const { return !bWearingOrionBaseLayer; }
    bool ChangeOrionPilotToBaseLayer();
    bool SetOrionWardrobeHelmet(bool bWear);
    bool EquipOrionArmorVariant(FName Variant);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Orion|Wardrobe")
    TObjectPtr<UOrionPilotWardrobeComponent> PilotWardrobe;
    virtual bool BeginPoseAction(FName Action, UAnimSequence* Animation, const FTransform& MeshAnchor,
                                 bool bLoop = false, float StartTime = 0.f) override;
    virtual void EndPoseAction() override;

    UFUNCTION(BlueprintCallable, Category = "Orion|Pilot")
    bool SetOrionPilotInsignia(const FText& PilotName, const FText& Rank, FName Squadron);

    UFUNCTION(BlueprintCallable, Category = "Orion|Pilot")
    void ToggleOrionAnimationMenu();
    void ToggleOrionEquipmentMenu();
    void ToggleOrionRadialMenu(bool bEquipment);

private:
    UPROPERTY(Transient)
    TObjectPtr<UOrionAnimationMenu> OrionAnimationMenu;

    UPROPERTY(Transient)
    TObjectPtr<USkeletalMeshComponent> PilotSleepBody;
    TArray<TWeakObjectPtr<USkeletalMeshComponent>> SuspendedSleepCloth;

    UPROPERTY(Transient)
    TObjectPtr<class UChildActorComponent> OrionPilotAppearance;
    bool bWearingOrionDutyJumpsuit = false;
    FName AppliedOrionClothing;
    FName AppliedSex;
    FName AppliedBodyPreset;
    int32 AppliedEmpire = INDEX_NONE;
    int32 AppliedGrade = INDEX_NONE;
    FText OrionInsigniaName;
    FText OrionInsigniaRank;
    FName OrionInsigniaSquadron;
    bool ApplyOrionPilotOutfit(bool bDutyJumpsuit, bool bBaseLayer = false);
    bool bWearingOrionBaseLayer = false;
    void UpdateOrionDutyJumpsuitTint();

    UPROPERTY(Transient)
    TObjectPtr<class UIKRetargeter> PilotSleepRetargeter;

    FVector SleepCameraFocus = FVector::ZeroVector;
    bool bUseOrionWalkCamera = false;
    UPROPERTY(Transient)
    TObjectPtr<class UOrionMoverComponent> OrionMover;
    void UpdateOrionMover();
    void StopOrionMover();
    void StartOrionCrouch();
    void StopOrionCrouch();
    bool bOrionCrouchHeld = false;
    void JumpOrTraverse();
    bool BeginOrionTraversal();
    void UpdateOrionTraversal(float DeltaTime);
    FVector OrionTraversalStart = FVector::ZeroVector;
    FVector OrionTraversalTop = FVector::ZeroVector;
    FVector OrionTraversalEnd = FVector::ZeroVector;
    float OrionTraversalElapsed = 0.f;
    float OrionTraversalDuration = 0.f;
    bool bOrionFirstPerson = false;
    bool bOrionThirdPersonStrafe = false;
    bool bOrionSprintHeld = false;
    bool UsesOrionFirstPersonView() const;
    bool BuildOrionFirstPersonView(FMinimalViewInfo& View);
    void ToggleOrionPerspective();
    void ToggleOrionPrecisionWalk();
    void AdjustPaceUp();
    void AdjustPaceDown();
    void ToggleSprintLatch();
    void ToggleCrouchLatch();
    void ToggleOrionProne();
    void UpdateGroundView(float DeltaTime);
    void ResetGroundInput();
    void BeginOrionSprint();
    bool bSprintLatch = false;
    bool bCrouchLatch = false;
    bool bOrionProne = false;
    bool bFreeLook = false;
    FRotator FreeLookOffset = FRotator::ZeroRotator;
    float OrionLean = 0.f;
    void EndOrionSprint();
    void SwitchOrionShoulder();
    void DodgeOrion();
    void ToggleOrionJetpack();
    double OrionNextDodgeTime = 0.;
    float OrionShoulder = 0.f;
    float OrionZoomDistance = 200.f;
    bool bOrionRearView = false;
    void ZoomOrionIn();
    void ZoomOrionOut();
    void BeginOrionRearView();
    void EndOrionRearView();
    TOptional<FVector> OrionFollowPivot;
    double OrionCameraClearFraction = 1.0;
    TWeakObjectPtr<APlayerController> OrionCloseViewController;
    TArray<TWeakObjectPtr<AActor>> OrionCloseViewHiddenActors;
    TArray<TWeakObjectPtr<UPrimitiveComponent>> OrionCloseViewHiddenParts;
    bool bOrionCloseViewShowsCarryItem = false;
    void SetOrionCloseView(bool bEnabled, bool bShowCarryItem = false);
    UFUNCTION(BlueprintCallable, Category = "Orion|Diagnostics")
    void ToggleOrionFrameTimings();

    UPROPERTY(Transient)
    TArray<TObjectPtr<UAnimSequence>> OrionGaitClips;
    void HideOrionFrameTimings();
    void UpdateOrionGait(float DeltaTime);
    void StopOrionGaitTransition();

    UPROPERTY(Transient)
    TObjectPtr<UAnimSequence> OrionGaitClip;

    UPROPERTY(Transient)
    TObjectPtr<class UAnimMontage> OrionGaitMontage;

    UFUNCTION()
    void ApplyOrionBeltMovement(float DeltaSeconds, FVector OldLocation, FVector OldVelocity);
    friend class UOrionMoverComponent;
    void MoveWithOrionBelt(float DeltaSeconds);

    struct FMountedEquipment
    {
        TWeakObjectPtr<USceneComponent> Component;
        ESSWEquipmentMount Mount;
        FTransform Offset;
    };
    TArray<FMountedEquipment> MountedEquipment;
    UPROPERTY(EditDefaultsOnly, Category = "Orion|Equipment")
    TSoftObjectPtr<class UStaticMesh> OrionCarryItemMesh;
    UPROPERTY(EditDefaultsOnly, Category = "Orion|Equipment")
    FTransform OrionCarryHandOffset;
    UPROPERTY(EditDefaultsOnly, Category = "Orion|Equipment")
    FTransform OrionCarryStowOffset;
    UPROPERTY(EditDefaultsOnly, Category = "Orion|Equipment")
    TSoftObjectPtr<class USkeletalMesh> OrionCarryWeaponMesh;
    UPROPERTY(EditDefaultsOnly, Category = "Orion|Equipment")
    FTransform OrionWeaponHandOffset;
    UPROPERTY(EditDefaultsOnly, Category = "Orion|Equipment")
    FTransform OrionWeaponStowOffset;
    UPROPERTY(Transient)
    TObjectPtr<class UMeshComponent> OrionCarryItem;
    bool bOrionCarryItemHolstered = true;
    void ToggleOrionCarryItem();
    bool bOrionCarryWeaponSelected = false;
    bool ConfigureOrionCarryItem(bool bHolstered, bool bWeapon);
    void SaveOrionCarrySelection();
    FVector OrionBeltOffset = FVector::ZeroVector;

    FOrionDeckMotion OrionDeckMotion;
    double OrionGaitDistance = 0.0;
    bool bOrionGaitStarted = false;
    float OrionGaitElapsed = 0.f;
    bool bOrionGaitTracking = false;
    bool bOrionGaitHadInput = false;
    bool bOrionGaitStopping = false;
    TSharedPtr<SWidget> OrionFrameTimings;
    TWeakObjectPtr<ULocalPlayer> OrionFrameTimingsPlayer;
    float OrionSeatedCameraWeight = 0.f;
    bool bBoardedOrionFighter = false;
    bool TryAutoBoardFighter(const FVector& TravelDirection);
    bool BeginLadderClimb(class AFighterActor* Fighter, class ASSWMaintenanceLadder* Shaft = nullptr, bool Down = false);
    TWeakObjectPtr<class ASSWMaintenanceLadder> ActiveShaft;
    bool bDescendingLadder = false;
    void UpdateLadderClimb(float DeltaTime);
    void UpdateZodiacSeating();
    TWeakObjectPtr<class AZodiacShipActor> SeatedZodiac;
    TWeakObjectPtr<class AFighterActor> BoardingAircraft;
    TArray<TPair<TWeakObjectPtr<USkeletalMeshComponent>, int32>> BoardingLODs;
    void RestoreBoardingLODs();
    UPROPERTY(Transient)
    TArray<TObjectPtr<UAnimSequence>> LadderClips;
    int32 LadderLoops = 0;
    TWeakObjectPtr<USkeletalMeshComponent> LadderFace;
    FVector LadderAnchorPosition = FVector::ZeroVector;
    float LadderClimbTime = 0.f;
    float LadderClimbDuration = 0.f;

public:
    UFUNCTION(BlueprintPure, Category = "Orion|Bed")
    bool IsSleeping() const { return GetActivePoseAction() == TEXT("Sleep"); }
    bool HasBoardedOrionFighter() const { return bBoardedOrionFighter; }

	void ExitWalkthrough();
	

private:
    enum class EOrionAction : uint8 { Any, EndPose, SelectDeck, Keypad, BedControl, Cabin, BeginPose, CallLift, Board, Ladder, ZodiacRamp, ZodiacSeat, Watch, Console, RangeRetrieval, RangeRound, Pinball, Tongits, Casino, MWRHandbook };
    struct FOrionAction
    {
        EOrionAction Action;
        FText Label;
    };

    FText ResolveOrionInteraction(bool bExecute, TArray<FOrionAction>* Choices = nullptr, EOrionAction Selection = EOrionAction::Any);
    void ShowOrionActionMenu(const TArray<FOrionAction>& Choices);
    void CloseOrionActionMenu();
    AActor* FindRecGameProp(FName MeshName) const;
    bool OpenPinballCabinet(const AActor& Cabinet);
    TWeakObjectPtr<class APinballMachineActor> OrionPinball;
    TWeakObjectPtr<class AOrionCasino> OrionCasinoGame;
    TWeakObjectPtr<class ANPCTongitsActor> TongitsCrew[2];
    void OpenTongitsTable(bool bHandbook=false);
    void CloseTongitsTable();
    TSharedPtr<SWidget> TongitsPanel;
    TWeakObjectPtr<APlayerController> TongitsController;
    TWeakObjectPtr<class UGameViewportClient> TongitsViewport;
    bool bTongitsPreviousCursor = false;
    TSharedPtr<SWidget> OrionActionMenu;
    TWeakObjectPtr<APlayerController> OrionActionMenuController;
    bool bOrionPreviousCursor = false;
    AOrionPoseAnchorActor* FindOrionPoseAnchor() const;
    bool UseOrionPoseAnchor(AOrionPoseAnchorActor& Anchor);
    AActor* ResolveOrionCabinInteraction() const;
    void FireOrionGroundShot();
    void StartOrionGroundAim();
    void StopOrionGroundAim();
    bool ApplyOrionSightView(float DeltaTime, FMinimalViewInfo& View);
    float OrionSightViewWeight = 0.f;
    UPROPERTY(EditDefaultsOnly, Category = "Orion|Equipment")
    FVector OrionPPGSightOffset = FVector(0.0, 1.5, 10.5);

    double NextOrionGroundShot = 0.0;
    TOptional<float> OrionAimOriginalFov;
    TWeakObjectPtr<class UOrionWatch> WatchPanel;
    void UpdateOrionInteraction();
    void ShowOrionInteraction(const FText& Text, double Duration = 1.4);
    void HideOrionInteraction();
    TSharedPtr<SWidget> OrionInteractionWidget;
    TWeakObjectPtr<ULocalPlayer> OrionInteractionPlayer;
    FText OrionInteractionText;
    double OrionInteractionExpiry = 0.0;
    double NextOrionFocusCheck = 0.0;
    enum class EPanelGesture : uint8 { Press, Keypad, On, Off, Rotate };
    bool StartOrionPanelReach(TOptional<FVector> Point, EPanelGesture Gesture = EPanelGesture::Press);

protected:
    UFUNCTION(BlueprintImplementableEvent, Category = "Orion|Equipment")
    void OnOrionSidearmShot(FVector Origin, const FHitResult& Impact);

	/** Called for movement input */
	void Move(const FInputActionValue& Value);

	/** Called for looking input */
	void Look(const FInputActionValue& Value);
			

protected:
    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Landed(const FHitResult& Hit) override;
    virtual void Tick(float DeltaTime) override;

	// APawn interface
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;
	virtual void UnPossessed() override;
    virtual void NotifyHit(UPrimitiveComponent* MyComp, AActor* Other, UPrimitiveComponent* OtherComp,
        bool bSelfMoved, FVector HitLocation, FVector HitNormal, FVector NormalImpulse, const FHitResult& Hit) override;
    double LastWalkBlockLog = -10.0;
	
	// To add mapping context
	virtual void BeginPlay();

public:
	/** Returns CameraBoom subobject **/
	FORCEINLINE class USpringArmComponent* GetCameraBoom() const { return CameraBoom; }
	/** Returns FollowCamera subobject **/
	FORCEINLINE class UCameraComponent* GetFollowCamera() const { return FollowCamera; }
};

