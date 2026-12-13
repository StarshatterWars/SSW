#include "OrionCasino.h"
#include "../Game/OrionTongitsPanel.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
uint32 OrionFive(const int32* Five)
{
    int32 Count[15]={};
    bool Flush=true;
    for (int32 I=0; I<5; ++I)
    {
        ++Count[Five[I]%13+2];
        Flush &= Five[I]/13==Five[0]/13;
    }
    int32 High=0, Run=0;
    for (int32 Rank=14; Rank>=1; --Rank)
    {
        Run=Count[Rank==1?14:Rank]?Run+1:0;
        if (Run==5) { High=Rank+4; break; }
    }
    if (High) return ((Flush?8u:4u)<<20) | (High<<16);
    uint32 Tie=0, Category=0;
    int32 Shift=16;
    for (int32 N=4; N>=1; --N)
        for (int32 R=14; R>=2; --R)
            if (Count[R]==N)
            {
                if (N==4) Category=7;
                if (N==3) Category=3;
                if (N==2) Category=Category==3?6:Category+1;
                Tie|=uint32(R)<<Shift;
                Shift-=4;
            }
    return ((Flush?5u:Category)<<20)|Tie;
}
FString OrionCard(int32 Id)
{
    static const TCHAR* Ranks[]={TEXT("2"),TEXT("3"),TEXT("4"),TEXT("5"),TEXT("6"),TEXT("7"),TEXT("8"),TEXT("9"),TEXT("10"),TEXT("J"),TEXT("Q"),TEXT("K"),TEXT("A")};
    static const TCHAR* Suits[]={TEXT("clubs"),TEXT("diamonds"),TEXT("hearts"),TEXT("spades")};
    return FString::Printf(TEXT("%s %s"),Ranks[Id%13],Suits[Id/13]);
}
}

uint32 AOrionRingPoker::HandValue(const TArray<int32>& Cards)
{
    if (Cards.Num()<5 || Cards.Num()>7) return 0;
    uint32 Best=0;
    for (uint32 Mask=31; Mask<(1u<<Cards.Num()); ++Mask)
    {
        if (FMath::CountBits(Mask)!=5) continue;
        int32 Five[5], N=0;
        for (int32 I=0; I<Cards.Num(); ++I)
            if (Mask&(1u<<I)) Five[N++]=Cards[I];
        Best=FMath::Max(Best,OrionFive(Five));
    }
    return Best;
}

void AOrionRingPoker::Fund(int32 Amount)
{
    Stack=Amount;
    Pot=0;
    Deal();
}

void AOrionRingPoker::Deal()
{
    if (Pot) return;
    if (Stack<5) { Result=TEXT("Insufficient credits for ante."); return; }
    Stack-=5;
    Pot=10;
    Board=0;
    Result.Reset();
    Deck.Reset(52);
    for (int32 I=0; I<52; ++I) Deck.Add(I);
    for (int32 I=51; I>0; --I) Deck.Swap(I,FMath::RandRange(0,I));
    RefreshCards();
}

void AOrionRingPoker::Advance(bool bBet)
{
    ON_SCOPE_EXIT { RefreshCards(); };
    if (!Pot) return;
    if (bBet)
    {
        if (Stack<10) return;
        Stack-=10;
        Pot+=10;
        TArray<int32> Visible={Deck[2],Deck[3]};
        Visible.Append(Deck.GetData()+4,Board);
        const bool Weak=Board ? HandValue(Visible)<(1u<<20) :
            Deck[2]%13!=Deck[3]%13 && FMath::Max(Deck[2]%13,Deck[3]%13)<8;
        if (Weak && FMath::RandRange(0,3)==0)
        {
            Stack+=Pot;
            Pot=0;
            Result=TEXT("Crew folded. You win.");
            return;
        }
        Pot+=10;
    }
    if (Board<5)
    {
        Board=Board==0?3:Board+1;
        return;
    }
    TArray<int32> Mine={Deck[0],Deck[1]}, Crew={Deck[2],Deck[3]};
    Mine.Append(Deck.GetData()+4,5);
    Crew.Append(Deck.GetData()+4,5);
    const uint32 A=HandValue(Mine), B=HandValue(Crew);
    Stack+=A>B?Pot:A==B?Pot/2:0;
    Result=FString::Printf(TEXT("Crew   %s    %s\n%s"),*OrionCard(Deck[2]),*OrionCard(Deck[3]),
        A>B?TEXT("You win"):A==B?TEXT("Split pot"):TEXT("Crew wins"));
    Pot=0;
}

void AOrionRingPoker::RefreshCards()
{
    if (!CardRow || Deck.Num()<9) return;
    CardRow->ClearChildren();
    const int32 Suit[]={2,3,1,0};
    for (int32 I:{0,1,4,5,6,7,8})
    {
        const int32 Card=Deck[I];
        const int32 Id=I>=4+Board ? INDEX_NONE : 13*Suit[Card/13]+(Card%13+1)%13;
        CardRow->AddSlot().AutoWidth().Padding(I==4?30.f:3.f,0,3,0)[MakeMWRCard(Id,90)];
    }
}

FText AOrionRingPoker::Summary() const
{
    return FText::FromString(FString::Printf(TEXT("Heads-up poker     /     Ante 5     /     Stack %d     /     Pot %d\n%s\nYour hand                          Shared cards"),Stack,Pot,*Result));
}

TSharedPtr<SWidget> AOrionRingPoker::Panel(APlayerController&)
{
    CardRow=SNew(SHorizontalBox);
    Deal();
    return SNew(SBorder).HAlign(HAlign_Center).VAlign(VAlign_Center)
      .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.02f,.065f,.115f,.98f))
      [SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight().Padding(25)
        [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",19)).Text_UObject(this,&AOrionRingPoker::Summary)]
        +SVerticalBox::Slot().AutoHeight().Padding(20)[CardRow.ToSharedRef()]
        +SVerticalBox::Slot().AutoHeight().Padding(20)
        [SNew(SHorizontalBox)
          +SHorizontalBox::Slot().Padding(6)[SNew(SButton).Text(INVTEXT("Check")).IsEnabled_Lambda([this]{return Pot>0;}).OnClicked_Lambda([this]{Advance(false);return FReply::Handled();})]
          +SHorizontalBox::Slot().Padding(6)[SNew(SButton).Text(INVTEXT("Bet 10")).IsEnabled_Lambda([this]{return Pot>0 && Stack>=10;}).OnClicked_Lambda([this]{Advance(true);return FReply::Handled();})]
          +SHorizontalBox::Slot().Padding(6)[SNew(SButton).Text(INVTEXT("Fold")).IsEnabled_Lambda([this]{return Pot>0;}).OnClicked_Lambda([this]{Pot=0;Result=TEXT("You folded.");return FReply::Handled();})]
          +SHorizontalBox::Slot().Padding(6)[SNew(SButton).Text(INVTEXT("Next hand")).IsEnabled_Lambda([this]{return Pot==0;}).OnClicked_Lambda([this]{Deal();return FReply::Handled();})]
        ]];
}
