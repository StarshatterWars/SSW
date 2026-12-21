#pragma once
#include "Sensor.h"
#include "MissionUIStyle.h"
#include "FittingMetrics.h"

#include "Widgets/SCompoundWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "InMissionButtonStyle.h"
#include "ShipSystemIcon.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Ship.h"
#include "WeaponGroup.h"
#include "GunneryReport.h"
#include "Weapon.h"
#include "Shield.h"
#include "SimContact.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Notifications/SProgressBar.h"

// Legacy WepView interaction, hosted independently of the panel registry.
// The host supplies current simulation ownership, availability, and close behavior.
// Never capture a simulation pointer in a Slate callback.
class SWeaponsPopup : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SWeaponsPopup) : _Embedded(false), _ContactsOnly(false), _FooterStyle(nullptr) {}
        SLATE_ARGUMENT(bool, Embedded)
        SLATE_ARGUMENT(bool, ContactsOnly)
        SLATE_ARGUMENT(TSharedPtr<SBox>, FooterHost)
        SLATE_ARGUMENT(const FButtonStyle*, FooterStyle)
        SLATE_ARGUMENT(TFunction<Ship*()>, ResolveShip)
        SLATE_ARGUMENT(TFunction<bool()>, CanOperate)
        SLATE_EVENT(FSimpleDelegate, OnClose)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Embedded=Args._Embedded;
        ContactsOnly=Args._ContactsOnly;
        FooterHost=Args._FooterHost;
        FooterStyle=Args._FooterStyle;
        ResolveShip=Args._ResolveShip;
        CanOperate=Args._CanOperate;
        Close=Args._OnClose;
        const TCHAR* Names[]={TEXT("TAC_left"),TEXT("TAC_right"),TEXT("TAC_button"),TEXT("MAN"),TEXT("AUTO"),TEXT("DEF")};
        for (int32 I=0; I<6; ++I) {
            const FString Path=FString::Printf(TEXT("/Game/UI/HUD/%s.%s"),Names[I],Names[I]);
            UTexture2D* Texture=LoadObject<UTexture2D>(nullptr,*Path);
            Textures[I].Reset(Texture);
            if (Texture) {
                Brushes[I].SetResourceObject(Texture);
                Brushes[I].ImageSize=FVector2D(Texture->GetSizeX(),Texture->GetSizeY());
                Brushes[I].DrawAs=ESlateBrushDrawType::Image;
            }
        }
        if (Embedded)
            ChildSlot.Padding(FMargin(0, 12, 0, 0))[SAssignNew(Root,SVerticalBox)];
        else
            ChildSlot[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
                [SNew(SBox).WidthOverride(1024).HeightOverride(1024)
                    [SAssignNew(Root,SVerticalBox)]]];
        Rebuild();
    }

    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& Event) override
    {
        if (Event.GetKey()==EKeys::Escape || Event.GetKey()==EKeys::Delete) {
            StopFire(); Close.ExecuteIfBound(); return FReply::Handled();
        }
        return FReply::Unhandled(); // IA_WeaponsPanel remains owned by the host.
    }
    virtual void OnFocusLost(const FFocusEvent& Event) override
    {
        StopFire(); SCompoundWidget::OnFocusLost(Event);
    }
    virtual void Tick(const FGeometry& Geometry,double Time,float Delta) override
    {
        SCompoundWidget::Tick(Geometry,Time,Delta);
        if(Time>=NextContactRefresh){NextContactRefresh=Time+0.5;RefreshContacts();}
        Ship* P=Player();
        if(Time>=NextStructureCheck || OwnerIdentity!=reinterpret_cast<UPTRINT>(P))
        {
            NextStructureCheck=Time+.5;
            const int32 Count=P?P->GetWeapons().size():0;
            bool Changed=OwnerIdentity!=reinterpret_cast<UPTRINT>(P) || GroupIdentities.Num()!=Count;
            for(int32 I=0;!Changed && I<Count;++I)Changed=GroupIdentities[I]!=reinterpret_cast<UPTRINT>(P->GetWeapons()[I]);
            if(Changed){OwnerIdentity=reinterpret_cast<UPTRINT>(P);GroupIdentities.Reset(Count);for(int32 I=0;I<Count;++I)GroupIdentities.Add(reinterpret_cast<UPTRINT>(P->GetWeapons()[I]));StopFire();Page=0;Rebuild();}
        }
        if(Time>=NextReadoutRefresh){NextReadoutRefresh=Time+.1;RefreshReadouts();}
        if (!Operable() || !FSlateApplication::Get().IsActive() ||
            !FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton)) StopFire();
        if (HeldGroup>=0 && Group(HeldGroup) && P) P->FireWeapon(HeldGroup);
    }

