#include "OrionTongitsPanel.h"
#include "OrionTongits.h"
#include "InputCoreTypes.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
class SOrionTongitsPanel : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionTongitsPanel) {}
        SLATE_EVENT(FSimpleDelegate, OnClose)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Close = Args._OnClose;
        Random.GenerateNewSeed();
        Game.Deal(Random);
        FinishCrewTurns();
        ChildSlot
        .HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(SBorder)
            .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(.035f, .095f, .12f, .99f))
            .Padding(24.f)
            [
                SAssignNew(Rows, SVerticalBox)
            ]
        ];
        Rebuild();
    }

    bool SupportsKeyboardFocus() const override { return true; }

    FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event) override
    {
        if (Event.GetKey() != EKeys::Escape && Event.GetKey() != EKeys::Gamepad_FaceButton_Right)
            return FReply::Unhandled();
        Close.ExecuteIfBound();
        return FReply::Handled();
    }

private:
    using EPhase = FOrionTongits::EPhase;

    void FinishCrewTurns()
    {
        while (Game.Seat != 0 && Game.Phase != EPhase::Finished)
            if (!Game.PlayCrewTurn())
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
        }
        else
            Notice = Error;
        Rebuild();
    }

    void AddText(const FString& Text, int32 Size = 13)
    {
        Rows->AddSlot().AutoHeight().Padding(0, 3)
        [
            SNew(STextBlock).Text(FText::FromString(Text))
            .Font(FCoreStyle::GetDefaultFontStyle("Regular", Size))
        ];
    }

    void AddButton(const TSharedRef<SHorizontalBox>& Bar, const FString& Label,
        TFunction<void()> Action, bool bEnabled = true, bool bSelected = false)
    {
        Bar->AddSlot().AutoWidth().Padding(3)
        [
            SNew(SButton)
            .IsEnabled(bEnabled)
            .ContentPadding(FMargin(9, 7))
            .Text(FText::FromString(Label))
            .ButtonColorAndOpacity(bSelected ? FLinearColor(.35f, .8f, .83f) : FLinearColor::White)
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
        AddText(TEXT("TONGITS"), 28);
        AddText(FString::Printf(TEXT("Hands won   You %d  /  Mateo %d  /  Lani %d"),
            Game.Wins[0], Game.Wins[1], Game.Wins[2]));
        FString Top = Game.Discards.IsEmpty() ? TEXT("Empty") : FOrionTongits::CardLabel(Game.Discards.Last());
        AddText(FString::Printf(TEXT("Stock %d    Discard %s    Mateo %d cards    Lani %d cards"),
            Game.Stock.Num(), *Top, Game.Hands[1].Num(), Game.Hands[2].Num()));

        const auto TableRows = SNew(SVerticalBox);
        Rows->AddSlot().MaxHeight(155).Padding(0, 5)[SNew(SScrollBox) + SScrollBox::Slot()[TableRows]];
        const TCHAR* Names[] = {TEXT("You"), TEXT("Mateo"), TEXT("Lani")};
        for (int32 Index = 0; Index < Game.Table.Num(); ++Index)
        {
            const auto Group = SNew(SHorizontalBox);
            TableRows->AddSlot().AutoHeight()[Group];
            const auto& Meld = Game.Table[Index];
            FString Label = Names[Meld.Seat];
            TArray<uint8> Cards = Meld.Cards;
            Cards.Sort();
            for (uint8 Card : Cards)
                Label += TEXT("    ") + FOrionTongits::CardLabel(Card);
            AddButton(Group, Label, [this, Index]()
            {
                TargetMeld = Index;
                Rebuild();
            }, Game.Phase == EPhase::Play, TargetMeld == Index);
        }

        auto Hand = Game.Hands[0];
        Hand.Sort();
        for (int32 First = 0; First < Hand.Num(); First += 8)
        {
            const auto HandRow = SNew(SHorizontalBox);
            Rows->AddSlot().AutoHeight()[HandRow];
            for (int32 Index = First; Index < FMath::Min(First + 8, Hand.Num()); ++Index)
            {
                const uint8 Card = Hand[Index];
                HandRow->AddSlot().AutoWidth().Padding(3)
                [
                    SNew(SButton)
                    .IsEnabled(Game.Phase != EPhase::Finished && Game.Phase != EPhase::Challenge)
                    .ButtonColorAndOpacity(Selected.Contains(Card) ? FLinearColor(.35f, .8f, .83f) : FLinearColor::White)
                    .ContentPadding(FMargin(12, 10))
                    .OnClicked_Lambda([this, Card]()
                    {
                        if (!Selected.RemoveSingle(Card))
                            Selected.Add(Card);
                        Rebuild();
                        return FReply::Handled();
                    })
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(FOrionTongits::CardLabel(Card)))
                        .ColorAndOpacity(FSlateColor(Card / 13 % 2 ? FLinearColor(.8f, .09f, .06f) : FLinearColor(.06f, .11f, .14f)))
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 17))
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
            AddButton(Actions, TEXT("Deal again"), [this]()
            {
                Game.Deal(Random);
                RefreshAfterMove(true, TEXT(""));
            });
        AddButton(Actions, TEXT("Leave table"), [this]() { Close.ExecuteIfBound(); });
    }

    FOrionTongits Game;
    FRandomStream Random;
    TSharedPtr<SVerticalBox> Rows;
    TArray<uint8> Selected;
    int32 TargetMeld = INDEX_NONE;
    FString Notice;
    FSimpleDelegate Close;
};
}

TSharedRef<SWidget> MakeOrionTongitsPanel(FSimpleDelegate Close)
{
    return SNew(SOrionTongitsPanel).OnClose(MoveTemp(Close));
}
