#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Engine/DataTable.h"
#include "Templates/Function.h"
#include "GameStructs.h" // for FRankInfo/FMedalInfo (or move them)
#include "AwardInfoRegistry.generated.h"

UCLASS()
class STARSHATTERWARS_API UAwardInfoRegistry : public UObject
{
    GENERATED_BODY()

public:
    static void Initialize(const TArray<FRankInfo>& Ranks, const TArray<FMedalInfo>& Medals);
    static void Initialize(UDataTable* InRankTable, UDataTable* InMedalTable);
    static bool IsInitialized();
    static void Reset();

    // Ranks
    static const FRankInfo* FindRank(int32 RankId, EEMPIRE_NAME Empire = EEMPIRE_NAME::Terellian);
    static int32 RankFromName(const FString& Name);
    static int32 RankForPoints(int32 Points, int32 UnloadedFallback = 0);
    static const TCHAR* RankName(int32 RankId, EEMPIRE_NAME Empire = EEMPIRE_NAME::Terellian);
    static const TCHAR* RankAbrv(int32 RankId, EEMPIRE_NAME Empire = EEMPIRE_NAME::Terellian);
    static const TCHAR* RankDescription(int32 RankId, EEMPIRE_NAME Empire = EEMPIRE_NAME::Terellian);

    // Medals
    static const FMedalInfo* FindMedal(int32 MedalId, EEMPIRE_NAME Empire = EEMPIRE_NAME::Terellian);
    static const TCHAR* MedalName(int32 MedalId, EEMPIRE_NAME Empire = EEMPIRE_NAME::Terellian);
    static const TCHAR* MedalAbrv(int32 MedalId);          // optional if medals do not have abrv
    static const TCHAR* MedalDescription(int32 MedalId, EEMPIRE_NAME Empire = EEMPIRE_NAME::Terellian);
    static void ForEachMedal(TFunctionRef<void(const FMedalInfo&)> Fn);

private:
    friend class FPlayerRankProgressionTest;
    friend class FMedalEligibilityTest;
    friend class FTrainingCompletionAwardTest;
    friend class FCampaignRankLookupTest;
    static void BuildCaches();

    template<typename TRow, typename TKey>
    static const TRow* FindByKey(const TMap<TKey, const TRow*>& Map, TKey Key)
    {
        if (const TRow* const* Found = Map.Find(Key))
            return *Found;
        return nullptr;
    }

    static const TCHAR* SafeStr(const FString& S, const TCHAR* Fallback);

private:
    static TArray<FRankInfo> OwnedRanks;
    static TArray<FMedalInfo> OwnedMedals;
    static TWeakObjectPtr<UDataTable> RankTable;
    static TWeakObjectPtr<UDataTable> MedalTable;

    static TMap<int32, const FRankInfo*> RankById;
    static TMap<int32, const FMedalInfo*> MedalById;
};
