#include "OrionTongits.h"
#include "Algo/MaxElement.h"

void FOrionTongits::Deal(FRandomStream& Random)
{
    Table.Reset();
    Stock.Reset();
    Discards.Reset();
    Fighters.Reset();
    Result.Reset();
    Caller = INDEX_NONE;
    bLastStock = false;
    for (int32 P = 0; P < 3; ++P)
    {
        Hands[P].Reset();
        bOpened[P] = bDrawBlocked[P] = false;
    }
    Seat = Winner == INDEX_NONE ? Random.RandRange(0, 2) : Winner;
    PreviousWinner=Winner;
    SidePot+=6;
    for (int32& Chips:Net) Chips=-2;
    Winner = INDEX_NONE;
    for (uint8 Card = 0; Card < 52; ++Card)
        Stock.Add(Card);
    for (int32 Index = Stock.Num() - 1; Index > 0; --Index)
        Stock.Swap(Index, Random.RandRange(0, Index));
    for (int32 Index = 0; Index < 37; ++Index)
        Hands[(Seat + Index) % 3].Add(Stock.Pop(EAllowShrinking::No));
    Phase = EPhase::Play;
}

bool FOrionTongits::IsMeld(TArray<uint8> Cards)
{
    if (Cards.Num() < 3 || Cards.Num() > 13 || Cards.ContainsByPredicate([](uint8 Card) { return Card >= 52; }))
        return false;
    Cards.Sort();
    bool bRun = true;
    bool bSet = Cards.Num() <= 4;
    for (int32 Index = 1; Index < Cards.Num(); ++Index)
    {
        if (Cards[Index] == Cards[Index - 1])
            return false;
        bRun &= Cards[Index] / 13 == Cards[0] / 13 && Cards[Index] == Cards[Index - 1] + 1;
        bSet &= Cards[Index] % 13 == Cards[0] % 13;
    }
    return bRun || bSet;
}

TArray<uint8> FOrionTongits::CardsForMask(TConstArrayView<uint8> Cards, uint32 Mask)
{
    TArray<uint8> Result;
    for (int32 Index = 0; Index < Cards.Num(); ++Index)
        if (Mask & (1u << Index))
            Result.Add(Cards[Index]);
    return Result;
}

TArray<uint32> FOrionTongits::FindMeldMasks(TConstArrayView<uint8> Cards, uint32 Includes)
{
    TArray<uint32> Result;
    uint32 Ranks[13] = {};
    int32 CardIndex[52];
    for (int32& Index : CardIndex)
        Index = INDEX_NONE;
    for (int32 Index = 0; Index < Cards.Num(); ++Index)
    {
        CardIndex[Cards[Index]] = Index;
        Ranks[Cards[Index] % 13] |= 1u << Index;
    }
    const auto AddMeld = [&](uint32 Mask)
    {
        if ((Mask & Includes) == Includes)
            Result.Add(Mask);
    };
    for (uint32 Rank : Ranks)
    {
        const uint32 Count = FMath::CountBits(Rank);
        if (Count >= 3)
            AddMeld(Rank);
        if (Count == 4)
            for (uint32 Bits = Rank; Bits; Bits &= Bits - 1)
                AddMeld(Rank ^ (Bits & (0u - Bits)));
    }
    for (int32 First = 0; First < 52; ++First)
    {
        uint32 Run = 0;
        for (int32 Card = First; Card / 13 == First / 13 && CardIndex[Card] != INDEX_NONE; ++Card)
        {
            Run |= 1u << CardIndex[Card];
            if (Card - First >= 2)
                AddMeld(Run);
        }
    }
    return Result;
}

int32 FOrionTongits::UnmatchedPoints(TConstArrayView<uint8> Cards)
{
    const TArray<uint32> Melds = FindMeldMasks(Cards);
    const uint32 FullHand = (1u << Cards.Num()) - 1;
    TMap<uint32, int32> Memo;
    const auto Solve = [&](auto&& Self, uint32 Hand) -> int32
    {
        if (!Hand)
            return 0;
        if (const int32* Cached = Memo.Find(Hand))
            return *Cached;
        const uint32 First = Hand & (0u - Hand);
        int32 Best = CardPoints(Cards[FMath::CountTrailingZeros(First)]) + Self(Self, Hand ^ First);
        for (const uint32 Mask : Melds)
            if ((Mask & First) && (Mask & Hand) == Mask)
                Best = FMath::Min(Best, Self(Self, Hand ^ Mask));
        Memo.Add(Hand, Best);
        return Best;
    };
    return Solve(Solve, FullHand);
}

bool FOrionTongits::DrawStock()
{
    if (Phase != EPhase::Draw || Stock.IsEmpty())
        return false;
    bDrawBlocked[Seat] = false;
    Hands[Seat].Add(Stock.Pop(EAllowShrinking::No));
    bLastStock = Stock.IsEmpty();
    Phase = EPhase::Play;
    return true;
}

