#pragma once
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "MissionUIStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "Ship.h"
#include "Hangar.h"
#include "FlightOpsPreparation.h"
#include "FlightOpsDlg.h"
#include "OrionBerthMap.h"
#include "Widgets/Input/SComboBox.h"
#include "SimElement.h"
#include "GameStructs.h"
#include "RadioMessage.h"
#include "RadioTraffic.h"
#include "Brushes/SlateRoundedBoxBrush.h"

// FltDlg.frm layout, backed by live hangar slots. No retained simulation pointers.
class SFlightOpsPopup : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SFlightOpsPopup) {}
        SLATE_ARGUMENT(TFunction<Ship*()>, ResolveCarrier)
        SLATE_ARGUMENT(TFunction<bool()>, CanOperate)
        SLATE_ARGUMENT(TSharedPtr<SWidget>, RecoveryPanel)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args) {
        Resolve=Args._ResolveCarrier; Operate=Args._CanOperate;
        RecoveryPanel = Args._RecoveryPanel;
        ChildSlot.Padding(FMargin(0, 16, 0, 0))
        [
            SAssignNew(Root, SVerticalBox)
        ];
        Rebuild();
    }
    virtual void Tick(const FGeometry& G,double T,float D) override {
        SCompoundWidget::Tick(G,T,D);
        if(T>=NextRefresh){NextRefresh=T+0.5;Refresh();}
    }
    bool CanIssueOrders()const{return Operate && Operate();}
    void ChooseMission(int32 Type){if(!CanIssueOrders())return;MissionType=FMath::Clamp(Type,0,5);ObjectiveName.Empty();RefreshChoices();}
    void ChooseFilter(int32 Index){Filter=Index;SelectedSquad=SelectedSlot=-1;SelectedSlots.Empty();Signature.Empty();Refresh();}
    void PreparePackage(){Prepare(true);}
    void PrepareAlert(){Prepare(false);}
    void LaunchSelected(){Execute(0);}
    void StandDownSelected(){Execute(1);}
    void RecallSelected(){Execute(2);}
