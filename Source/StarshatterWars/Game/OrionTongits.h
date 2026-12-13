#pragma once

#include "CoreMinimal.h"

class FOrionTongits
{
public:
    enum class EPhase : uint8 { Draw, Play, Challenge, Finished };
    struct FMeld
    {
        int32 Seat;
        TArray<uint8> Cards;
        bool bSecret=false;
        int32 OutsideAces=0;
    };

    void Deal(FRandomStream& Random);
    bool DrawStock();
    bool TakeDiscard(TConstArrayView<uint8> Match);
    bool Meld(TConstArrayView<uint8> Cards);
    bool Secret(TConstArrayView<uint8> Cards);
    bool CallTongits();
    bool Sapaw(int32 MeldIndex, uint8 Card);
    bool Discard(uint8 Card);
    bool CallDraw();
    bool AnswerDraw(bool bFight);
    bool CanFight() const { return bOpened[Seat]; }
    bool PlayCrewTurn(int32 FightLimit = 15, int32 DrawLimit = 7);

    static bool IsMeld(TArray<uint8> Cards);
    static int32 UnmatchedPoints(TConstArrayView<uint8> Cards);
    static FString CardLabel(uint8 Card);

    TArray<uint8> Hands[3];
    TArray<FMeld> Table;
    TArray<uint8> Stock;
    TArray<uint8> Discards;
    int32 Seat = 0;
    int32 Winner = INDEX_NONE;
    int32 Wins[3] = {};
    int32 SidePot=0;
    int32 Net[3]={};
    int32 PreviousWinner=INDEX_NONE;
    FString Result;
    EPhase Phase = EPhase::Finished;

private:
    static int32 CardPoints(uint8 Card) { return FMath::Min<int32>((Card % 13) + 1, 10); }
    static TArray<uint32> FindMeldMasks(TConstArrayView<uint8> Cards, uint32 Includes = 0);
    static TArray<uint8> CardsForMask(TConstArrayView<uint8> Cards, uint32 Mask);
    bool LayMeld(TConstArrayView<uint8> Cards);
    void FinishStock();
    void FinishRound(int32 InWinner, const TCHAR* How);

    bool bOpened[3] = {};
    bool bDrawBlocked[3] = {};
    bool bLastStock = false;
    int32 Caller = INDEX_NONE;
    TArray<int32, TInlineAllocator<3>> Fighters;
};