bool FOrionTongits::TakeDiscard(TConstArrayView<uint8> Match)
{
    if (Phase != EPhase::Draw || Discards.IsEmpty() || Match.Contains(Discards.Last()))
        return false;
    for (uint8 Card : Match)
        if (!Hands[Seat].Contains(Card))
            return false;
    TArray<uint8> NewMeld(Match);
    NewMeld.Add(Discards.Last());
    if (!IsMeld(NewMeld))
        return false;

    bDrawBlocked[Seat] = false;
    Hands[Seat].Add(Discards.Pop(EAllowShrinking::No));
    Phase = EPhase::Play;
    return LayMeld(NewMeld);
}

bool FOrionTongits::LayMeld(TConstArrayView<uint8> Cards)
{
    Table.Add({Seat, TArray<uint8>(Cards)});
    for (uint8 Card : Cards)
        Hands[Seat].RemoveSingle(Card);
    bOpened[Seat] = true;
    if (Hands[Seat].IsEmpty())
        FinishRound(Seat, TEXT("Tongits"));
    return true;
}

bool FOrionTongits::Meld(TConstArrayView<uint8> Cards)
{
    if (Phase != EPhase::Play || !IsMeld(TArray<uint8>(Cards)))
        return false;
    for (uint8 Card : Cards)
        if (!Hands[Seat].Contains(Card))
            return false;
    return LayMeld(Cards);
}

bool FOrionTongits::Secret(TConstArrayView<uint8> Cards)
{
    if (Phase!=EPhase::Play || Cards.Num()!=4 || !IsMeld(TArray<uint8>(Cards)) ||
        Cards[0]%13!=Cards[1]%13) return false;
    for (uint8 Card:Cards) if (!Hands[Seat].Contains(Card)) return false;
    Table.Add({Seat,TArray<uint8>(Cards),true});
    for (uint8 Card:Cards) Hands[Seat].RemoveSingle(Card);
    bOpened[Seat]=true;
    if (Hands[Seat].IsEmpty()) FinishRound(Seat,TEXT("Tongits"));
    return true;
}

bool FOrionTongits::CallTongits()
{
    if (Phase!=EPhase::Play || UnmatchedPoints(Hands[Seat])!=0) return false;
    FinishRound(Seat,TEXT("Tongits"));
    return true;
}

bool FOrionTongits::Sapaw(int32 MeldIndex, uint8 Card)
{
    if (Phase != EPhase::Play || !Table.IsValidIndex(MeldIndex) || !Hands[Seat].Contains(Card))
        return false;
    FMeld& Target = Table[MeldIndex];
    if (Target.bSecret) return false;
    TArray<uint8> Extended = Target.Cards;
    Extended.Add(Card);
    if (!IsMeld(Extended))
        return false;
    if (Target.Seat!=Seat && Card%13==0) ++Target.OutsideAces;
    Target.Cards = MoveTemp(Extended);
    Hands[Seat].RemoveSingle(Card);
    bDrawBlocked[Target.Seat] = true;
    if (Hands[Seat].IsEmpty())
        FinishRound(Seat, TEXT("Tongits"));
    return true;
}

bool FOrionTongits::Discard(uint8 Card)
{
    if (Phase != EPhase::Play || Hands[Seat].RemoveSingle(Card) == 0)
        return false;
    Discards.Add(Card);
    if (UnmatchedPoints(Hands[Seat]) == 0)
        FinishRound(Seat, TEXT("Tongits"));
    else if (bLastStock)
        FinishStock();
    else
    {
        Seat = (Seat + 1) % 3;
        Phase = EPhase::Draw;
    }
    return true;
}

void FOrionTongits::FinishStock()
{
    int32 Best = MAX_int32;
    int32 BestSeat = INDEX_NONE;
    for (int32 Offset = 0; Offset < 3; ++Offset)
    {
        const int32 Player = (Seat + Offset) % 3;
        const int32 Points = UnmatchedPoints(Hands[Player]);
        if (bOpened[Player] && Points < Best)
        {
            Best = Points;
            BestSeat = Player;
        }
    }
    FinishRound(BestSeat, TEXT("stock exhausted"));
}

bool FOrionTongits::CallDraw()
{
    if (Phase != EPhase::Draw || !bOpened[Seat] || bDrawBlocked[Seat])
        return false;
    Caller = Seat;
    Fighters.Reset();
    Seat = (Seat + 1) % 3;
    Phase = EPhase::Challenge;
    while (Phase==EPhase::Challenge && !CanFight()) AnswerDraw(false);
    return true;
}

