#include "OrionTongitsPanel.h"
#include "OrionTongits.h"
#include "../Actors/OrionMWRWallet.h"
#include "../Mission/MissionUIStyle.h"
#include "../Actors/NPCTongitsActor.h"
#include "InputCoreTypes.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Images/SImage.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/Texture2D.h"

TSharedRef<SWidget> MakeMWRCard(int32 Id,float Width)
{
    const TCHAR* Suits[]={TEXT("Spades"),TEXT("Hearts"),TEXT("Clubs"),TEXT("Diamonds")};
    const TCHAR* Ranks[]={TEXT("A"),TEXT("2"),TEXT("3"),TEXT("4"),TEXT("5"),TEXT("6"),TEXT("7"),TEXT("8"),TEXT("9"),TEXT("10"),TEXT("J"),TEXT("Q"),TEXT("K")};
    const FString Base=TEXT("/Game/TeddysPokerClub/RingGamePokerBlueprint/Textures/CardDeck/");
    const FString Face=Id<0 ? TEXT("T_BackBlackGold_HighRes_Diffuse") :
        FString::Printf(TEXT("T_2ColorCards_Deck1_HighRes_%s%s_Diffuse"),Suits[Id/13],Ranks[Id%13]);
    auto* Texture=LoadObject<UTexture2D>(nullptr,Id<0 ? TEXT("/Game/ThirdPerson/OrionRecreation/T_CardBack") : *(Base+Face));
    if (!Texture) return SNew(STextBlock).Text(FText::FromString(Id<0?TEXT("?"):FOrionTongits::CardLabel(Id)));
    struct FCardImage
    {
        TStrongObjectPtr<UTexture2D> Asset;
        FSlateBrush Brush;
        explicit FCardImage(UTexture2D* InTexture):Asset(InTexture)
        {
            Brush.SetResourceObject(InTexture);
            Brush.DrawAs=ESlateBrushDrawType::Image;
        }
    };
    auto Image=MakeShared<FCardImage>(Texture);
    return SNew(SBox).WidthOverride(Width).HeightOverride(Width*1.4f)
        [SNew(SImage).Image_Lambda([Image]() -> const FSlateBrush* { return &Image->Brush; })];
}


namespace
{
class SOrionTongitsPanel : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionTongitsPanel) {}
        SLATE_ARGUMENT(ANPCTongitsActor*, First)
        SLATE_ARGUMENT(ANPCTongitsActor*, Second)
        SLATE_EVENT(FSimpleDelegate, OnClose)
    SLATE_END_ARGS()

    static int32 SeedForReview()
    {
        for (int32 Seed=0;Seed<100;++Seed)
        {
            FRandomStream Stream(Seed);
            if (Stream.RandRange(0,2)==0) return Seed;
        }
        return 0;
    }

    void Construct(const FArguments& Args)
    {
        Crew[0] = Args._First;
        Crew[1] = Args._Second;
        Close = Args._OnClose;
        if (Args._First) Random.GenerateNewSeed();
        else Random.Initialize(SeedForReview());
        bLobby=Args._First && Wallet.Bind(Args._First->GetWorld(),TEXT("Tongits"));
        if (!bLobby)
        {
            Game.Deal(Random);
            FinishCrewTurns();
        }
        ChildSlot
        .HAlign(HAlign_Fill).VAlign(VAlign_Fill)
        [
            SNew(SBorder)
            .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(.018f, .049f, .087f, 1.f))
            .Padding(0.f)
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
                [SNew(SBox).WidthOverride(1280).HeightOverride(720).Padding(FMargin(38,24))
                    [SAssignNew(Rows, SVerticalBox)]]
            ]
        ];
        Rebuild();
    }

    bool SupportsKeyboardFocus() const override { return true; }

    FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event) override
    {
        if (Event.GetKey() != EKeys::Escape && Event.GetKey() != EKeys::Gamepad_FaceButton_Right)
            return FReply::Unhandled();
        if (!bPending) Close.ExecuteIfBound();
        return FReply::Handled();
    }

