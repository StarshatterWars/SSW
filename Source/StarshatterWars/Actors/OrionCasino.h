#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionMWRWallet.h"
#include "OrionCasino.generated.h"

class UUserWidget;
class SWidget;
class IInputProcessor;

UCLASS(Abstract)
class STARSHATTERWARS_API AOrionCasino : public AActor
{
    GENERATED_BODY()
public:
    AOrionCasino();
    static AOrionCasino* Target(APlayerController& Controller, FTransform& OutMount);
    bool Open(APlayerController& Controller);
    void Leave();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    const TCHAR* Title() const;
    bool CheckAssets() const;
protected:
    int32 Game = 0;
    FName BalanceField;
    FOrionMWRWallet Wallet;
    virtual int32* Credits();
    virtual void Fund(int32 Amount);
    virtual TSharedPtr<SWidget> Panel(APlayerController& Controller);
private:
    UPROPERTY(Transient)
    TObjectPtr<UUserWidget> GamePanel;
    UPROPERTY(Transient)
    TObjectPtr<AActor> Arcade;
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<class USkeletalMeshComponent> Body;
    TWeakObjectPtr<UClass> PreviousClass;
    TSharedPtr<SWidget> Overlay;
    TSharedPtr<IInputProcessor> ExitKeys;
    bool bCursor = false;
    bool bPlaying = false;
    int32 LastCredits=0;
    bool bWallet=false;
    bool bChosen=false;
    FString Status;
    FTimerHandle WalletTimer;
    void Choose(bool bUseWallet);
    bool Settle();
    void CheckBalance();
    void ApplyMWRStyle();
    void Restore();
};

UCLASS()
class AOrionBlackjack : public AOrionCasino
{
    GENERATED_BODY()
public:
    AOrionBlackjack();
};
UCLASS()
class AOrionVideoPoker : public AOrionCasino
{
    GENERATED_BODY()
public:
    AOrionVideoPoker();
};
UCLASS()
class AOrionBingo : public AOrionCasino
{
    GENERATED_BODY()
public:
    AOrionBingo();
};
UCLASS()
class AOrionDiceSlots : public AOrionCasino
{
    GENERATED_BODY()
public:
    AOrionDiceSlots();
};
UCLASS()
class AOrionSlots : public AOrionCasino
{
    GENERATED_BODY()
public:
    AOrionSlots();
};
UCLASS()
class AOrionRingPoker : public AOrionCasino
{
    GENERATED_BODY()
public:
    AOrionRingPoker() { Game = 5; }
    static uint32 HandValue(const TArray<int32>& Cards);
protected:
    virtual TSharedPtr<SWidget> Panel(APlayerController& Controller) override;
private:
    TArray<int32> Deck;
    int32 Board = 0;
    int32* Credits() override { return &Stack; }
    void Fund(int32 Amount) override;
    TSharedPtr<class SHorizontalBox> CardRow;
    void RefreshCards();
    int32 Stack = 200;
    int32 Pot = 0;
    FString Result;
    void Deal();
    void Advance(bool bBet);
    FText Summary() const;
};