bool FOrionTongits::AnswerDraw(bool bFight)
{
    if (Phase != EPhase::Challenge || (bFight && !CanFight()))
        return false;
    if (bFight)
        Fighters.Add(Seat);
    Seat = (Seat + 1) % 3;
    if (Seat != Caller)
        return CanFight() || AnswerDraw(false);

    int32 BestSeat = Caller;
    int32 BestPoints = UnmatchedPoints(Hands[Caller]);
    for (int32 Fighter : Fighters)
    {
        const int32 Points = UnmatchedPoints(Hands[Fighter]);
        if (Points < BestPoints || (Points == BestPoints && BestSeat == Caller))
        {
            BestPoints = Points;
            BestSeat = Fighter;
        }
    }
    FinishRound(BestSeat, Fighters.IsEmpty() ? TEXT("uncontested Draw") : TEXT("fought Draw"));
    return true;
}

void FOrionTongits::FinishRound(int32 InWinner, const TCHAR* How)
{
    Winner = InWinner;
    Phase = EPhase::Finished;
    const TCHAR* Names[] = {TEXT("You"), TEXT("Mateo"), TEXT("Lani")};
    if (InWinner == INDEX_NONE)
        Result = TEXT("Stock exhausted. All three hands burned.");
    else
    {
        ++Wins[Winner];
        int32 Ranks[13]={};
        for (uint8 Card:Hands[Winner]) ++Ranks[Card%13];
        int32 Aces=Ranks[0],Secrets=0;
        for (int32 Count:Ranks) if (Count==4) ++Secrets;
        for (const auto& Group:Table)
        {
            if (Group.Seat!=Winner) continue;
            if (Group.bSecret) ++Secrets;
            for (uint8 Card:Group.Cards) if (Card%13==0) ++Aces;
            Aces-=Group.OutsideAces;
        }
        const int32 Base=(!FCString::Strcmp(How,TEXT("Tongits")) || !Fighters.IsEmpty())?3:1;
        const int32 Each=Base+Aces+3*Secrets;
        for (int32 P=0;P<3;++P)
        {
            if (P==Winner) continue;
            const int32 Payment=Each+(bOpened[P]?0:1);
            Net[P]-=Payment;
            Net[Winner]+=Payment;
        }
        const int32 Prize=Winner==PreviousWinner?SidePot:0;
        Net[Winner]+=Prize;
        SidePot-=Prize;
        Result=FString::Printf(TEXT("%s won by %s. Base %d   Aces %d   Secret fours %d   Pot won %d"),
            Names[Winner],How,Base,Aces,Secrets,Prize);
        for (int32 P=0;P<3;++P)
            if (P!=Winner && !bOpened[P]) Result+=FString::Printf(TEXT("   Sunog %s"),Names[P]);
    }
}

bool FOrionTongits::PlayCrewTurn(int32 FightLimit, int32 DrawLimit)
{
    if (Seat == 0 || Phase == EPhase::Finished)
        return false;
    if (Phase == EPhase::Challenge)
        return AnswerDraw(CanFight() && UnmatchedPoints(Hands[Seat]) <= FightLimit);

    auto& Hand = Hands[Seat];
    if (Phase == EPhase::Draw)
    {
        if (UnmatchedPoints(Hand) <= DrawLimit && CallDraw())
            return true;

        bool bDiscardTaken = false;
        if (!Discards.IsEmpty())
        {
            TArray<uint8> Candidate = Hand;
            const uint32 Required = 1u << Candidate.Num();
            Candidate.Add(Discards.Last());
            const auto Matches = FindMeldMasks(Candidate, Required);
            if (!Matches.IsEmpty())
                bDiscardTaken = TakeDiscard(CardsForMask(Candidate, Matches[0] ^ Required));
        }
        if (!bDiscardTaken && !DrawStock())
            return false;
    }
    while (Phase == EPhase::Play)
    {
        const auto Melds = FindMeldMasks(Hand);
        if (Melds.IsEmpty())
            break;
        uint32 Biggest = Melds[0];
        for (uint32 Mask : Melds)
            if (FMath::CountBits(Mask) > FMath::CountBits(Biggest))
                Biggest = Mask;
        const auto Group=CardsForMask(Hand,Biggest);
        if (!Secret(Group)) Meld(Group);
    }
    for (int32 Index = Hand.Num() - 1; Index >= 0 && Phase == EPhase::Play; --Index)
        for (int32 Group = 0; Group < Table.Num(); ++Group)
            if (Sapaw(Group, Hand[Index]))
                break;
    if (Phase != EPhase::Play)
        return true;
    const uint8* Highest = Algo::MaxElementBy(Hand, [](uint8 Card) { return CardPoints(Card); });
    return Highest && Discard(*Highest);
}

FString FOrionTongits::CardLabel(uint8 Card)
{
    const TCHAR* Ranks[] = {TEXT("A"), TEXT("2"), TEXT("3"), TEXT("4"), TEXT("5"), TEXT("6"), TEXT("7"),
        TEXT("8"), TEXT("9"), TEXT("10"), TEXT("J"), TEXT("Q"), TEXT("K")};
    const TCHAR* Suits[] = {TEXT("♠"), TEXT("♥"), TEXT("♣"), TEXT("♦")};
    return FString(Ranks[Card % 13]) + Suits[Card / 13];
}