private:
    using EPhase = FOrionTongits::EPhase;

    FOrionMWRWallet Wallet;
    bool bLobby=false;
    bool bPaid=false;
    bool bPending=false;
    bool bWasPaid=false;
    static constexpr int32 Reserve=19;

    void StartHand(bool Paid)
    {
        if (Paid && !Wallet.Post(-Reserve))
        {
            Notice=TEXT("Unable to reserve 19 CR.");
            Rebuild();
            return;
        }
        bLobby=false;
        if (Paid!=bWasPaid)
        {
            Game.SidePot=0;
            Game.PreviousWinner=Game.Winner=INDEX_NONE;
        }
        bWasPaid=bPaid=Paid;
        Game.Deal(Random);
        RefreshAfterMove(true,TEXT(""));
    }

    void FinishCrewTurns()
    {
        while (Game.Seat != 0 && Game.Phase != EPhase::Finished)
            if (!(Crew[Game.Seat-1].IsValid() ? Crew[Game.Seat-1]->TakeTurn(Game) : Game.PlayCrewTurn()))
                break;
    }

    void RefreshAfterMove(bool bMoved, const TCHAR* Error)
    {
        if (bMoved)
        {
            Selected.Reset();
            TargetMeld = INDEX_NONE;
            Notice.Reset();
            FinishCrewTurns();
            if (bPaid && Game.Phase==EPhase::Finished)
            {
                bPaid=false;
                bPending=!Wallet.Post(Reserve+Game.Net[0]);
            }
        }
        else
            Notice = Error;
        Rebuild();
    }

    void AddText(const FString& Text, int32 Size = 16)
    {
        Rows->AddSlot().AutoHeight().Padding(0, 3)
        [
            SNew(STextBlock).Text(FText::FromString(Text))
            .WrapTextAt(1190.f)
            .ColorAndOpacity(FLinearColor(.81f,.93f,1.f))
            .Font(Text.Contains(TEXT("♠")) || Text.Contains(TEXT("♥")) || Text.Contains(TEXT("♣")) || Text.Contains(TEXT("♦"))
                ? FCoreStyle::GetDefaultFontStyle("Regular",Size) : Size>=20 ? MissionUIStyle::GetSerpentineFont(Size) : MissionUIStyle::GetLimerickFont(Size))
        ];
    }

    void AddButton(const TSharedRef<SHorizontalBox>& Bar, const FString& Label,
        TFunction<void()> Action, bool bEnabled = true, bool bSelected = false)
    {
        Bar->AddSlot().AutoWidth().Padding(3)
        [
            SNew(SButton)
            .IsEnabled(bEnabled)
            .ContentPadding(FMargin(12, 10))
            .Text(FText::FromString(Label))
            .ButtonColorAndOpacity(bSelected ? FLinearColor(.35f, .8f, 1.f) : FLinearColor(.55f,.74f,.91f))
            .OnClicked_Lambda([Action = MoveTemp(Action)]()
            {
                Action();
                return FReply::Handled();
            })
        ];
    }

    void Rebuild()
    {
        Rows->ClearChildren();
        AddText(TEXT("ALLIANCE MWR     /     TCS ORION CV-6     /     TONGITS"), 26);
        const bool HasWallet=Wallet.Owner.IsValid();
        if (HasWallet)
            AddText(FString::Printf(TEXT("Wallet %lld CR     /     1 CR per chip     /     2 CR side pot     /     19 CR reserved"),Wallet.Balance()));
        if (bLobby || bPending)
        {
            const auto Options=SNew(SHorizontalBox);
            if (bPending)
            {
                AddText(TEXT("Payout pending. Retry before leaving the table."));
                AddButton(Options,TEXT("Retry payout"),[this](){ bPending=!Wallet.Post(Reserve+Game.Net[0]); Rebuild(); });
            }
            else
            {
                if (!Notice.IsEmpty()) AddText(Notice);
                AddButton(Options,TEXT("Wallet hand"),[this](){StartHand(true);},Wallet.Balance()>=Reserve);
                AddButton(Options,TEXT("Practice"),[this](){StartHand(false);});
                AddButton(Options,TEXT("[ESC] Leave table"),[this](){Close.ExecuteIfBound();});
            }
            Rows->AddSlot().AutoHeight()[Options];
            return;
        }
        if (HasWallet && Game.Phase!=EPhase::Finished)
            AddText(bPaid ? TEXT("Leaving forfeits the 19 CR reserve.") : TEXT("Practice hand"));
        AddText(FString::Printf(TEXT("Hands won   You %d  /  Mateo %d  /  Lani %d"),
            Game.Wins[0], Game.Wins[1], Game.Wins[2]));
        AddText(FString::Printf(TEXT("Two-win pot   %d chips     /     Changing mode or leaving ends the streak."),Game.SidePot));
        if (Game.Phase==EPhase::Finished)
            AddText(FString::Printf(TEXT("Net chips     You %+d     Mateo %+d     Lani %+d"),Game.Net[0],Game.Net[1],Game.Net[2]));
        FString Top = Game.Discards.IsEmpty() ? TEXT("Empty") : FOrionTongits::CardLabel(Game.Discards.Last());
        AddText(FString::Printf(TEXT("Stock %d    Discard %s    Mateo %d cards    Lani %d cards"),
            Game.Stock.Num(), *Top, Game.Hands[1].Num(), Game.Hands[2].Num()));

        const auto TableRows = SNew(SVerticalBox);
        Rows->AddSlot().FillHeight(1.f).Padding(0,10)
            [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
             .BorderBackgroundColor(FLinearColor(.028f,.095f,.14f)).Padding(14)
             [SNew(SScrollBox) + SScrollBox::Slot()[TableRows]]];
        TableRows->AddSlot().AutoHeight().Padding(0,0,0,8)
            [SNew(STextBlock).Font(MissionUIStyle::GetSerpentineFont(15)).Text(INVTEXT("TABLE MELDS"))];
        const TCHAR* Names[] = {TEXT("You"), TEXT("Mateo"), TEXT("Lani")};
        for (int32 Index = 0; Index < Game.Table.Num(); ++Index)
        {
            const auto Group = SNew(SHorizontalBox);
            TableRows->AddSlot().AutoHeight()[Group];
            const auto& Meld = Game.Table[Index];
            FString Label = Names[Meld.Seat];
            if (Meld.bSecret && Meld.Seat!=0 && Game.Phase!=EPhase::Finished)
            {
                Group->AddSlot().AutoWidth()[SNew(STextBlock).Text(FText::FromString(Label+TEXT("    Secret four")))];
                continue;
            }
            if (Meld.bSecret) Label+=TEXT("    Secret");
            TArray<uint8> Cards = Meld.Cards;
            Cards.Sort();

            AddButton(Group, Label, [this, Index]()
            {
                TargetMeld = Index;
                Rebuild();
            }, Game.Phase == EPhase::Play, TargetMeld == Index);
            for (uint8 Value:Cards)
                Group->AddSlot().AutoWidth().Padding(2)[MakeMWRCard(Value,43.f)];
        }

        auto Hand = Game.Hands[0];
        Hand.Sort();
        for (int32 First = 0; First < Hand.Num(); First += 13)
        {
            const auto HandRow = SNew(SHorizontalBox);
            Rows->AddSlot().AutoHeight()[HandRow];
            for (int32 Index = First; Index < FMath::Min(First + 13, Hand.Num()); ++Index)
            {
                const uint8 Card = Hand[Index];
                HandRow->AddSlot().FillWidth(1.f).MaxWidth(90).Padding(3,Selected.Contains(Card)?0.f:9.f,3,Selected.Contains(Card)?9.f:0.f)
                [
                    SNew(SButton)
                    .IsEnabled(Game.Phase != EPhase::Finished && Game.Phase != EPhase::Challenge)
                    .ButtonColorAndOpacity(Selected.Contains(Card) ? FLinearColor(.35f, .8f, .83f) : FLinearColor::White)
                    .ContentPadding(FMargin(2))
                    .OnClicked_Lambda([this, Card]()
                    {
                        if (!Selected.RemoveSingle(Card))
                            Selected.Add(Card);
                        Rebuild();
                        return FReply::Handled();
                    })
                    [
                        MakeMWRCard(Card,72.f)
                    ]
                ];
            }
        }

        switch (Game.Phase)
        {
        case EPhase::Draw:
            AddText(Notice.IsEmpty() ? TEXT("Draw from stock, or select cards to meld with the top discard.") : Notice);
            break;
        case EPhase::Play:
            AddText(Notice.IsEmpty() ? TEXT("Select cards to meld, add to a table meld, or discard one.") : Notice);
            break;
        case EPhase::Challenge:
            AddText(Game.CanFight() ? TEXT("A crewmate called Draw. Fight or fold.") : TEXT("A crewmate called Draw. Only an opened hand can fight."));
            break;
        case EPhase::Finished:
            AddText(Game.Result, 17);
            break;
        }

        const auto Actions = SNew(SHorizontalBox);
        Rows->AddSlot().AutoHeight().Padding(0, 7)[Actions];
        if (Game.Phase == EPhase::Draw)
        {
            AddButton(Actions, TEXT("Draw stock"), [this]() { RefreshAfterMove(Game.DrawStock(), TEXT("Stock is empty.")); });
            AddButton(Actions, TEXT("Take discard"), [this]()
            {
                RefreshAfterMove(Game.TakeDiscard(Selected), TEXT("The discard must complete a set or suited run using the selected cards."));
            }, !Game.Discards.IsEmpty() && Selected.Num() >= 2);
            AddButton(Actions, TEXT("Call Draw"), [this]()
            {
                RefreshAfterMove(Game.CallDraw(), TEXT("Open a meld first. A recent sapaw can also block a Draw."));
            });
        }
        if (Game.Phase == EPhase::Play)
        {
            AddButton(Actions,TEXT("Secret four"),[this](){RefreshAfterMove(Game.Secret(Selected),TEXT("Select four matching ranks from your hand."));},Selected.Num()==4);
            AddButton(Actions,TEXT("Tongits"),[this](){RefreshAfterMove(Game.CallTongits(),TEXT("All cards must form melds."));},FOrionTongits::UnmatchedPoints(Game.Hands[0])==0);
            AddButton(Actions, TEXT("Show meld"), [this]() { RefreshAfterMove(Game.Meld(Selected), TEXT("Select a valid set or suited run.")); }, Selected.Num() >= 3);
            AddButton(Actions, TEXT("Sapaw"), [this]() { RefreshAfterMove(Game.Sapaw(TargetMeld, Selected[0]), TEXT("That card cannot extend the selected meld.")); },
                TargetMeld != INDEX_NONE && Selected.Num() == 1);
            AddButton(Actions, TEXT("Discard"), [this]() { RefreshAfterMove(Game.Discard(Selected[0]), TEXT("Select one card from your hand.")); }, Selected.Num() == 1);
        }
        if (Game.Phase == EPhase::Challenge)
        {
            AddButton(Actions, TEXT("Fight"), [this]() { RefreshAfterMove(Game.AnswerDraw(true), TEXT("Your hand must be open.")); }, Game.CanFight());
            AddButton(Actions, TEXT("Fold"), [this]() { RefreshAfterMove(Game.AnswerDraw(false), TEXT("No Draw is pending.")); });
        }
        if (Game.Phase == EPhase::Finished)
        {
            if (HasWallet) AddButton(Actions,TEXT("Wallet hand"),[this](){StartHand(true);},Wallet.Balance()>=Reserve);
            AddButton(Actions,TEXT("Deal practice hand"),[this](){StartHand(false);});
        }
        AddButton(Actions, TEXT("[ESC] Leave table"), [this]() { Close.ExecuteIfBound(); });
    }

    TWeakObjectPtr<ANPCTongitsActor> Crew[2];
    FOrionTongits Game;
    FRandomStream Random;
    TSharedPtr<SVerticalBox> Rows;
    TArray<uint8> Selected;
    int32 TargetMeld = INDEX_NONE;
    FString Notice;
    FSimpleDelegate Close;
};
}

