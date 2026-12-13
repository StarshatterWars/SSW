// Copyright Epic Games, Inc. All Rights Reserved.

#include "StarshatterWarsCharacter.h"
#include "Actors/OrionDeckGuide.h"
#include "Actors/OrionDoorIdentificationPanel.h"
#include "Actors/OrionCabinControl.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MissionBriefingDlg.h"
#include "OrionIslandElevator.h"
#include "OrionCabinetDoorActor.h"
#include "OrionBedActor.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "OrionShipActor.h"
#include "OrionReadyRoomTerminal.h"
#include "Ship.h"
#include "Sim.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Engine/LocalPlayer.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/Controller.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "InputActionValue.h"

DEFINE_LOG_CATEGORY(LogTemplateCharacter);

//////////////////////////////////////////////////////////////////////////
// AStarshatterWarsCharacter

AStarshatterWarsCharacter::AStarshatterWarsCharacter()
{
	// Set size for collision capsule
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);
		
	// Don't rotate when the controller rotates. Let that just affect the camera.
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	// Configure character movement
	GetCharacterMovement()->bOrientRotationToMovement = true; // Character moves in the direction of input...	
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 500.0f, 0.0f); // ...at this rotation rate

	// Note: For faster iteration times these variables, and many more, can be tweaked in the Character Blueprint
	// instead of recompiling to adjust them
	GetCharacterMovement()->JumpZVelocity = 700.f;
	GetCharacterMovement()->AirControl = 0.35f;
	GetCharacterMovement()->MaxWalkSpeed = 500.f;
	GetCharacterMovement()->MinAnalogWalkSpeed = 20.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 2000.f;
	GetCharacterMovement()->BrakingDecelerationFalling = 1500.0f;

	// Create a camera boom (pulls in towards the player if there is a collision)
	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);
	CameraBoom->TargetArmLength = 400.0f; // The camera follows at this distance behind the character	
	CameraBoom->bUsePawnControlRotation = true; // Rotate the arm based on the controller

	// Create a follow camera
	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName); // Attach the camera to the end of the boom and let the boom adjust to match the controller orientation
	FollowCamera->bUsePawnControlRotation = false; // Camera does notxrotate relative to arm

	// Note: The skeletal mesh and anim blueprint references on the Mesh component (inherited from Character) 
	// are set in the derived blueprint asset named ThirdPersonCharacter (to avoid direct content references in C++)
}

void AStarshatterWarsCharacter::ConfigureOrionWalkCamera()
{
    CameraBoom->TargetArmLength = 235.f;
    CameraBoom->ProbeChannel = ECC_GameTraceChannel1;
    CameraBoom->TargetOffset.Z = 62.0;
    CameraBoom->SocketOffset = FVector(0, 0, 8);
    CameraBoom->ProbeSize = 7.f;
    CameraBoom->bEnableCameraLag = true;
    CameraBoom->CameraLagSpeed = 20.f;
    CameraBoom->CameraLagMaxDistance = 18.f;
    CameraBoom->bUseCameraLagSubstepping = true;
}

void AStarshatterWarsCharacter::BeginPlay()
{
	// Call the base class  
	Super::BeginPlay();
}

//////////////////////////////////////////////////////////////////////////
// Input

void AStarshatterWarsCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
    auto* Guide = FindComponentByClass<UOrionDeckGuide>();
    if (!Guide)
    {
        Guide = NewObject<UOrionDeckGuide>(this);
        Guide->RegisterComponent();
    }
    PlayerInputComponent->BindKey(EKeys::M, IE_Pressed, Guide, &UOrionDeckGuide::Toggle);
	PlayerInputComponent->BindKey(EKeys::E, IE_Pressed, this, &AStarshatterWarsCharacter::UseReadyRoomTerminal);
	PlayerInputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &AStarshatterWarsCharacter::ExitWalkthrough);
	// Add Input Mapping Context
	if (APlayerController* PlayerController = Cast<APlayerController>(GetController()))
	{
		if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PlayerController->GetLocalPlayer()))
		{
			ActiveMappingContext = DefaultMappingContext;
			if (!ActiveMappingContext)
				ActiveMappingContext = LoadObject<UInputMappingContext>(nullptr,
					TEXT("/Game/ThirdPerson/Input/IMC_Default.IMC_Default"));
			if (ActiveMappingContext)
				Subsystem->AddMappingContext(ActiveMappingContext, 1200);
		}
	}
	
	// Set up action bindings
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent)) {
		
		// Jumping
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Started, this, &ACharacter::Jump);
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Completed, this, &ACharacter::StopJumping);

		// Moving
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &AStarshatterWarsCharacter::Move);

		// Looking
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &AStarshatterWarsCharacter::Look);
	}
	else
	{
		UE_LOG(LogTemplateCharacter, Error, TEXT("'%s' Failed to find an Enhanced Input component! This template is built to use the Enhanced Input system. If you intend to use the legacy system, then you will need to update this C++ file."), *GetNameSafe(this));
	}
}

