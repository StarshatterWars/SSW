#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/HUD.h"
#include "GroposArena.generated.h"

UENUM()
enum class EGroposKind : uint8 { Core, Relay, Drone, Marine };

USTRUCT()
struct FGroposUnit
{
    GENERATED_BODY()
    UPROPERTY() FVector2D Position{};
    UPROPERTY() EGroposKind Kind = EGroposKind::Marine;
    UPROPERTY() int32 Pilot = INDEX_NONE;
    UPROPERTY() uint8 Team = 0;
    UPROPERTY() int32 Health = 100;
    FVector2D Goal{};
    int32 Cooldown = 0;
    int32 Respawn = 0;
    int32 Maximum() const;
};

UCLASS()
class AGroposState : public AGameStateBase
{
    GENERATED_BODY()
public:
    UPROPERTY(Replicated) TArray<FGroposUnit> Units;
    UPROPERTY(Replicated) int32 Winner = INDEX_NONE;
    void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
};

UCLASS()
class AGroposController : public APlayerController
{
    GENERATED_BODY()
public:
    void BeginPlay() override;
    void PlayerTick(float DeltaSeconds) override;
    UFUNCTION(Server, Reliable) void MoveMarine(FVector2D Point);
};

UCLASS()
class AGroposArena : public AGameModeBase
{
    GENERATED_BODY()
public:
    AGroposArena();
    void BeginPlay() override;
    void PostLogin(APlayerController* NewPlayer) override;
    void Logout(AController* Exiting) override;
private:
    FTimerHandle StepTimer;
    int32 StepNumber = 0;
    void Step();
};

UCLASS()
class AGroposHUD : public AHUD
{
    GENERATED_BODY()
public:
    void DrawHUD() override;
};