TSharedRef<SWidget> MakeOrionTongitsPanel(FSimpleDelegate Close, ANPCTongitsActor* First, ANPCTongitsActor* Second)
{
    return SNew(SOrionTongitsPanel).First(First).Second(Second).OnClose(MoveTemp(Close));
}

namespace
{
class SOrionMWRHandbook : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionMWRHandbook) {}
        SLATE_EVENT(FSimpleDelegate, OnClose)
    SLATE_END_ARGS()
    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnPreviewKeyDown(const FGeometry&,const FKeyEvent& Key) override
    {
        if (Key.GetKey()!=EKeys::Escape && Key.GetKey()!=EKeys::Gamepad_FaceButton_Right) return FReply::Unhandled();
        Close.ExecuteIfBound();
        return FReply::Handled();
    }
    void Construct(const FArguments& Args)
    {
        Close=Args._OnClose;
        TSharedPtr<SScrollBox> Pages;
        ChildSlot[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(.017f,.042f,.079f,1.f)).Padding(36)
            [SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,18)
            [SNew(SHorizontalBox)
                +SHorizontalBox::Slot()[SNew(STextBlock).Font(MissionUIStyle::GetSerpentineFont(23)).AutoWrapText(true)
                    .Text(INVTEXT("ALLIANCE MWR    /    ORION PLAYER'S HANDBOOK"))]
                +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(INVTEXT("[ESC] Close"))
                    .OnClicked_Lambda([this](){Close.ExecuteIfBound();return FReply::Handled();})]]
            +SVerticalBox::Slot()[SAssignNew(Pages,SScrollBox)]]];
        auto Section=[&](const TCHAR* Title,const TCHAR* Body)
        {
            Pages->AddSlot().Padding(0,12,16,4)[SNew(STextBlock).Font(MissionUIStyle::GetSerpentineFont(18))
                .ColorAndOpacity(FLinearColor(.34f,.76f,1.f)).AutoWrapText(true).Text(FText::FromString(Title))];
            Pages->AddSlot().Padding(0,2,24,14)[SNew(STextBlock).Font(MissionUIStyle::GetLimerickFont(17))
                .AutoWrapText(true).Text(FText::FromString(Body))];
        };
        Section(TEXT("01    Taking a seat"),TEXT("Face a station and use the normal Interact command. Esc leaves the game. Practice keeps your career credits separate. Use wallet allows up to 2,000 CR at the station. The difference from each wager or payout goes to your pilot account. Finish a round before leaving. These games use local credits only."));
        Section(TEXT("02    Blackjack"),TEXT("Choose your stake and confirm. Beat the dealer without going over 21. Faces count 10. An ace counts 1 or 11. Hit takes a card. Hold ends your turn. Double adds an equal stake for one last card. Split an eligible pair into two hands with separate bets. Fold concedes the hand. A tie returns the stake. The panel enables legal choices."));
        Section(TEXT("03    Video poker"),TEXT("Choose a bet, then play. Hold cards you want to keep and draw replacements once. Your final five cards pay according to the displayed chart. Look for pairs, two pair, three of a kind, a straight, flush, full house, four of a kind or straight flush. A suited ten through ace is a royal flush."));
        Section(TEXT("04    Bingo"),TEXT("Choose the number of cards and the stake on each. Check the total before starting. Match drawn numbers to your grid. Complete a qualifying line before the draw ends. Check the result and balance before starting the next round."));
        Section(TEXT("05    Dice slots"),TEXT("Choose a wager and start the roll. Read the symbol values at the top of the screen and apply the matching-symbol multiplier. The score chart converts the final total into a prize. Check the last profit before rolling again."));
        Section(TEXT("06    Slots"),TEXT("Open Pay Table to see the paying lines and symbols. Set the active lines and stake per line. The total stake is their product. Play spins once. Auto Play repeats wagers until stopped. Stop it before leaving."));
        Section(TEXT("07    Ring poker"),TEXT("Heads-up against the crew. Both seats put in 5 CR. Keep your two cards private. Check or bet 10 CR before the flop, after three shared cards, after the fourth and after the fifth. A fold gives up the pot. The best five cards out of seven win. Ties split the pot. From strongest to weakest, straight flush, four of a kind, full house, flush, straight, three of a kind, two pair, pair and high card."));
        Section(TEXT("08    Tongits    /    Deal and turns"),TEXT("Three seats use 52 cards. The first dealer is random. The previous winner deals next. The dealer starts with 13 cards, the others with 12. Play goes to the right. The dealer may meld before discarding. On later turns draw from stock, or select at least two cards to meld immediately with the top discard. That discard cannot be used for sapaw. Finish by discarding one card."));
        Section(TEXT("Tongits    /    Melds and sapaw"),TEXT("A set is three or four of one rank. A run is at least three consecutive cards in one suit, ace low. No card can be counted twice. Expose a meld to open. Four matching cards from your hand may open face down as a secret four. Select a table meld and add a fitting card with Sapaw, even before opening. Repeat as needed. If all remaining cards form melds, call Tongits with or without a final discard."));
        Section(TEXT("Tongits    /    Draw and scoring"),TEXT("Before taking a card, an opened player can call Draw unless their meld was extended since their last draw, including by themselves. Open opponents fight or fold. Lowest unmatched points win. An ace counts one, faces ten and others their value. Concealed melds do not count against you. Ties favor the first challenger in turn order. Without challengers the caller wins. After the final stock turn, only open hands compete. Ties favor the last drawer, then the next seat."));
        Section(TEXT("Tongits    /    Wallet hands"),TEXT("One chip costs 1 CR. Each player adds two chips to the side pot. Two consecutive wins collect it. Each loser pays one chip, or three for Tongits or a contested Draw, plus one per winning ace and three per secret four. Aces laid on another hand do not count. Unopened losers pay one extra for sunog. All burned means no winner. A wallet hand reserves 19 CR to cover the largest possible loss. Unused credits return at settlement. Leaving early forfeits the reserve. Switching modes or leaving ends the pot. Rules reference    Pagat, Tong Its."));
        Section(TEXT("09    Quantum Drive"),TEXT("Play at the cabinet. Hold Space to charge and release to launch. A and D control the flippers. Light the three beacons and pass the launch gate to complete a sortie. X, period and Up nudge the table. Repeated nudges can cause tilt. Start with three balls. The first drain within five seconds saves that ball once. Hit the center beacon first within 2.5 seconds for 2,500 extra points. New beacons pay 500 and bank 100. Repeats pay 60. Kickers pay 160 and bank 25. The gate pays 3,000 plus 750 per prior sortie and raises the drain bonus multiplier up to five. Three sorties earn one extra ball. For the Orion Ace award, complete six sorties on one ball. The sixth gate stays lit for four seconds. A timeout clears that run. The award pays 100,000 once per game. Tilt cancels the save and banked bonus. Tab toggles zoom, F3 pauses and F2 restarts. This is a score game."));
        Section(TEXT("10    Other recreation"),TEXT("Pool, foosball and the remaining display cabinets are room furnishings. Only stations with an interaction prompt start a game."));
    }
private:
    FSimpleDelegate Close;
};
}

TSharedRef<SWidget> MakeOrionMWRHandbook(FSimpleDelegate Close)
{
    return SNew(SOrionMWRHandbook).OnClose(MoveTemp(Close));
}