void AStarshatterWarsCharacter::RemoveGroundInputMapping()
{
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
		if (auto* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
			if (ActiveMappingContext) Input->RemoveMappingContext(ActiveMappingContext);
	ActiveMappingContext = nullptr;
}

void AStarshatterWarsCharacter::UnPossessed()
{
    if (auto* Guide = FindComponentByClass<UOrionDeckGuide>()) Guide->Cancel();
	RemoveGroundInputMapping();
	Super::UnPossessed();
}

void AStarshatterWarsCharacter::NotifyHit(UPrimitiveComponent* MyComp, AActor* Other,
    UPrimitiveComponent* OtherComp, bool bSelfMoved, FVector HitLocation, FVector HitNormal,
    FVector NormalImpulse, const FHitResult& Hit)
{
    Super::NotifyHit(MyComp, Other, OtherComp, bSelfMoved, HitLocation, HitNormal, NormalImpulse, Hit);
    if (!IsLocallyControlled() || MyComp != GetCapsuleComponent() || !OtherComp ||
        !Hit.bBlockingHit || FMath::Abs(HitNormal.Z) > .6 || LastWalkBlockLog + 1.0 > GetWorld()->GetTimeSeconds())
        return;
    LastWalkBlockLog = GetWorld()->GetTimeSeconds();
    const auto* HitMesh = Cast<UStaticMeshComponent>(OtherComp);
    UE_LOG(LogTemplateCharacter, Display, TEXT("[WalkBlock] actor=%s part=%s mesh=%s instance=%d walker=%s hit_local=%s normal=%s"),
        *GetNameSafe(Other), *OtherComp->GetName(), *GetNameSafe(HitMesh ? HitMesh->GetStaticMesh().Get() : nullptr),
        Hit.Item, *GetActorLocation().ToString(),
        *OtherComp->GetComponentTransform().InverseTransformPosition(HitLocation).ToString(), *HitNormal.ToString());
}

void AStarshatterWarsCharacter::Move(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D MovementVector = Value.Get<FVector2D>();

	if (Controller != nullptr)
	{
		// find out which way is forward
		const FRotator Rotation = Controller->GetControlRotation();
		const FRotator YawRotation(0, Rotation.Yaw, 0);

		// get forward vector
		const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);
	
		// get right vector 
		const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

		// add movement 
		AddMovementInput(ForwardDirection, MovementVector.Y);
		AddMovementInput(RightDirection, MovementVector.X);
	}
}

void AStarshatterWarsCharacter::Look(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D LookAxisVector = Value.Get<FVector2D>();

	if (Controller != nullptr)
	{
		// add yaw and pitch input to controller
		AddControllerYawInput(LookAxisVector.X);
		AddControllerPitchInput(LookAxisVector.Y);
	}
}

