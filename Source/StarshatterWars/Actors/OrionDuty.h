#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OrionDuty.generated.h"

class UStarshatterPlayerSubsystem;

// Human postings live on the career. Crew carry an independent watch assignment.
UCLASS(ClassGroup=Orion, meta=(BlueprintSpawnableComponent))
class UOrionDuty : public UActorComponent
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Orion")
    FName Department;

    UPROPERTY(EditAnywhere, Category="Orion", meta=(ClampMin="0"))
    int32 Rank = 0;

    static bool PostPlayer(UStarshatterPlayerSubsystem& Players, FName Department);
};

struct FOrionDoorRule
{
    FIntVector Sill;
    FVector Room;
    FVector Inward;
    int32 MinimumRank;
    const TCHAR* Department;
    const TCHAR* Branch;
    static const FColor* BranchTint(FName Branch);
    static FName SignBranch(const FVector& Position, const FString& Label);
    static const FOrionDoorRule* Find(const FVector& LocalSill);
    bool Admits(int32 Rank, FName Posting) const
    {
        return !*Department || (Rank >= MinimumRank && Posting == FName(Department));
    }
    bool IsEntry(const FVector& LocalPawn) const
    {
        return FVector::DotProduct(LocalPawn - FVector(Sill), Inward) < -15.;
    }
    static void Credentials(const APawn& Pawn, int32& Rank, FName& Posting);
    bool Allows(const APawn& Pawn) const;
};
