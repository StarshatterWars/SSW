#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionTongits.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionTongitsTest, "Starshatter.Orion.Tongits",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionTongitsTest::RunTest(const FString& Parameters)
{
    TestTrue(TEXT("Ace-low suited run"), FOrionTongits::IsMeld({0, 1, 2}));
    TestFalse(TEXT("No King-to-Ace wrapping"), FOrionTongits::IsMeld({11, 12, 0}));
    TestTrue(TEXT("Matching ranks across suits"), FOrionTongits::IsMeld({0, 13, 26}));
    TestFalse(TEXT("Duplicate cards are invalid"), FOrionTongits::IsMeld({0, 0, 0}));
    const TArray<uint8> Hand = {0, 1, 2, 13, 26, 39, 12};
    TestEqual(TEXT("Overlapping melds leave the lowest possible total"), FOrionTongits::UnmatchedPoints(Hand), 10);

    FRandomStream Seed(1212);
    FOrionTongits Game;
    Game.Deal(Seed);
    TestEqual(TEXT("Dealer receives thirteen cards"), Game.Hands[Game.Seat].Num(), 13);
    TestEqual(TEXT("Stock contains fifteen cards"), Game.Stock.Num(), 15);
    TSet<uint8> All;
    for (const auto& Cards : Game.Hands)
        for (uint8 Card : Cards)
            All.Add(Card);
    for (uint8 Card : Game.Stock)
        All.Add(Card);
    TestEqual(TEXT("Deal has one of each of the 52 cards"), All.Num(), 52);
    TestFalse(TEXT("Dealer already drew an extra card"), Game.DrawStock());

    using EPhase = FOrionTongits::EPhase;
    for (int32 Step = 0; Step < 120 && Game.Phase != EPhase::Finished; ++Step)
    {
        if (Game.Seat != 0)
        {
            TestTrue(TEXT("Crew has a legal turn"), Game.PlayCrewTurn());
            continue;
        }
        if (Game.Phase == EPhase::Challenge)
            Game.AnswerDraw(false);
        else
        {
            if (Game.Phase == EPhase::Draw)
                Game.DrawStock();
            Game.Discard(Game.Hands[0].Last());
        }
    }
    TestTrue(TEXT("A complete hand reaches a result"), Game.Phase == EPhase::Finished);
    return true;
}
#endif