bool AStarshatterWarsCharacter::TryUsePoseAnchor()
{
    auto* Movement = GetCharacterMovement();
    auto* Body = GetMesh();
    if (!Movement->IsMovingOnGround() || !Body->GetSkeletalMeshAsset())
        return false;

    AOrionPoseAnchorActor* Nearest = nullptr;
    double MaxDistance = TNumericLimits<double>::Max();
    for (TActorIterator<AOrionPoseAnchorActor> It(GetWorld()); It; ++It)
    {
        const FVector Delta = It->GetActorLocation() - GetActorLocation();
        if (!It->PoseAnimation || It->PoseAnimation->GetSkeleton() != Body->GetSkeletalMeshAsset()->GetSkeleton()
            || FMath::Abs(Delta.Z) > 130.0
            || Delta.SizeSquared2D() >= FMath::Min(MaxDistance, FMath::Square(static_cast<double>(It->InteractionDistance))))
            continue;

        const FVector Eye = GetActorLocation() + FVector(0, 0, 55);
        const FVector BedSide(It->GetActorLocation().X, It->GetActorLocation().Y, Eye.Z);
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(OrionPoseAccess), false, this);
        if (GetWorld()->LineTraceTestByChannel(Eye, BedSide, ECC_GameTraceChannel1, Params)
            || GetWorld()->LineTraceTestByChannel(Eye, BedSide, ECC_Visibility, Params))
            continue;

        MaxDistance = Delta.SizeSquared2D();
        Nearest = *It;
    }
    if (!Nearest)
        return false;

    if (!BeginPoseAction(Nearest->PoseAction, Nearest->PoseAnimation, Nearest->GetActorTransform()))
        return false;

    if (auto* Seat = Cast<AOrionSeatActor>(Nearest); Seat && IsValid(Seat->LinkedTerminal))
        if (auto* Player = Cast<APlayerController>(GetController()))
            Seat->LinkedTerminal->Activate(*Player, true);

    return true;
}

void AStarshatterWarsCharacter::UseReadyRoomTerminal()
{
    auto* PC = Cast<APlayerController>(GetController());
    if (!PC || !PC->IsLocalController())
        return;

    if (!GetActivePoseAction().IsNone())
    {
        EndPoseAction();
        return;
    }
    for (TActorIterator<AOrionDoorIdentificationPanel> It(GetWorld()); It; ++It)
        if (It->TryPressAimedKey(*this, *PC))
            return;

    AOrionCabinControl* HeadFixture = nullptr;
    double FixtureDistance = TNumericLimits<double>::Max();
    for (TActorIterator<AOrionCabinControl> It(GetWorld()); It; ++It)
    {
        double Distance = 0.0;
        if (It->CanUse(*this, Distance) && Distance < FixtureDistance)
        {
            HeadFixture = *It;
            FixtureDistance = Distance;
        }
    }
    if (HeadFixture)
    {
        HeadFixture->Use();
        return;
    }

    AOrionCabinetDoorActor* NearbyDoor = nullptr;
    double ClosestDoor = TNumericLimits<double>::Max();
    for (TActorIterator<AOrionCabinetDoorActor> It(GetWorld()); It; ++It)
    {
        double Distance = 0;
        if (It->CanInteract(*this, Distance) && Distance < ClosestDoor)
        {
            NearbyDoor = *It;
            ClosestDoor = Distance;
        }
    }
    if (NearbyDoor)
    {
        NearbyDoor->ToggleDoor();
        return;
    }

    if (TryUsePoseAnchor())
        return;

    for (TActorIterator<AOrionIslandElevator> It(GetWorld()); It; ++It)
        if (It->CallFromLanding(*this))
            return;

    if (Sim* Simulation = Sim::GetSim())
        if (Ship* Fighter = Simulation->GetPlayerShip())
            if (Ship* Carrier = Fighter->GetCarrier())
                if (auto* Orion = Cast<AOrionShipActor>(Carrier->GetNativePresentation());
                    Orion && Orion->TryBoardFighter(*Fighter, GetActorLocation()))
                    return;

    AOrionReadyRoomTerminal* Nearest = nullptr;
    double BestDistance = TNumericLimits<double>::Max();
    for (TActorIterator<AOrionReadyRoomTerminal> It(GetWorld()); It; ++It)
    {
        if (!It->IsInRange(*this))
            continue;

        const double Distance = FVector::DistSquared(GetActorLocation(), It->GetActorLocation());
        if (Distance < BestDistance)
        {
            Nearest = *It;
            BestDistance = Distance;
        }
    }
    if (Nearest)
        Nearest->Activate(*PC);
}

void AStarshatterWarsCharacter::ExitWalkthrough()
{
    auto* PC = Cast<APlayerController>(GetController());
    if (!PC || !PC->IsLocalController())
        return;

    TArray<UUserWidget*> Screens;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Screens, UMissionBriefingDlg::StaticClass(), false);
    for (UUserWidget* Widget : Screens)
    {
        if (auto* Briefing = Cast<UMissionBriefingDlg>(Widget); Briefing && Briefing->HandleOrionWalkthroughEscape(*PC))
            return;
    }
    UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
}