private:
    FInMissionButtonStyle ModernButtons;
    bool Embedded=false;
    bool ContactsOnly=false;
    enum class EContactSort { Distance, Name };
    EContactSort ContactSort = EContactSort::Distance;
    bool SortAscending = true;
    FReply ChangeContactSort(EContactSort Column) {
        if (ContactSort == Column) SortAscending = !SortAscending;
        else { ContactSort = Column; SortAscending = true; }
        ContactState.Empty(); RefreshContacts();
        return FReply::Handled();
    }
    FString ContactSortCaption(EContactSort Column) const {
        FString Caption = Column == EContactSort::Name ? TEXT("NAME") : TEXT("DISTANCE");
        if (ContactSort == Column)
            Caption += Column == EContactSort::Name ? (SortAscending ? TEXT(" A-Z") : TEXT(" Z-A"))
                : (SortAscending ? TEXT(" NEAREST") : TEXT(" FARTHEST"));
        return Caption;
    }
    FString ContactDisplayName(const SimContact& C, Ship* P) const {
        Ship* Target = C.GetShip();
        if (!Target || !P) return TEXT("CONTACT");
        const bool Known = Target->GetIFF()==P->GetIFF() || C.GetIFF(P)<=Target->GetIFF();
        return Known ? FString(ANSI_TO_TCHAR(Target->GetName()))
            : FString::Printf(TEXT("CONTACT %04d"),Target->GetContactID());
    }
    TSharedPtr<SBox> FooterHost;
    const FButtonStyle* FooterStyle=nullptr;
    TFunction<Ship*()> ResolveShip;
    TFunction<bool()> CanOperate;
    FSimpleDelegate Close;
    TSharedPtr<SVerticalBox> Root;
    TStrongObjectPtr<UTexture2D> Textures[6];
    FSlateBrush Brushes[6];
    UPTRINT OwnerIdentity=0;
    TArray<UPTRINT> GroupIdentities;
    TMap<int32,FText> CachedReadouts;
    FText CapitalReadout;
    double NextStructureCheck=0,NextReadoutRefresh=0;
    bool OrdnanceOpen=false;
    int32 Page=0;
    int32 HeldGroup=INDEX_NONE;

    static FLinearColor Blue() { return FLinearColor(0.25f,0.7f,1.0f); }
    static FText Text(const FString& S) { return FText::FromString(S); }
    Ship* Player() const { return ResolveShip ? ResolveShip() : nullptr; }
    bool Operable() const { return Player() && (!CanOperate || CanOperate()); }
    WeaponGroup* Group(int32 I) const {
        Ship* P=Player();
        return P && I>=0 && I<P->GetWeapons().size() ? P->GetWeapons()[I] : nullptr;
    }
    void StopFire() { HeldGroup=INDEX_NONE; }
    TSharedRef<SWidget> Label(const FString& S,int32 Size=16) {
        return SNew(STextBlock).Text(Text(S)).ColorAndOpacity(Blue())
            .Font(FCoreStyle::GetDefaultFontStyle("Bold",Size));
    }
    TSharedRef<SWidget> ButtonLabel(const FString& S,int32 Size=16) { return ModernButtons.Content(S,Size); }
    TSharedRef<SWidget> OrderButton(int32 I,WeaponsOrders Order,const TCHAR* Caption) {
        return SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false)
            .ToolTip(MissionUIStyle::MakeToolTip(Text(Caption)))
            .ButtonColorAndOpacity_Lambda([this,I,Order](){auto* G=Group(I);return G && G->GetFiringOrders()==Order ? FLinearColor(0.45f,0.8f,1.0f) : FLinearColor::White;})
            .IsEnabled_Lambda([this,I](){return Operable() && Group(I);})
            .OnClicked_Lambda([this,I,Order](){if (Operable()) if (auto* G=Group(I)) G->SetFiringOrders(Order); return FReply::Handled();})
            [ButtonLabel(Caption,14)];
    }

    FString Readout(int32 I) const {
        auto* G=Group(I); if (!G) return TEXT("Unavailable");
        int32 Ammo=0, Powered=0, Count=0; bool Unlimited=false;
        double Charge=0,BurstDPS=0,SustainedDPS=0;
        for (int32 W=0; W<G->NumWeapons(); ++W) if (auto* Gun=G->GetWeapon(W)) {
            if (Gun->Ammo()<0) Unlimited=true; else Ammo+=Gun->Ammo();
            Powered+=Gun->IsPowerOn()?1:0;
            if (Gun->GetCapacity()>0) Charge+=FMath::Clamp(double(Gun->Charge()),0.0,100.0);
            if (Gun->Design() && Gun->Ammo()!=0) { const auto Output=FFittingMetrics::Weapon(*Gun->Design(),Gun->GetTurretBarrelCount(),Gun->GetOperatingAvailability(),Gun->GetRatedDemand(),Gun->GetStatus()==SYSTEM_STATUS::NOMINAL ? 1 : 2); BurstDPS+=Output.BurstDPS; SustainedDPS+=Output.SustainedDPS; }
            ++Count;
        }
        const FString Amount=Unlimited ? TEXT("UNLIMITED") : FString::FromInt(Ammo);
        return FString::Printf(TEXT("AMMO  %s\nCHARGE  %.0f%%\nPOWER  %d / %d\nBURST %.2f DPS / SUSTAINED %.2f DPS"),*Amount,Count?Charge/Count:0.0,Powered,Count,BurstDPS,SustainedDPS);
    }
    static FString GroupCaption(WeaponGroup* Group)
    {
        if(!Group)return TEXT("NONE");
        int64 Ammo=0;bool Unlimited=false;
        for(int32 I=0;I<Group->NumWeapons();++I)if(const auto* Gun=Group->GetWeapon(I)){if(Gun->Ammo()<0)Unlimited=true;else Ammo+=Gun->Ammo();}
        return FString::Printf(TEXT("%hs  %s"),Group->Name(),Unlimited?TEXT("UNL"):*FString::Printf(TEXT("%lld"),Ammo));
    }
    void RefreshReadouts()
    {
        CachedReadouts.Reset();
        auto* Craft=Player();
        if(Craft)for(int32 I=Page*4;I<FMath::Min(Page*4+4,Craft->GetWeapons().size());++I)CachedReadouts.Add(I,Text(Readout(I)));
        CapitalReadout=Craft && Craft->IsStarship()?Text(FString::Printf(TEXT("PRIMARY  %s   |   SECONDARY  %s   |   SHIELD %.0f%%   |   DECOYS %d   |   PROBES %d"),
            *GroupCaption(Craft->GetPrimaryGroup()),*GroupCaption(Craft->GetSecondaryGroup()),Craft->GetShield()?double(Craft->GetShieldStrength()):0.0,
            Craft->GetDecoy()?Craft->GetDecoy()->Ammo():0,Craft->GetProbeLauncher()?Craft->GetProbeLauncher()->Ammo():0)):FText::GetEmpty();
    }
    static bool IsListedContact(SimContact* Contact, Ship* Player) {
        Ship* Target = Contact->GetShip();
        return Contact->Visible(Player) ||
            (Target && Target == Player->GetCarrier() && Target->IsGroundUnit());
    }
    Ship* ContactShip(Ship* Identity) const {
        auto* P=Player(); if (!P) return nullptr;
        auto& Contacts=P->GetContactList();
        for (int32 I=0; I<Contacts.size(); ++I) {
            auto* C=Contacts[I];
            if (C && C->GetShip()==Identity && IsListedContact(C,P))
                return Identity && !Identity->IsDead() ? Identity : nullptr;
        }
        return nullptr;
    }
    TSharedRef<SWidget> Frame(TSharedRef<SWidget> Content) {
        return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor((Embedded?FLinearColor::Transparent:FLinearColor(0.01f,0.025f,0.04f,0.94f))).Padding(8)[Content];
    }
    FString ContactLabel(SimContact* C, Ship* P) const {
        Ship* T=C?C->GetShip():nullptr; if (!T || !P) return TEXT("CONTACT");
        const bool Known=T->GetIFF()==P->GetIFF() || C->GetIFF(P)<=T->GetIFF();
        const FString Name=Known?FString(ANSI_TO_TCHAR(T->GetName())):
            FString::Printf(TEXT("CONTACT %04d"),T->GetContactID());
        const double Km=(C->Location()-P->GetLocation()).Size()/1000.0;
        return FString::Printf(TEXT("%s%s  |  %s  |  %.1f KM"),P->GetTarget()==T?TEXT("> "):TEXT(""),
            *Name,Known?ANSI_TO_TCHAR(T->GetShipClassName()):TEXT("UNKNOWN"),Km);
    }
    void RefreshContacts() {
        if (!ContactsBox.IsValid()) return;
        auto* P=Player();
        FString State=FString::Printf(TEXT("%p"),static_cast<void*>(P));
        if(P){
            State+=FString::Printf(TEXT(":%p:%p"),static_cast<void*>(P->GetTarget()),static_cast<void*>(P->GetSubTarget()));
            State += FString::Printf(TEXT(":%d:%p"), P->GetIFF(), static_cast<void*>(P->GetRegion()));
            auto& List=P->GetContactList();
            for(int32 J=0;J<List.size();++J)if(auto* C=List[J])
                if (Ship* ContactShip = C->GetShip(); IsListedContact(C, P) && ContactShip)
                    State += FString::Printf(TEXT(";%p:%d:%d:%p:%s"), static_cast<void*>(ContactShip),
                        ContactShip->GetIFF(), int32(ContactShip->IsDead()), static_cast<void*>(ContactShip->GetRegion()),
                        *ContactLabel(C, P));
            if(auto* T=SimObject::ToShip(P->GetTarget()))for(int32 J=0;J<T->GetSystems().size();++J)
                if(auto* Sys=T->GetSystems()[J])State+=FString::Printf(TEXT(";%p:%.0f"),static_cast<void*>(Sys),Sys->GetAvailability());
        }
        if(State==ContactState)return;
        ContactState=State;
        ContactsBox->ClearChildren(); SystemsBox->ClearChildren();
        if (!P) return;
        auto& Contacts=P->GetContactList();
        TArray<SimContact*> Sorted;
        for (int32 I=0;I<Contacts.size();++I) {
            auto* C=Contacts[I]; auto* T=C?C->GetShip():nullptr;
            if (T && T!=P && IsListedContact(C,P) && !T->IsDead() && T->GetRegion()==P->GetRegion() && (ContactsOnly || (T->GetIFF()>0 && T->GetIFF()!=P->GetIFF()))) Sorted.Add(C);
        }
        const FVector Observer=P->GetLocation();
        Sorted.StableSort([this,Observer,P](const SimContact& A,const SimContact& B){
            const FString NameA=ContactDisplayName(A,P), NameB=ContactDisplayName(B,P);
            int32 Order=0;
            if (ContactSort==EContactSort::Name) Order=NameA.Compare(NameB,ESearchCase::IgnoreCase);
            else {
                const double RangeA=(A.Location()-Observer).SizeSquared();
                const double RangeB=(B.Location()-Observer).SizeSquared();
                Order=RangeA<RangeB?-1:(RangeA>RangeB?1:0);
            }
            if (Order!=0) return SortAscending?Order<0:Order>0;
            const int32 NameOrder=NameA.Compare(NameB,ESearchCase::IgnoreCase);
            if (NameOrder!=0) return NameOrder<0;
            return A.GetShip()->GetContactID()<B.GetShip()->GetContactID();
        });
        for (SimContact* C : Sorted) {
            auto* T=C->GetShip();
            if (!T || T==P || !IsListedContact(C,P) || T->IsDead()) continue;
            ContactsBox->AddSlot().AutoHeight().Padding(0,2)
            [SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false)
             .OnClicked_Lambda([this,T](){if (Operable()) if (auto* Current=ContactShip(T)) Player()->LockTarget(Current);ContactState.Empty();RefreshContacts();return FReply::Handled();})
              .ButtonColorAndOpacity(P->GetTarget()==T ? FLinearColor(0.2f,0.45f,0.65f,1) : FLinearColor(0.035f,0.035f,0.035f,1))
             [SNew(STextBlock).Text(Text(ContactLabel(C,P))).Font(FCoreStyle::GetDefaultFontStyle("Regular",14))
                .ColorAndOpacity(T->GetIFF()<=0 ? FLinearColor::Yellow : (T->GetIFF()==P->GetIFF() ? FLinearColor(0.25f,0.65f,1,1) : FLinearColor::Red))]];
        }
        auto* Target=SimObject::ToShip(P->GetTarget());
        if (!Target) {SystemsBox->AddSlot().AutoHeight()[Label(TEXT("Select a ship contact."),14)];return;}
        bool Identified=Target->GetIFF()==P->GetIFF();
        for (int32 I=0;I<Contacts.size();++I) if (auto* C=Contacts[I])
            if (C->GetShip()==Target && IsListedContact(C,P) && C->GetIFF(P)<=Target->GetIFF()) Identified=true;
        if (!Identified) {SystemsBox->AddSlot().AutoHeight()[Label(TEXT("Contact not identified."),14)];return;}
        for (int32 I=0; I<Target->GetSystems().size(); ++I) {
            auto* System=Target->GetSystems()[I]; if (!System) continue;
            SystemsBox->AddSlot().AutoHeight().Padding(0,2)
            [SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false)
             .OnClicked_Lambda([this,Target,System](){
                auto* Current=ContactShip(Target);
                if (Operable() && Current && Player()->GetTarget()==Current) {
                    for (int32 J=0;J<Current->GetSystems().size();++J)
                        if (Current->GetSystems()[J]==System) {Player()->LockTarget(Current);if(Player()->GetTarget()==Current)Player()->SetTarget(Current,System);break;}
                }
                RefreshContacts();return FReply::Handled();})
             [ButtonLabel(FString::Printf(TEXT("%s%hs  %.0f%%"),P->GetSubTarget()==System?TEXT("> "):TEXT(""),System->GetName(),System->GetAvailability()),14)]];
        }
    }
    void Rebuild() {
        RefreshReadouts();
        Root->ClearChildren();
        if(!Embedded) Root->AddSlot().AutoHeight()[Frame(Label(ContactsOnly?TEXT("CONTACTS"):TEXT("TACTICAL WEAPONS"),20))];
        Root->AddSlot().AutoHeight().Padding(8)[SNew(STextBlock).ColorAndOpacity(Blue()).Text_Lambda([this](){
            auto* P=Player();auto* S=P?P->GetSensor():nullptr;
            return Text(S?FString::Printf(TEXT("SENSOR %d   RANGE %.0f KM   EMCON %d"),int(S->GetMode()),S->GetBeamRange()/1000.0,P->GetEMCON()):TEXT("NO SENSOR"));})];
        if(OrdnanceOpen && !ContactsOnly) {
            Root->AddSlot().FillHeight(1)[SNew(SScrollBox)+SScrollBox::Slot().Padding(8)
                [SNew(SOrdnanceReport).Read([this]() -> FString {
                    auto* Craft=Player();
                    return Craft ? SSWGunnery::Vessel(*Craft) : FString(TEXT("No active ship."));
                })]];
            auto Back=SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).OnClicked_Lambda([this](){
                    OrdnanceOpen=false;Rebuild();return FReply::Handled();})[ButtonLabel(TEXT("Weapons"))]]
                +SHorizontalBox::Slot().AutoWidth().Padding(8,0)[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).OnClicked_Lambda([this](){
                    Close.ExecuteIfBound();return FReply::Handled();})[ButtonLabel(TEXT("Close"))]];
            if(FooterHost.IsValid()) FooterHost->SetContent(Back);
            else Root->AddSlot().AutoHeight()[Frame(Back)];
            return;
        }
        if(!ContactsOnly && Player() && Player()->IsStarship())
            Root->AddSlot().AutoHeight().Padding(8,0,8,8)
            [SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,8,0)
                    [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Weapon).ToolTip(MissionUIStyle::MakeToolTip(Text(TEXT("Capital ship armament, defensive systems and probe stores"))))]
                +SHorizontalBox::Slot().FillWidth(1)
                    [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12)).AutoWrapText(true).ColorAndOpacity(Blue()).Text_Lambda([this](){return CapitalReadout;})]];
        TSharedPtr<SVerticalBox> Rows;
        ContactState.Empty();
        ContactsBox=SNew(SVerticalBox); SystemsBox=SNew(SVerticalBox);
        auto ContactScroll=SNew(SScrollBox)+SScrollBox::Slot()[ContactsBox.ToSharedRef()];
        auto SystemScroll=SNew(SScrollBox)+SScrollBox::Slot()[SystemsBox.ToSharedRef()];
        auto ContactsPane=SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight()[Label(TEXT("CONTACT LIST"))]
            +SVerticalBox::Slot().AutoHeight().Padding(0,4)
            [SNew(SHorizontalBox)
             +SHorizontalBox::Slot().FillWidth(1).Padding(0,0,4,0)
             [SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false)
              .OnClicked_Lambda([this](){return ChangeContactSort(EContactSort::Name);})
              [SNew(STextBlock).ColorAndOpacity(FLinearColor::White)
               .Text_Lambda([this](){return Text(ContactSortCaption(EContactSort::Name));})]]
             +SHorizontalBox::Slot().FillWidth(1)
             [SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false)
              .OnClicked_Lambda([this](){return ChangeContactSort(EContactSort::Distance);})
              [SNew(STextBlock).ColorAndOpacity(FLinearColor::White)
               .Text_Lambda([this](){return Text(ContactSortCaption(EContactSort::Distance));})]]]

            +SVerticalBox::Slot().FillHeight(1)[ContactScroll];
        auto SystemsPane=SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight()[Label(TEXT("TARGET SYSTEMS"))]
            +SVerticalBox::Slot().FillHeight(1)[SystemScroll];
        if (!ContactsOnly) {
        Root->AddSlot().AutoHeight().Padding(8,0,8,8)[Label(TEXT("SHIP WEAPONS"),18)];
        Root->AddSlot().FillHeight(0.46f).Padding(0,0,0,16)
            [Frame(SAssignNew(Rows,SVerticalBox))];
        } else Rows=SNew(SVerticalBox);
        auto ContactLists=SNew(SHorizontalBox)
            +SHorizontalBox::Slot().FillWidth(1).Padding(4)[ContactsPane]
            +SHorizontalBox::Slot().FillWidth(1).Padding(4)[SystemsPane];
        Root->AddSlot().FillHeight(0.54f)[Frame(ContactLists)];
        auto* P=Player(); const int32 Count=P?P->GetWeapons().size():0;
        if (!Count) Rows->AddSlot().AutoHeight()[Label(TEXT("No weapon groups."))];
        for (int32 Slot=0;!ContactsOnly && Slot<4 && Page*4+Slot<Count;++Slot) {
            const int32 I=Page*4+Slot;auto* G=Group(I);if(!G)continue;
            const FString GroupName = ANSI_TO_TCHAR(G->Name());
            EShipSystemIcon GroupIcon = G->IsMissile() ? EShipSystemIcon::Projectile : EShipSystemIcon::Weapon;
            FText GroupTooltip = FText::FromString(GroupName);
            if (GroupName.Equals(TEXT("GUNS"), ESearchCase::IgnoreCase))
            {
                GroupIcon = EShipSystemIcon::Gun;
                GroupTooltip = INVTEXT("Guns");
            }
            else if (GroupName.Equals(TEXT("SRM"), ESearchCase::IgnoreCase))
            {
                GroupIcon = EShipSystemIcon::Projectile;
                GroupTooltip = INVTEXT("SRM — Short-range missiles");
            }
            else if (GroupName.Equals(TEXT("MRM"), ESearchCase::IgnoreCase))
            {
                GroupIcon = EShipSystemIcon::MediumRangeMissile;
                GroupTooltip = INVTEXT("MRM — Medium-range missiles");
            }
            Rows->AddSlot().FillHeight(1).Padding(0,3)
            [SNew(SHorizontalBox)
             +SHorizontalBox::Slot().FillWidth(1.5f)
              [SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false).ToolTip(MissionUIStyle::MakeToolTip(Text(TEXT("Hold to request group fire"))))
               .IsEnabled_Lambda([this,I](){auto* W=Group(I);return Operable() && W && W->NumWeapons()>0 && W->GetFiringOrders()==WeaponsOrders::MANUAL;})
               .OnPressed_Lambda([this,I](){if(Operable())HeldGroup=I;})
               .OnReleased_Lambda([this](){StopFire();})
               .HAlign(HAlign_Center).VAlign(VAlign_Center).ToolTip(MissionUIStyle::MakeToolTip(GroupTooltip))
               [SNew(SShipSystemIcon).Icon(GroupIcon)]]
             +SHorizontalBox::Slot().AutoWidth().Padding(3)[SNew(SBox).WidthOverride(12)
              [SNew(SProgressBar).BarFillType(EProgressBarFillType::BottomToTop)
               .Percent_Lambda([this,I](){auto* W=Group(I);double Sum=0;int32 N=0;if(W)for(int32 J=0;J<W->NumWeapons();++J)if(auto* Gun=W->GetWeapon(J)){if(Gun->GetCapacity()>0){Sum+=Gun->Charge();++N;}}
                   return TOptional<float>(N?FMath::Clamp(float(Sum/N/100),0.0f,1.0f):0.0f);})]]
             +SHorizontalBox::Slot().FillWidth(0.65f)[OrderButton(I,WeaponsOrders::MANUAL,TEXT("MAN"))]
             +SHorizontalBox::Slot().FillWidth(0.65f)[OrderButton(I,WeaponsOrders::AUTO,TEXT("AUTO"))]
             +SHorizontalBox::Slot().FillWidth(0.65f)[OrderButton(I,WeaponsOrders::POINT_DEFENSE,TEXT("DEF"))]
             +SHorizontalBox::Slot().FillWidth(1).Padding(5,0)
              [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",14)).ColorAndOpacity(Blue()).Text_Lambda([this,I](){return CachedReadouts.FindRef(I);})]];
        }
        if (!ContactsOnly) for (int32 Slot=0;Slot<4 && Page*4+Slot<Count;++Slot) {
            const int32 I=Page*4+Slot;
            Rows->AddSlot().AutoHeight().Padding(0,2)[SNew(SHorizontalBox)
                +SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false)
                    .OnClicked_Lambda([this,I](){if(Operable())if(auto* G=Group(I)){
                        bool On=false;for(int J=0;J<G->NumWeapons();++J)if(auto* W=G->GetWeapon(J))if(W->IsPowerOn())On=true;
                        if(On)G->SetPowerOff();else G->SetPowerOn();}
                    return FReply::Handled();})[ButtonLabel(TEXT("POWER"),12)]]
                +SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false)
                    .OnClicked_Lambda([this,I](){if(Operable())if(auto* G=Group(I))G->SetControlMode(static_cast<WeaponsControl>((int(G->GetControlMode())+1)%3));return FReply::Handled();})
                    [SNew(STextBlock).ColorAndOpacity(FLinearColor::White).Text_Lambda([this,I](){auto* G=Group(I);return Text(!G?TEXT("PATTERN"):G->GetControlMode()==WeaponsControl::SINGLE_FIRE?TEXT("SINGLE"):G->GetControlMode()==WeaponsControl::RIPPLE_FIRE?TEXT("RIPPLE"):TEXT("SALVO"));})]]
                +SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).IsFocusable(false)
                    .OnClicked_Lambda([this,I](){if(Operable())if(auto* G=Group(I))G->SetSweep(static_cast<WeaponsSweep>((int(G->GetSweep())+1)%3));return FReply::Handled();})
                    [SNew(STextBlock).ColorAndOpacity(FLinearColor::White).Text_Lambda([this,I](){auto* G=Group(I);return Text(!G?TEXT("SWEEP"):G->GetSweep()==WeaponsSweep::SWEEP_NONE?TEXT("NONE"):G->GetSweep()==WeaponsSweep::SWEEP_TIGHT?TEXT("TIGHT"):TEXT("WIDE"));})]]];
        }
        auto Footer=SNew(SHorizontalBox)
          +SHorizontalBox::Slot().AutoWidth().Padding(0,0,8,0)[SNew(SButton)
            .Visibility(ContactsOnly?EVisibility::Collapsed:EVisibility::Visible)
            .ButtonStyle(&ModernButtons.Cyan).ContentPadding(FMargin(12,10))
            .OnClicked_Lambda([this](){StopFire();OrdnanceOpen=true;Rebuild();return FReply::Handled();})
            [ButtonLabel(TEXT("Ordnance"))]]
          +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).ContentPadding(FMargin(24,10)).IsEnabled(!ContactsOnly && Page>0).OnClicked_Lambda([this](){StopFire();--Page;Rebuild();return FReply::Handled();})[ButtonLabel(TEXT("Previous"))]]
          +SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Center)[Label(FString::Printf(TEXT("%d / %d"),Page+1,FMath::Max(1,(Count+3)/4)))]
          +SHorizontalBox::Slot().AutoWidth().Padding(8,0)[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).ContentPadding(FMargin(24,10)).IsEnabled(!ContactsOnly && (Page+1)*4<Count).OnClicked_Lambda([this](){StopFire();++Page;Rebuild();return FReply::Handled();})[ButtonLabel(TEXT("Next"))]]
          +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).ButtonStyle(&ModernButtons.Cyan).ContentPadding(FMargin(24,10)).OnClicked_Lambda([this](){StopFire();Close.ExecuteIfBound();return FReply::Handled();})[ButtonLabel(TEXT("Close"))]];
        if (FooterHost.IsValid()) FooterHost->SetContent(Footer);
        else Root->AddSlot().AutoHeight()[Frame(Footer)];
        RefreshContacts();
    }
    TSharedPtr<SVerticalBox> ContactsBox, SystemsBox;
    double NextContactRefresh=0;
    FString ContactState;
};
