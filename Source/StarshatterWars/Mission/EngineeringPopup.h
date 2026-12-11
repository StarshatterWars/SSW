#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "InMissionButtonStyle.h"
#include "MissionUIStyle.h"
#include "InputCoreTypes.h"
#include "Ship.h"
#include "Power.h"
#include "ShipRefueling.h"
#include "SimSystem.h"
#include "SimComponent.h"
#include "CombatPowerTriangle.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SLeafWidget.h"

class SCombatAllocationTrack : public SLeafWidget
{
public:
    static constexpr float ThumbWidth = 20.f;
    SLATE_BEGIN_ARGS(SCombatAllocationTrack) : _WeaponsFraction(.5f) {}
        SLATE_ATTRIBUTE(float, WeaponsFraction)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args) { WeaponsFraction = Args._WeaponsFraction; }
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(0, 31); }
    int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
        FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle&, bool) const override
    {
        const FVector2D Size = Geometry.GetLocalSize();
        const float Inset = ThumbWidth * .5f;
        const float Width = FMath::Max(0.f, float(Size.X) - ThumbWidth);
        const float CenterY = float(Size.Y) * .5f;
        const float Split = Width * (1.f - FMath::Clamp(WeaponsFraction.Get(), 0.f, 1.f));
        const auto* Brush = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
        auto Draw = [&](float X, float Y, float W, float H, FLinearColor Color)
        {
            FSlateDrawElement::MakeBox(Elements, Layer,
                Geometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))),
                Brush, ESlateDrawEffect::None, Color);
        };
        Draw(Inset, CenterY - 5, Split, 10, FLinearColor(.10f, .66f, .33f));
        Draw(Inset + Split, CenterY - 5, Width - Split, 10, FLinearColor(.78f, .19f, .22f));
        for (int32 Quarter = 0; Quarter <= 4; ++Quarter)
            Draw(Inset + Width * Quarter / 4.f - .5f, CenterY + 8, 1, Quarter == 2 ? 6 : 4,
                FLinearColor(.65f, .77f, .84f));
        return Layer;
    }

private:
    TAttribute<float> WeaponsFraction;
};

// Self-contained panel body following EngDlg.frm; the host owns registration,
// visibility and input. ResolveShip/OnClose also support a future registered host.
// Live adapter for legacy EngDlg. Resolve ship on every action; never retain
// a simulation object across mission teardown. The owning dialog manages input.
class SEngineeringPopup : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SEngineeringPopup) : _Embedded(false) {}
        SLATE_ARGUMENT(bool, Embedded)
        SLATE_ARGUMENT(TFunction<Ship*()>, ResolveShip)
        SLATE_EVENT(FSimpleDelegate, OnClose)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Embedded=Args._Embedded;
        ResolveShip = Args._ResolveShip;
        if (Ship* Player = GetShip()) Player->SetCombatAllocation(Player->GetCombatAllocation());
        Close = Args._OnClose;
        if (Embedded)
        {
            // The Blueprint owns the 1024x1024 frame. Fill its RuntimeHost;
            // do not letterbox a second, landscape-sized panel inside it.
            ChildSlot
            [SNew(SBorder)
                .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                .BorderBackgroundColor(FLinearColor::Transparent).Padding(FMargin(0, 16, 0, 0))
                .HAlign(HAlign_Fill).VAlign(VAlign_Fill)
                [SAssignNew(Root, SVerticalBox)]];
        }
        else
        {
            ChildSlot
            [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                .BorderBackgroundColor(FLinearColor(0,0,0,0.75f)).Padding(24)
                .HAlign(HAlign_Center).VAlign(VAlign_Center)
                [SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
                    [SNew(SBox).WidthOverride(1024).HeightOverride(1024)
                        [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                            .BorderBackgroundColor(FLinearColor(0.015f,0.035f,0.06f,1)).Padding(24)
                            [SAssignNew(Root, SVerticalBox)]]]]];
        }
        Rebuild();
    }
    virtual bool SupportsKeyboardFocus() const override { return true; }
    void MoveRepairPriority(int32 Direction)
    {
        if (!CanMoveRepairPriority(Direction)) return;
        if (Direction < 0) GetShip()->IncreaseRepairPriority(Queue);
        else GetShip()->DecreaseRepairPriority(Queue);
        Queue += Direction;
        Dirty = true;
    }

    virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override
    {
        if (Event.GetKey() == EKeys::Up || Event.GetKey() == EKeys::Down)
        {
            MoveRepairPriority(Event.GetKey() == EKeys::Up ? -1 : 1);
            return FReply::Handled();
        }
        if (Event.GetKey()==EKeys::Escape || Event.GetKey()==EKeys::Delete) {
            Close.ExecuteIfBound(); return FReply::Handled();
        }
        return FReply::Unhandled();
    }
    virtual void Tick(const FGeometry& Geometry, double Time, float Delta) override
    {
        SCompoundWidget::Tick(Geometry,Time,Delta);
        Ship* Current=GetShip();
        if (Current!=LastShip) {
            LastShip=Current; Selected=-1; Component=-1; Queue=-1; Dirty=true;
        }
        FString Signature;
        if (Current) {
            for (int i=0;i<Current->RepairQueue().size();++i)
                Signature+=FString::Printf(TEXT("%p;"),static_cast<void*>(Current->RepairQueue()[i]));
        }
        if (Signature!=QueueSignature) { QueueSignature=Signature; Dirty=true; }
        if (Dirty) Rebuild();
    }