private:
    static const FButtonStyle& ControlStyle()
    {
        static const FButtonStyle Style = FButtonStyle()
            .SetNormal(FSlateRoundedBoxBrush(FLinearColor(.07f, .13f, .19f), 4.f))
            .SetHovered(FSlateRoundedBoxBrush(FLinearColor(.11f, .24f, .34f), 4.f))
            .SetPressed(FSlateRoundedBoxBrush(FLinearColor(.14f, .32f, .45f), 4.f))
            .SetDisabled(FSlateRoundedBoxBrush(FLinearColor(.045f, .065f, .085f), 4.f));
        return Style;
    }
    TFunction<Ship*()> Resolve;
    TFunction<bool()> Operate;
    TSharedPtr<SVerticalBox> Root,Rows;
    Ship* LastCarrier=nullptr; // identity comparison only
    int32 LastSquadrons=-1,Filter=-1,SelectedSquad=-1,SelectedSlot=-1;
    TArray<int32> SelectedSlots;
    int32 MissionType=0,PatrolPattern=0;
    FString ObjectiveName,LoadName,StatusMessage;
    TArray<TSharedPtr<FString>> ObjectiveOptions,LoadOptions;
    TSharedPtr<SComboBox<TSharedPtr<FString>>> ObjectiveCombo,LoadCombo;
    double NextRefresh=0;
    FString Signature;
    enum class EView { FlightDeck, Recovery, Squadrons, BerthMap };
    EView View = EView::FlightDeck;
    TSharedPtr<SWidget> RecoveryPanel;
    Ship* Carrier()const{return Resolve?Resolve():nullptr;}
    Hangar* Bay()const{auto* C=Carrier();return C?C->GetHangar():nullptr;}
    const HangarSlot* Selected()const{auto* H=Bay();return H && SelectedSquad>=0 && SelectedSquad<H->NumSquadrons() && SelectedSlot>=0 && SelectedSlot<H->SquadronSize(SelectedSquad)?H->GetSlot(SelectedSquad,SelectedSlot):nullptr;}
    TSharedRef<SWidget> Label(const FString& S,bool Button=false) {
        return SNew(STextBlock).Text(FText::FromString(S.ToUpper()))
            .ColorAndOpacity(Button?FLinearColor::White:FLinearColor(0.52f,0.79f,0.93f))
            .Font(FCoreStyle::GetDefaultFontStyle("Regular",12)).AutoWrapText(true);
    }
    TSharedRef<SWidget> SlotColumns(const FString& Squadron, const FString& Craft,
        const FString& Status, const FString& Time, bool bHeader = false)
    {
        auto Columns = SNew(SHorizontalBox);
        const FString* Values[] = { &Squadron, &Craft, &Status, &Time };
        const float Widths[] = { 3.f, 2.f, 4.f, 2.f };
        for (int32 Column = 0; Column < UE_ARRAY_COUNT(Values); ++Column)
        {
            Columns->AddSlot().FillWidth(Widths[Column]).Padding(8, 3)
            [
                SNew(STextBlock).Text(FText::FromString(Values[Column]->ToUpper()))
                .Font(FCoreStyle::GetDefaultFontStyle(bHeader ? "Bold" : "Regular", bHeader ? 11 : 12))
                .ColorAndOpacity(bHeader ? FLinearColor(.52f, .79f, .93f) : FLinearColor::White)
                .Justification(Column == 3 ? ETextJustify::Right : ETextJustify::Left)
                .Clipping(EWidgetClipping::ClipToBounds).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
            ];
        }
        return Columns;
    }
    static bool CanCommandSlot(const Hangar& Bay, const HangarSlot* Slot, int32 Command)
    {
        if (!Slot)
            return false;

        const int State = Bay.GetState(Slot);
        switch (Command)
        {
        case 0: return State == Hangar::ALERT;
        case 1: return State > Hangar::STORAGE && State < Hangar::LAUNCH;
        case 2: return State == Hangar::ACTIVE && Bay.GetShip(Slot) != nullptr;
        default: return false;
        }
    }

    bool Allowed(int32 Command)const {
        if(!CanIssueOrders())return false;
        auto* H=Bay();if(!H || SelectedSquad<0 || SelectedSquad>=H->NumSquadrons())return false;
        for(int Index:SelectedSlots) {
            if(Index<0 || Index>=H->SquadronSize(SelectedSquad))continue;
            if (CanCommandSlot(*H, H->GetSlot(SelectedSquad, Index), Command))
                return true;
        }
        return false;
    }
    int32 RecallCarrierFighters(bool bTransmit) const
    {
        Ship* Home = Carrier();
        const Hangar* HangarBay = Home ? Home->GetHangar() : nullptr;
        if (!HangarBay || !CanIssueOrders())
            return 0;

        TArray<Ship*> Recipients;
        for (int32 Squadron = 0; Squadron < HangarBay->NumSquadrons(); ++Squadron)
        {
            for (int32 Index = 0; Index < HangarBay->SquadronSize(Squadron); ++Index)
            {
                const HangarSlot* Slot = HangarBay->GetSlot(Squadron, Index);
                if (!CanCommandSlot(*HangarBay, Slot, 2))
                    continue;
                if (!bTransmit)
                    return 1;
                Recipients.AddUnique(HangarBay->GetShip(Slot));
            }
        }

        for (Ship* Craft : Recipients)
        {
            auto* Order = new RadioMessage(Craft, Home, RadioMessageAction::DOCK_WITH);
            Order->AddTarget(Home);
            RadioTraffic::Transmit(Order);
        }
        return Recipients.Num();
    }
    bool CanPrepare(bool Package)const {
        if(!CanIssueOrders())return false;
        auto* H=Bay();if(!H || SelectedSquad<0 || SelectedSquad>=H->NumSquadrons() || SelectedSlots.IsEmpty())return false;
        for(int Index:SelectedSlots)if(Index<0 || Index>=H->SquadronSize(SelectedSquad) || H->GetState(H->GetSlot(SelectedSquad,Index))!=Hangar::STORAGE)return false;
        return !Package || MissionType==0 || MissionType==5 || !ObjectiveName.IsEmpty();
    }
    void SelectSlot(int32 Squadron,int32 Index) {
        if(SelectedSquad!=Squadron){SelectedSlots.Empty();LoadName.Empty();}
        SelectedSquad=Squadron;SelectedSlot=Index;
        if(SelectedSlots.Contains(Index))SelectedSlots.Remove(Index);
        else if(SelectedSlots.Num()<4)SelectedSlots.Add(Index);
        else StatusMessage=TEXT("Maximum four fighters per element.");
        Signature.Empty();Refresh();
    }
    FReply Execute(int32 Command) {
        if(!Allowed(Command))return FReply::Handled();
        auto* H=Bay();int Changed=0;
        for(int Index:SelectedSlots) {
            if(Index<0 || Index>=H->SquadronSize(SelectedSquad))continue;
            auto* Slot=H->GetSlot(SelectedSquad,Index);
            if (!CanCommandSlot(*H, Slot, Command))
                continue;
            if(Command==0){if(H->Launch(SelectedSquad,Index))++Changed;}
            else if(Command==1){if(H->StandDown(SelectedSquad,Index))++Changed;}
            else if(auto* Craft=H->GetShip(Slot)){
                RadioTraffic::Transmit(new RadioMessage(Craft,Carrier(),RadioMessageAction::RTB));++Changed;
            }
        }
        StatusMessage = Command == 2
            ? FString::Printf(TEXT("Recall transmitted to %d of %d selected fighters."), Changed, SelectedSlots.Num())
            : FString::Printf(TEXT("Command accepted for %d of %d selected fighters."), Changed, SelectedSlots.Num());
        Signature.Empty();Refresh();return FReply::Handled();
    }
    FReply Prepare(bool Package) {
        if(CanPrepare(Package) && FFlightOpsPreparation::Prepare(Carrier(),SelectedSquad,SelectedSlots,MissionType,
            ObjectiveName,LoadName,Package,PatrolPattern,StatusMessage))SelectedSlots.Empty();
        Signature.Empty();Refresh();return FReply::Handled();
    }
    void RefreshChoices() {
        auto Update=[](const TArray<FString>& Names,TArray<TSharedPtr<FString>>& Options,FString& Choice,
            TSharedPtr<SComboBox<TSharedPtr<FString>>> Combo) {
            bool Changed=Names.Num()!=Options.Num();
            if(!Changed)for(int I=0;I<Names.Num();++I)if(Names[I]!=*Options[I]){Changed=true;break;}
            if(Changed){Options.Empty();for(const auto& Name:Names)Options.Add(MakeShared<FString>(Name));if(Combo)Combo->RefreshOptions();}
            if(!Names.Contains(Choice))Choice=Names.IsEmpty()?FString():Names[0];
        };
        Update(FFlightOpsPreparation::Objectives(Carrier(),MissionType),ObjectiveOptions,ObjectiveName,ObjectiveCombo);
        Update(FFlightOpsPreparation::Loadouts(Carrier(),SelectedSquad),LoadOptions,LoadName,LoadCombo);
    }
    TSharedRef<SWidget> BuildSquadronPages(bool bOrion)
    {
        FString WingCommander = TEXT("Unassigned");
        TMap<FString, FString> Commanders;
        if (bOrion)
        {
            FString Json;
            TSharedPtr<FJsonObject> Roster;
            const TArray<TSharedPtr<FJsonValue>>* Officers = nullptr;
            if (FFileHelper::LoadFileToString(Json, *(FPaths::ProjectContentDir() / TEXT("GameData/Ships/OrionCommandRoster.json")))
                && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Roster)
                && Roster && Roster->TryGetArrayField(TEXT("officers"), Officers))
                for (const auto& Record : *Officers)
                {
                    const auto Person = Record->AsObject();
                    if (!Person) continue;
                    FString Billet, Name, Squad;
                    Person->TryGetStringField(TEXT("billet"), Billet);
                    Person->TryGetStringField(TEXT("name"), Name);
                    if (Name.IsEmpty()) continue;
                    if (Billet.Equals(TEXT("Air wing commander"), ESearchCase::IgnoreCase)) WingCommander = Name;
                    if (Billet.Equals(TEXT("Squadron commander"), ESearchCase::IgnoreCase)
                        && Person->TryGetStringField(TEXT("squadron"), Squad) && !Squad.IsEmpty())
                        Commanders.Add(Squad.ToLower(), Name);
                }
        }
        const auto Chart = SNew(SVerticalBox);
        Chart->AddSlot().AutoHeight().Padding(8)[Label(TEXT("Wing Commander  /  ") + WingCommander)];
        const auto Pages = SNew(SWidgetSwitcher);
        Pages->AddSlot()[SNew(SScrollBox) + SScrollBox::Slot()[Chart]];
        Hangar* HangarDeck = Bay();
        for (int32 Index = 0; HangarDeck && Index < HangarDeck->NumSquadrons(); ++Index)
        {
            const FString Squadron = UTF8_TO_TCHAR(HangarDeck->SquadronName(Index).data());
            const FString* Named = Commanders.Find(Squadron.ToLower());
            const FString Commander = Named ? *Named : TEXT("Unassigned");
            Chart->AddSlot().AutoHeight().Padding(28, 4)
                [SNew(SButton).ButtonStyle(&ControlStyle())
                    .OnClicked_Lambda([Weak = TWeakPtr<SWidgetSwitcher>(Pages), Index]
                    { if (const auto Switcher = Weak.Pin()) Switcher->SetActiveWidgetIndex(Index + 1); return FReply::Handled(); })
                    [Label(FString::Printf(TEXT("Squadron Commander  /  %s\n%s"), *Commander, *Squadron), true)]];
            Pages->AddSlot()
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(8)
                    [SNew(SButton).ButtonStyle(&ControlStyle())
                        .OnClicked_Lambda([Weak = TWeakPtr<SWidgetSwitcher>(Pages)]
                        { if (const auto Switcher = Weak.Pin()) Switcher->SetActiveWidgetIndex(0); return FReply::Handled(); })
                        [Label(TEXT("Command Chart"), true)]]
                + SVerticalBox::Slot().AutoHeight().Padding(8)[Label(Squadron + TEXT("  /  Squadron Commander  /  ") + Commander)]
                + SVerticalBox::Slot().AutoHeight().Padding(8)
                    [SNew(STextBlock).Text_Lambda([this, Index]
                    {
                        const auto* Current = Bay();
                        if (!Current || Index >= Current->NumSquadrons()) return FText::GetEmpty();
                        int32 Airborne = 0, Returning = 0;
                        for (int32 SlotIndex = 0; SlotIndex < Current->SquadronSize(Index); ++SlotIndex)
                        {
                            const auto* Slot = Current->GetSlot(Index, SlotIndex);
                            if (!Slot) continue;
                            const int State = Current->GetState(Slot);
                            Airborne += State == Hangar::ACTIVE;
                            Returning += State == Hangar::APPROACH || State == Hangar::RECOVERY;
                        }
                        return FText::Format(INVTEXT("Assigned {0}  |  Stored {1}  |  Maintenance {2}  |  Lost {3}  |  Flying {4}  |  Returning {5}"),
                            FText::AsNumber(Current->SquadronSize(Index)), FText::AsNumber(Current->NumShipsReady(Index)),
                            FText::AsNumber(Current->NumShipsMaint(Index)), FText::AsNumber(Current->NumShipsDead(Index)), FText::AsNumber(Airborne), FText::AsNumber(Returning));
                    })]
            ];
        }
        if (!HangarDeck || HangarDeck->NumSquadrons() == 0)
            Chart->AddSlot().AutoHeight().Padding(8)[Label(TEXT("No assigned squadrons"))];
        return Pages;
    }

    void Rebuild() {
        Root->ClearChildren();Rows.Reset();Signature.Empty();
        LastCarrier=Carrier();auto* H=Bay();LastSquadrons=H?H->NumSquadrons():0;
        SelectedSquad=SelectedSlot=-1;SelectedSlots.Empty();
        auto Views = SNew(SHorizontalBox);
        const bool bOrion = IsOrionBerthMapCarrier(LastCarrier);
        if (!bOrion && View == EView::BerthMap)
            View = EView::FlightDeck;
        const EView ViewsToShow[] = {EView::FlightDeck, EView::Recovery, EView::Squadrons, EView::BerthMap};
        const TCHAR* Titles[] = {TEXT("Flight Deck"), TEXT("Carrier Recovery"), TEXT("Squadrons"), TEXT("Berth Map")};
        for (int32 Index = 0; Index < (bOrion ? 4 : 3); ++Index)
        {
            const EView Tab = ViewsToShow[Index];
            Views->AddSlot().AutoWidth().Padding(0, 0, 8, 0)
            [
                SNew(SButton).ButtonStyle(&ControlStyle()).IsEnabled(View != Tab)
                .OnClicked_Lambda([this, Tab]()
                {
                    View = Tab;
                    Rebuild();
                    return FReply::Handled();
                })
                [Label(Titles[Index], true)]
            ];
        }
        Root->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[Views];
        if (View == EView::Squadrons)
        {
            Root->AddSlot().FillHeight(1)[BuildSquadronPages(bOrion)];
            return;
        }
        if (View == EView::BerthMap)
        {
            Root->AddSlot().FillHeight(1)[MakeOrionBerthMap(Resolve)];
            return;
        }
        if (View == EView::Recovery)
        {
            Root->AddSlot().FillHeight(1)
                [RecoveryPanel.IsValid() ? RecoveryPanel.ToSharedRef() : SNullWidget::NullWidget];
            return;
        }
        if(!H){Root->AddSlot().AutoHeight()[Label(TEXT("No carrier hangar available for this ship."))];return;}
        Root->AddSlot().AutoHeight().Padding(0,0,0,10)
        [
            SNew(STextBlock)
            .Text_Lambda([this]()
            {
                Ship* CurrentCarrier = Carrier();
                const HangarSlot* Slot = Selected();
                if (!CurrentCarrier || !Slot)
                    return INVTEXT("Select an aircraft to see its location");
                if (const Ship* Craft = CurrentCarrier->GetHangar()->GetShip(Slot))
                    return FText::Format(INVTEXT("{0}  /  {1}"),
                        FText::FromString(UTF8_TO_TCHAR(Craft->GetName())),
                        FText::FromString(DescribeFlightOpsLocation(*CurrentCarrier, *Craft)));
                return INVTEXT("Hangar inventory / no live berth assigned");
            })
            .ColorAndOpacity(FLinearColor(.52f, .79f, .93f))
            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
            .AutoWrapText(true)
        ];
        TSharedPtr<SHorizontalBox> Filters;
        Root->AddSlot().AutoHeight().Padding(0,0,0,12)[SAssignNew(Filters,SHorizontalBox)];
        for(int32 I=-1;I<H->NumSquadrons()+2;++I){
            const FString Caption=I<0?TEXT("ALL"):I==H->NumSquadrons()?TEXT("PENDING"):I==H->NumSquadrons()+1?TEXT("ACTIVE"):FString(UTF8_TO_TCHAR(H->SquadronName(I).data()));
            Filters->AddSlot().FillWidth(1).Padding(2)[SNew(SButton).ButtonStyle(&ControlStyle()).OnClicked_Lambda([this,I](){Filter=I;SelectedSquad=SelectedSlot=-1;SelectedSlots.Empty();Signature.Empty();Refresh();return FReply::Handled();})[Label(Caption,true)]];
        }
        Root->AddSlot().AutoHeight().Padding(0,0,12,4)
            [SlotColumns(TEXT("SQUADRON / SLOT"), TEXT("CRAFT"), TEXT("STATUS"), TEXT("TIME REMAINING"), true)];
        Root->AddSlot().FillHeight(1)
            [SNew(SScrollBox).ScrollBarThickness(FVector2D(12, 12)).Clipping(EWidgetClipping::ClipToBounds)
                +SScrollBox::Slot()[SAssignNew(Rows,SVerticalBox)]];
        TSharedPtr<SHorizontalBox> Actions;
        Root->AddSlot().AutoHeight().Padding(0,12)[SAssignNew(Actions,SHorizontalBox)];
        const TCHAR* Names[]={TEXT("LAUNCH"),TEXT("STAND DOWN"),TEXT("RECALL SELECTED")};
        for(int32 I=0;I<3;++I)Actions->AddSlot().FillWidth(1).Padding(4)
            [SNew(SButton).ButtonStyle(&ControlStyle()).IsEnabled_Lambda([this,I](){return Allowed(I);}).OnClicked_Lambda([this,I](){return Execute(I);})[Label(Names[I],true)]];
        Actions->AddSlot().FillWidth(1).Padding(4)
        [
            SNew(SButton).ButtonStyle(&ControlStyle())
            .ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Recall active fighters from every squadron aboard this carrier.")))
            .IsEnabled_Lambda([this]() { return RecallCarrierFighters(false) > 0; })
            .OnClicked_Lambda([this]()
            {
                const int32 Count = RecallCarrierFighters(true);
                StatusMessage = FString::Printf(TEXT("Carrier recall transmitted to %d active fighters."), Count);
                return FReply::Handled();
            })
            [Label(TEXT("RECALL ALL"), true)]
        ];
        Root->AddSlot().AutoHeight().Padding(0,8)[Label(TEXT("MISSION PLANNING"))];
        TSharedPtr<SHorizontalBox> Missions;
        Root->AddSlot().AutoHeight()[SAssignNew(Missions,SHorizontalBox)];
        const TCHAR* MissionNames[]={TEXT("PATROL"),TEXT("INTERCEPT"),TEXT("ASSAULT"),TEXT("STRIKE"),TEXT("ESCORT"),TEXT("SCOUT")};
        for(int I=0;I<6;++I)Missions->AddSlot().FillWidth(1).Padding(2)
            [SNew(SButton).ButtonStyle(&ControlStyle()).IsEnabled_Lambda([this](){return CanIssueOrders();}).ButtonColorAndOpacity_Lambda([this,I](){return MissionType==I?FLinearColor(0.3f,0.7f,1):FLinearColor::White;})
                .OnClicked_Lambda([this,I](){if(!CanIssueOrders())return FReply::Handled();MissionType=I;ObjectiveName.Empty();RefreshChoices();return FReply::Handled();})[Label(MissionNames[I],true)]];
        Root->AddSlot().AutoHeight().Padding(0,8)
            [SNew(SHorizontalBox)
                +SHorizontalBox::Slot().FillWidth(1).Padding(2)
                [SAssignNew(ObjectiveCombo,SComboBox<TSharedPtr<FString>>).IsEnabled_Lambda([this](){return CanIssueOrders();}).OptionsSource(&ObjectiveOptions)
                    .OnGenerateWidget_Lambda([this](TSharedPtr<FString> Item){return Label(Item?*Item:FString());})
                    .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item,ESelectInfo::Type){if(Item && CanIssueOrders())ObjectiveName=*Item;})
                    [SNew(STextBlock).ColorAndOpacity(FLinearColor::White).Clipping(EWidgetClipping::ClipToBounds)
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this](){return FText::FromString(ObjectiveName.IsEmpty()?
                        (MissionType==0 || MissionType==5?TEXT("OBJECTIVE: PATROL ROUTE"):TEXT("NO ELIGIBLE OBJECTIVES")):TEXT("OBJECTIVE: ")+ObjectiveName);})]]
                +SHorizontalBox::Slot().FillWidth(1).Padding(2)
                [SAssignNew(LoadCombo,SComboBox<TSharedPtr<FString>>).IsEnabled_Lambda([this](){return CanIssueOrders();}).OptionsSource(&LoadOptions)
                    .OnGenerateWidget_Lambda([this](TSharedPtr<FString> Item){return Label(Item?*Item:FString());})
                    .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item,ESelectInfo::Type){if(Item && CanIssueOrders())LoadName=*Item;})
                    [SNew(STextBlock).ColorAndOpacity(FLinearColor::White).Clipping(EWidgetClipping::ClipToBounds)
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this](){return FText::FromString(LoadName.IsEmpty()?TEXT("LOADOUT: STORED"):TEXT("LOADOUT: ")+LoadName);})]]];
        Root->AddSlot().AutoHeight()[SNew(SHorizontalBox)
            +SHorizontalBox::Slot().Padding(4)[SNew(SButton).ButtonStyle(&ControlStyle()).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Apply the selected loadout and launch up to four fighters from one squadron."))).IsEnabled_Lambda([this](){return CanPrepare(true);}).OnClicked_Lambda([this](){return Prepare(true);})[Label(TEXT("PACKAGE"),true)]]
            +SHorizontalBox::Slot().Padding(4)[SNew(SButton).ButtonStyle(&ControlStyle()).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Ready up to four fighters from one squadron with their stored loadouts."))).IsEnabled_Lambda([this](){return CanPrepare(false);}).OnClicked_Lambda([this](){return Prepare(false);})[Label(TEXT("ALERT"),true)]]];
        Root->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FLinearColor(0.25f,0.7f,1))
            .Text_Lambda([this](){return CanIssueOrders()?FText::FromString(StatusMessage):INVTEXT("READ ONLY — PILOT THIS CARRIER TO ISSUE FLIGHT ORDERS.");})];
        Refresh();
    }
    void Refresh() {
        auto* H=Bay();
        if(Carrier()!=LastCarrier || (H?H->NumSquadrons():0)!=LastSquadrons){Filter=-1;Rebuild();return;}
        if (View != EView::FlightDeck)
            return;
        if(!H || !Rows)return;
        RefreshChoices();
        FString State=FString::Printf(TEXT("%d:%d:%d"),Filter,SelectedSquad,SelectedSlot);
        for(int32 Q=0;Q<H->NumSquadrons();++Q)for(int32 I=0;I<H->SquadronSize(Q);++I){auto* Slot=H->GetSlot(Q,I);if(Slot)State+=FString::Printf(TEXT(";%d:%d:%d:%d:%p"),Q,I,H->GetState(Slot),FMath::CeilToInt(H->TimeRemaining(Slot)),static_cast<void*>(H->GetShip(Slot)));}
        if(State==Signature)return;Signature=State;Rows->ClearChildren();
        for(int32 Q=0;Q<H->NumSquadrons();++Q)for(int32 I=0;I<H->SquadronSize(Q);++I){
            auto* Slot=H->GetSlot(Q,I);if(!Slot)continue;const int Status=H->GetState(Slot);
            if(Filter>=0 && Filter<H->NumSquadrons() && Filter!=Q)continue;
            if(Filter==H->NumSquadrons() && !(Status>Hangar::STORAGE && Status<Hangar::ACTIVE))continue;
            if(Filter==H->NumSquadrons()+1 && Status<Hangar::ACTIVE)continue;
            auto* Craft=H->GetShip(Slot);
            const bool bSelected = SelectedSquad == Q && SelectedSlots.Contains(I);
            const FString Squadron = FString::Printf(TEXT("%s%s / %d"), bSelected ? TEXT("> ") : TEXT(""),
                UTF8_TO_TCHAR(H->SquadronName(Q).data()), I + 1);
            const FString CraftName = Craft ? UTF8_TO_TCHAR(Craft->GetName()) : TEXT("—");
            const FString StatusName = Status == Hangar::MAINT ? TEXT("Turnaround")
                : FString(UTF8_TO_TCHAR(H->StatusName(Slot).data()));
            const int32 Seconds = FMath::Max(0, FMath::CeilToInt(H->TimeRemaining(Slot)));
            const FString Time = Seconds > 0 ? FString::Printf(TEXT("%d:%02d"), Seconds / 60, Seconds % 60) : TEXT("—");
            Rows->AddSlot().AutoHeight().Padding(0, 2)
            [
                SNew(SButton).ButtonStyle(&ControlStyle()).ContentPadding(0).HAlign(HAlign_Fill)
                .OnClicked_Lambda([this,Q,I](){SelectSlot(Q,I);return FReply::Handled();})
                [SlotColumns(Squadron, CraftName, StatusName, Time)]
            ];
        }
    }
};