private:
    FInMissionButtonStyle ModernButtons;
    bool Embedded=false;
    TFunction<Ship*()> ResolveShip;
    FSimpleDelegate Close;
    TSharedPtr<SVerticalBox> Root;
    Ship* LastShip=nullptr; // Identity comparison only; never dereferenced.
    int32 Selected=-1, Component=-1, Queue=-1;
    bool Dirty=true;
    FString QueueSignature;
    Ship* GetShip() const { return ResolveShip ? ResolveShip() : nullptr; }
    SimSystem* SystemAt(int32 Index) const {
        Ship* P=GetShip(); return P && Index>=0 && Index<P->GetSystems().size() ? P->GetSystems()[Index] : nullptr;
    }
    int32 SystemIndex(SimSystem* S) const {
        Ship* P=GetShip(); if (!P) return -1;
        for (int i=0;i<P->GetSystems().size();++i) if (P->GetSystems()[i]==S) return i;
        return -1;
    }
    SimSystem* CurrentSystem() const { return GetShip()==LastShip ? SystemAt(Selected) : nullptr; }
    SimComponent* CurrentComponent() const {
        SimSystem* S=CurrentSystem();
        return S && Component>=0 && Component<S->GetComponents().size() ? S->GetComponents()[Component] : nullptr;
    }
    static FString Name(SimSystem* S) { return S ? FString(ANSI_TO_TCHAR(S->GetName())) : TEXT("Select a system"); }
    static FText Text(const FString& S) { return FText::FromString(S); }
    TSharedRef<SWidget> Label(const FString& S, int32 Size=14) {
        return SNew(STextBlock).Text(Text(S)).ColorAndOpacity(FLinearColor(0.25f,0.7f,1))
            .Font(FCoreStyle::GetDefaultFontStyle("Regular",Size)).AutoWrapText(true);
    }
    TSharedRef<SWidget> ButtonLabel(const FString& S, int32 Size=14) { return ModernButtons.Content(S,Size); }
    static FText ButtonText(const FString& S) { return Text(S.ToUpper()); }
    bool CanMoveRepairPriority(int32 Direction)
    {
        Ship* Player = GetShip();
        return Player && Player == LastShip && Queue >= 0 && Queue < Player->RepairQueue().size() &&
            Queue + Direction >= 0 && Queue + Direction < Player->RepairQueue().size();
    }

    TSharedRef<SWidget> Button(const FString& S, TFunction<void()> Action,
        TFunction<bool()> Enabled=[](){return true;}, TSharedPtr<SWidget> Icon = nullptr) {
        return SNew(SButton).ButtonStyle(&ModernButtons.Cyan).ContentPadding(FMargin(8,6)).IsEnabled_Lambda([Enabled](){return Enabled();})
            .ToolTip(MissionUIStyle::MakeToolTip(Text(S))).HAlign(HAlign_Center).VAlign(VAlign_Center)
            .OnClicked_Lambda([Action](){Action();return FReply::Handled();})[Icon ? Icon.ToSharedRef() : ButtonLabel(S)];
    }
    static FString RepairETR(Ship* P, SimSystem* S)
    {
        if (!P || !S || P->RepairSpeed()<=0) return TEXT("--");
        float Remaining=0;
        for (int i=0;i<S->GetComponents().size();++i)
            if (auto* C=S->GetComponents()[i]) Remaining=FMath::Max(Remaining,C->TimeRemaining());
        const int32 Seconds=FMath::Max(0,FMath::CeilToInt(Remaining/P->RepairSpeed()));
        return FString::Printf(TEXT("%d:%02d"),Seconds/60,Seconds%60);
    }
    void Select(int32 Index) { Selected=Index; Component=-1; Dirty=true; }
    void Rebuild()
    {
        Dirty=false; Root->ClearChildren();
        Ship* P=GetShip(); LastShip=P;
        if(!Embedded) Root->AddSlot().AutoHeight().Padding(0,0,0,14)
        [Label(P ? FString::Printf(TEXT("ENGINEERING — %hs"),P->GetName()) : TEXT("ENGINEERING"),22)];
        if (!P) {
            Root->AddSlot()[Label(TEXT("No active player ship."))];
            if (!Embedded) Root->AddSlot().AutoHeight().HAlign(HAlign_Right)[Button(TEXT("Close"),[this](){Close.ExecuteIfBound();})];
            return;
        }
        TSharedPtr<SVerticalBox> SourceColumns;
        if (P->GetShield())
            Root->AddSlot().AutoHeight().HAlign(HAlign_Center)
            [SNew(SCombatPowerTriangle).ResolveShip(ResolveShip)];
        else
        {
            static const FSliderStyle AllocationSliderStyle = []()
            {
                FSliderStyle Style = FCoreStyle::Get().GetWidgetStyle<FSliderStyle>("Slider");
                FSlateRoundedBoxBrush Thumb(FLinearColor(.83f, .94f, 1.f), 3.f);
                Thumb.ImageSize = FVector2f(SCombatAllocationTrack::ThumbWidth, 18.f);
                Style.SetNormalThumbImage(Thumb).SetHoveredThumbImage(Thumb).SetDisabledThumbImage(Thumb);
                return Style;
            }();
            const auto WeaponsFraction = [this]()
            {
                const Ship* Player = GetShip();
                return Player ? float(Player->GetCombatAllocation().Y) : .5f;
            };
            Root->AddSlot().AutoHeight().Padding(0, 14, 0, 20)
            [SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [SNew(STextBlock).Text_Lambda([this]() {
                    const Ship* Player = GetShip();
                    const int32 Engines = Player ? FMath::RoundToInt(Player->GetCombatAllocation().X * 100) : 50;
                    return Text(FString::Printf(TEXT("ENGINES %d%%     WEAPONS %d%%"), Engines, 100 - Engines));
                })]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
                [SNew(SOverlay)
                    + SOverlay::Slot()
                    [SNew(SCombatAllocationTrack).Visibility(EVisibility::HitTestInvisible)
                        .WeaponsFraction_Lambda(WeaponsFraction)]
                    + SOverlay::Slot()
                    [SNew(SSlider).Style(&AllocationSliderStyle).IndentHandle(false)
                        .SliderBarColor(FLinearColor::Transparent)
                        .Value_Lambda([WeaponsFraction]() { return 1.f - WeaponsFraction(); })
                        .OnValueChanged_Lambda([this](float Engines)
                        {
                            if (Ship* Player = GetShip())
                                Player->SetCombatAllocation(FVector(Engines, 1.f - Engines, 0));
                        })]]];
        }
        TSharedPtr<SVerticalBox> Details, Components, Repairs;
        Root->AddSlot().FillHeight(1)
        [SNew(SHorizontalBox)
            // Full-height systems column: long client lists remain scrollable.
            +SHorizontalBox::Slot().FillWidth(1.f).Padding(0,0,16,0)
            [SNew(SScrollBox).Clipping(EWidgetClipping::ClipToBounds)
                +SScrollBox::Slot()[SAssignNew(SourceColumns,SVerticalBox)]]
            +SHorizontalBox::Slot().FillWidth(2.f)
            [SNew(SVerticalBox)
                +SVerticalBox::Slot().FillHeight(0.62f).Padding(0,0,0,16)
                [SNew(SHorizontalBox)
                    +SHorizontalBox::Slot().FillWidth(1.f).Padding(0,0,16,0)
                    [SNew(SScrollBox).Clipping(EWidgetClipping::ClipToBounds)
                        +SScrollBox::Slot()[SAssignNew(Details,SVerticalBox)]]
                    +SHorizontalBox::Slot().FillWidth(1.f)
                    [SNew(SScrollBox).Clipping(EWidgetClipping::ClipToBounds)
                        +SScrollBox::Slot()[SAssignNew(Components,SVerticalBox)]]]
                +SVerticalBox::Slot().FillHeight(0.38f)
                [SNew(SScrollBox).Clipping(EWidgetClipping::ClipToBounds)
                    +SScrollBox::Slot()[SAssignNew(Repairs,SVerticalBox)]]]];
        if (!Embedded) Root->AddSlot().AutoHeight().Padding(0,16,0,0).HAlign(HAlign_Right)
        [SNew(SBox).MinDesiredWidth(112).MinDesiredHeight(36)
            [Button(TEXT("Close"),[this](){Close.ExecuteIfBound();})]];
        SourceColumns->AddSlot().AutoHeight().Padding(0,0,0,12)
            [Label(TEXT("POWER SOURCES / SYSTEMS"),16)];
        for (int i=0;i<FMath::Min(4,P->GetReactors().size());++i) {
            PowerSource* Source=P->GetReactors()[i]; if (!Source) continue;
            const int SourceIndex=SystemIndex(Source);
            TSharedPtr<SVerticalBox> Sources;
            SourceColumns->AddSlot().AutoHeight().Padding(0,0,0,20)
                [SAssignNew(Sources,SVerticalBox)];
            Sources->AddSlot().AutoHeight()[SNew(SProgressBar)
                .Percent_Lambda([this,SourceIndex](){auto* S=SystemAt(SourceIndex);
                    return TOptional<float>(S ? float(FMath::Clamp(S->GetPowerLevel()/100.0,0.0,1.0)) : 0.0f);})];
            Sources->AddSlot().AutoHeight().Padding(0,10,0,3)
                [SNew(SButton).ButtonStyle(&ModernButtons.Cyan).ToolTip(MissionUIStyle::MakeToolTip(Text(Name(Source))))
                    .OnClicked_Lambda([this,SourceIndex](){Select(SourceIndex);return FReply::Handled();})
                    [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Reactor)]];
            Sources->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",14)).ColorAndOpacity(FLinearColor(0.25f,0.7f,1)).Text_Lambda([this,SourceIndex](){
                SimSystem* S=SystemAt(SourceIndex); return Text(S ? FString::Printf(TEXT("Output %.0f%%   Charge %d%%"),S->GetPowerLevel(),S->GetCapacity()>0 ? S->Charge():0):TEXT("Unavailable"));})];
            if (Source == P->GetPrimaryFuelSource())
                Sources->AddSlot().AutoHeight().Padding(0,4)
                    [SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",14))
                        .Text_Lambda([this]()
                        {
                            const auto* Craft = GetShip();
                            return Craft ? ShipRefueling::FuelUse(*Craft) : FText::GetEmpty();
                        })];
            Sources->AddSlot().AutoHeight().Padding(0,6)[Label(TEXT("SYSTEM / POWER"))];
            for (int c=0;c<Source->Clients().size();++c) {
                const int Index=SystemIndex(Source->Clients()[c]); if (Index<0) continue;
                Sources->AddSlot().AutoHeight().Padding(12,2)
                [SNew(SButton).ButtonStyle(&ModernButtons.Cyan).ToolTip(MissionUIStyle::MakeToolTip(Text(Name(Source->Clients()[c]))))
                    .OnClicked_Lambda([this,Index](){Select(Index);return FReply::Handled();})
                    [SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,8,0)
                        [SNew(SShipSystemIcon).Icon(SShipSystemIcon::ForSystem(*Source->Clients()[c]))]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [SNew(STextBlock).Text_Lambda([this,Index](){
                            SimSystem* S=SystemAt(Index);
                            return Text(S ? FString::Printf(TEXT("%.0f%%   %s"),S->GetPowerLevel(),S->IsPowerOn()?TEXT("ON"):TEXT("OFF")):TEXT("Unavailable"));
                        })]]];
            }
        }
        Details->AddSlot().AutoHeight().Padding(0,0,0,12)[Label(Name(CurrentSystem()),16)];
        Details->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",14)).ColorAndOpacity(FLinearColor(0.25f,0.7f,1)).Text_Lambda([this](){SimSystem* S=CurrentSystem();return Text(S ? FString::Printf(TEXT("Availability %.0f%%\nSafety %.0f%%   Stability %.0f%%\nPower %.0f%%"),S->GetAvailability(),S->GetSafety(),S->GetStability(),S->GetPowerLevel()):TEXT(""));})];
        Details->AddSlot().AutoHeight().Padding(0,8)
        [SNew(SHorizontalBox)
         +SHorizontalBox::Slot()[Button(TEXT("Off"),[this](){if(auto* S=CurrentSystem())S->SetPowerOff();},[this](){return CurrentSystem()!=nullptr;}, SNew(SShipSystemIcon).Icon(EShipSystemIcon::PowerOff))]
         +SHorizontalBox::Slot()[Button(TEXT("On"),[this](){if(auto* S=CurrentSystem())S->SetPowerOn();},[this](){return CurrentSystem()!=nullptr;}, SNew(SShipSystemIcon).Icon(EShipSystemIcon::PowerOn))]
         +SHorizontalBox::Slot()[Button(TEXT("Toggle override"),[this](){if(auto* S=CurrentSystem())S->SetOverride(!S->IsOverrideActive());},[this](){return CurrentSystem()!=nullptr;}, SNew(SShipSystemIcon).Icon(EShipSystemIcon::Override))]];
        Details->AddSlot().AutoHeight()[Label(TEXT("POWER ALLOCATION"))];
        Details->AddSlot().AutoHeight().Padding(0,4)
        [SNew(SSlider).Style(&MissionUIStyle::StandaloneSliderStyle()).IndentHandle(false).SliderBarColor(FLinearColor(.14f,.8f,.95f)).IsEnabled_Lambda([this](){return CurrentSystem() && CurrentSystem()->IsPowerOn();})
         .Value_Lambda([this](){return CurrentSystem()?float(FMath::Clamp(CurrentSystem()->GetPowerLevel()/100.0,0.0,1.0)):0.0f;})
         .OnValueChanged_Lambda([this](float V){if(auto* S=CurrentSystem())S->SetPowerLevel(V*100.0);})];
        Details->AddSlot().AutoHeight().Padding(0,8)[Label(TEXT("CAPACITOR CHARGE"))];
        Details->AddSlot().AutoHeight()[SNew(SProgressBar).Percent_Lambda([this](){
            auto* S=CurrentSystem(); return TOptional<float>(S && S->GetCapacity()>0 ?
                FMath::Clamp(float(S->Charge())/100.0f,0.0f,1.0f) : 0.0f);})];
        Details->AddSlot().AutoHeight().Padding(0,10)[Label(TEXT("ROUTE SELECTED CLIENT TO"))];
        for(int i=0;i<P->GetReactors().size();++i) {
            Details->AddSlot().AutoHeight()[Button(Name(P->GetReactors()[i]),[this,i](){
                Ship* ShipNow=GetShip(); SimSystem* S=CurrentSystem();
                if(!ShipNow || !S || i>=ShipNow->GetReactors().size())return;
                for(int n=0;n<ShipNow->GetReactors().size();++n)if(ShipNow->GetReactors()[n])ShipNow->GetReactors()[n]->RemoveClient(S);
                ShipNow->GetReactors()[i]->AddClient(S); Dirty=true;
            },[this,i](){Ship* Now=GetShip();SimSystem* S=CurrentSystem();if(!Now || !S || i>=Now->GetReactors().size() || !Now->GetReactors()[i])return false;
                for(int n=0;n<Now->GetReactors().size();++n)if(Now->GetReactors()[n]==S)return false;
                return S->GetCapacity()>0 || S->GetSinkRate()>0;}, SNew(SShipSystemIcon).Icon(EShipSystemIcon::Reactor))];
        }
        Components->AddSlot().AutoHeight().Padding(0,0,0,12)[Label(TEXT("COMPONENTS / SPARES"),16)];
        if(SimSystem* S=CurrentSystem())for(int i=0;i<S->GetComponents().size();++i) {
            SimComponent* C=S->GetComponents()[i];if(!C)continue;
            Components->AddSlot().AutoHeight()[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).OnClicked_Lambda([this,i](){Component=i;return FReply::Handled();})
             [SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",14)).ColorAndOpacity(FLinearColor::White).Text_Lambda([this,i](){auto* Sys=CurrentSystem();auto* Cmp=Sys && i<Sys->GetComponents().size()?Sys->GetComponents()[i]:nullptr;
                return ButtonText(Cmp?FString::Printf(TEXT("%s%hs   %.0f%%   Spares %d"),Component==i?TEXT("> "):TEXT(""),Cmp->Name(),Cmp->Availability(),Cmp->SpareCount()):TEXT(""));})]];
        }
        Components->AddSlot().AutoHeight().Padding(0,8)[SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",14)).ColorAndOpacity(FLinearColor(0.25f,0.7f,1)).Text_Lambda([this](){auto* C=CurrentComponent();auto* Now=GetShip();if(!C || !Now)return Text(TEXT("Select a component to repair."));
            double Speed=FMath::Max(0.001,Now->RepairSpeed());return Text(FString::Printf(TEXT("Repair %.0fs / Replace %.0fs\nRemaining %.0fs"),C->RepairTime()/Speed,C->ReplaceTime()/Speed,double(C->TimeRemaining())));})];
        Components->AddSlot().AutoHeight()[SNew(SHorizontalBox)
         +SHorizontalBox::Slot()[Button(TEXT("Repair"),[this](){if(auto* C=CurrentComponent()){C->Repair();GetShip()->RepairSystem(C->GetSystem());Dirty=true;}},[this](){auto* C=CurrentComponent();return C && C->Availability()<100 && C->TimeRemaining()<=0;},
            SNew(SShipSystemIcon).Icon(EShipSystemIcon::Repair))]
         +SHorizontalBox::Slot()[Button(TEXT("Replace"),[this](){if(auto* C=CurrentComponent()){C->Replace();GetShip()->RepairSystem(C->GetSystem());Dirty=true;}},[this](){auto* C=CurrentComponent();return C && C->SpareCount()>0 && C->TimeRemaining()<=0;}, SNew(SShipSystemIcon).Icon(EShipSystemIcon::Replace))]];
        Repairs->AddSlot().AutoHeight()[Label(TEXT("REPAIR QUEUE"),16)];
        Details->AddSlot().AutoHeight().Padding(0,8)[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).OnClicked_Lambda([this](){if(auto* Now=GetShip())Now->EnableRepair(!Now->AutoRepair());return FReply::Handled();})
         [SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",14)).ColorAndOpacity(FLinearColor::White).Text_Lambda([this](){return ButtonText(GetShip() && GetShip()->AutoRepair()?TEXT("Automatic repair: ON"):TEXT("Automatic repair: OFF"));})]];
        Repairs->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",14)).ColorAndOpacity(FLinearColor(0.25f,0.7f,1)).Text_Lambda([this](){return Text(GetShip()?FString::Printf(TEXT("Repair teams: %d"),GetShip()->RepairTeams()):TEXT(""));})];
        Repairs->AddSlot().AutoHeight().Padding(0,6)[Label(TEXT("SYSTEM / ETR"))];
        for(int i=0;i<P->RepairQueue().size();++i) {
            Repairs->AddSlot().AutoHeight().Padding(0,4)[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).OnClicked_Lambda([this,i](){auto* Now=GetShip();if(Now && i<Now->RepairQueue().size()){Queue=i;Select(SystemIndex(Now->RepairQueue()[i]));}return FReply::Handled();})
             [SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular",14)).ColorAndOpacity(FLinearColor::White).Text_Lambda([this,i](){auto* Now=GetShip();return ButtonText(Now && i<Now->RepairQueue().size()?FString::Printf(TEXT("%s%d. %s   %s"),Queue==i?TEXT("> "):TEXT(""),i+1,*Name(Now->RepairQueue()[i]),*RepairETR(Now,Now->RepairQueue()[i])):TEXT(""));})]];
        }
        Repairs->AddSlot().AutoHeight().Padding(0,8)[SNew(SHorizontalBox)
         +SHorizontalBox::Slot()[Button(TEXT("Move up (Up Arrow)"), [this](){ MoveRepairPriority(-1); },
             [this](){ return CanMoveRepairPriority(-1); }, SNew(SShipSystemIcon).Icon(EShipSystemIcon::Up))]
         +SHorizontalBox::Slot()[Button(TEXT("Move down (Down Arrow)"), [this](){ MoveRepairPriority(1); },
             [this](){ return CanMoveRepairPriority(1); }, SNew(SShipSystemIcon).Icon(EShipSystemIcon::Down))]];
    }
};
