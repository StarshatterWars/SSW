#include "OrionEquipmentPanel.h"
#include "../Display/FleetRegister.h"
#include "OrionSlotDrag.h"
#include "../StarshatterWarsCharacter.h"
#include "StarshatterPlayerSubsystem.h"
#include "Engine/GameInstance.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Kismet/GameplayStatics.h"
#endif

namespace OrionEquipment
{
    // Hyper GDS 5.0 F_Loadout and F_Weapon_Attachment model, limited to issued Orion equipment.
    enum class EChoice : uint8 { Service, Sidearm, Marker, Lamp };
    struct FEditor
    {
        TWeakObjectPtr<AStarshatterWarsCharacter> Pilot;
        TWeakObjectPtr<UStarshatterPlayerSubsystem> Players;
        FOrionEquipmentPreset Draft;
        int32 Slot = 0;
        FText Message;
        bool Allowed(EChoice Choice) const
        {
            if (Choice == EChoice::Sidearm) return Pilot.IsValid() && Pilot->CanCarryOrionSidearm();
            return Choice != EChoice::Lamp || !Draft.bSidearm;
        }
        bool Edit(EChoice Choice, bool bToggle)
        {
            if (!Allowed(Choice)) return false;
            switch (Choice)
            {
            case EChoice::Service: Draft.bSidearm = false; break;
            case EChoice::Sidearm: Draft.bSidearm = true; Draft.bWorkLight = false; break;
            case EChoice::Marker: Draft.bDutyMarker = !bToggle || !Draft.bDutyMarker; break;
            case EChoice::Lamp: Draft.bWorkLight = !bToggle || !Draft.bWorkLight; break;
            }
            Message = INVTEXT("Draft changed. Save to keep it or equip to carry it now.");
            return true;
        }
        void Select(int32 Index)
        {
            Slot = Index;
            Draft = {};
            if (!Players.IsValid()) return;
            const auto& Info = Players->GetPlayerInfo();
            const bool bSaved = Info.OrionEquipmentPresets.IsValidIndex(Index);
            if (bSaved) Draft = Info.OrionEquipmentPresets[Index];
            else if (Index == 0)
            {
                Draft = Info.OrionEquippedModules;
                Draft.bSidearm = Info.bOrionCarryWeaponSelected;
            }
            if (Draft.bSidearm) Draft.bWorkLight = false;
            Message = bSaved ? INVTEXT("Preset loaded.") : INVTEXT("No saved preset in this slot.");
        }
        bool Save()
        {
            if (!Players.IsValid() || !Players->HasLoaded() || Slot < 0 || Slot > 2 ||
                (Draft.bSidearm && (!Allowed(EChoice::Sidearm) || Draft.bWorkLight))) return false;
            auto& List = Players->GetMutablePlayerInfo().OrionEquipmentPresets;
            const auto Previous = List;
            if (List.Num()<=Slot) List.SetNum(Slot+1);
            List[Slot] = Draft;
            Players->MarkDirty();
            if (Players->SaveActivePlayerProgress()) return true;
            List = Previous;
            return false;
        }
    };

    TSharedRef<SWidget> BuildPanel(AStarshatterWarsCharacter* Pilot, TFunction<void()> Close)
    {
        auto State=MakeShared<FEditor>();
        State->Pilot=Pilot;
        if (Pilot && Pilot->GetGameInstance())
            State->Players=Pilot->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        State->Select(0);
        auto Status=SNew(STextBlock).Font(MissionUIStyle::GetCaptionFont(14)).AutoWrapText(true)
            .Text_Lambda([State](){ return State->Message; });
        auto Slots=SNew(SHorizontalBox);
        for (int32 I=0; I<3; ++I)
        {
            Slots->AddSlot().FillWidth(1).Padding(3)
            [SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin(12,9))
                .ButtonColorAndOpacity_Lambda([State,I](){return State->Slot==I ? MissionUIStyle::RowSelectedBG : MissionUIStyle::RowBG;})
                .OnClicked_Lambda([State,I](){State->Select(I);return FReply::Handled();})
                [SNew(STextBlock).Text(FText::Format(INVTEXT("LOADOUT  0{0}"),FText::AsNumber(I+1))).Font(MissionUIStyle::GetRowFont(15))]];
        }
        auto Items=SNew(SVerticalBox);
        auto Fitted=SNew(SVerticalBox);
        auto AddChoice=[&](EChoice Choice,FText Label)
        {
            Items->AddSlot().AutoHeight().Padding(3)
            [SNew(SButton).ContentPadding(FMargin(12,10)).AllowDragDrop(true)
                .IsEnabled_Lambda([State,Choice](){return State->Allowed(Choice);})
                .ButtonColorAndOpacity(MissionUIStyle::RowBG)
                .OnClicked_Lambda([State,Choice](){State->Edit(Choice,true);return FReply::Handled();})
                .OnSlateButtonDragDetected_Lambda([Status,State,Choice,Label](const FGeometry&,const FPointerEvent&)
                {
                    auto Op=FOrionSlotDrag::New(Label,[State,Choice](){return State->Edit(Choice,false);},Status);
                    Op->SlotValue=Choice==EChoice::Marker ? 1 : Choice==EChoice::Lamp ? 2 : 0;
                    return FReply::Handled().BeginDragDrop(Op);
                })
                [SNew(STextBlock).Text(Label).Font(MissionUIStyle::GetRowFont(15))]];
        };
        AddChoice(EChoice::Service,INVTEXT("Service tool"));
        AddChoice(EChoice::Sidearm,INVTEXT("Orion PPG"));
        AddChoice(EChoice::Marker,INVTEXT("Duty ID marker"));
        AddChoice(EChoice::Lamp,INVTEXT("Work light"));
        for(int32 I=0;I<3;++I)
        {
            auto Matches=[Status,I](const FDragDropEvent& Event)
            {
                auto Op=Event.GetOperationAs<FOrionSlotDrag>();
                return Op && Op->Matches(Status) && Op->SlotValue==I;
            };
            Fitted->AddSlot().AutoHeight().Padding(3)
            [SNew(SButton).ContentPadding(FMargin(12,12)).AllowDragDrop(true)
                .ButtonColorAndOpacity(MissionUIStyle::RowSelectedBG)
                .OnSlateButtonDragOver_Lambda([Matches](const FGeometry&,const FDragDropEvent& Event)
                {return Matches(Event)?FReply::Handled():FReply::Unhandled();})
                .OnSlateButtonDrop_Lambda([Matches](const FGeometry&,const FDragDropEvent& Event)
                {
                    if (!Matches(Event)) return FReply::Unhandled();
                    auto Equip=MoveTemp(Event.GetOperationAs<FOrionSlotDrag>()->Equip);
                    return Equip()?FReply::Handled():FReply::Unhandled();
                })
                .OnClicked_Lambda([State,I]()
                {
                    if (I==1) State->Draft.bDutyMarker=false;
                    else if (I==2) State->Draft.bWorkLight=false;
                    else State->Draft.bSidearm=false;
                    State->Message=INVTEXT("Draft updated.");
                    return FReply::Handled();
                })
                [SNew(STextBlock).Font(MissionUIStyle::GetRowFont(14)).Text_Lambda([State,I]()
                {
                    const auto& D=State->Draft;
                    if(I==0)return D.bSidearm?INVTEXT("CARRY    Orion PPG"):INVTEXT("CARRY    Service tool");
                    if(I==1)return D.bDutyMarker?INVTEXT("ID    Duty marker"):INVTEXT("ID    Empty");
                    if(D.bSidearm)return INVTEXT("LIGHT    Service tool only");
                    return D.bWorkLight?INVTEXT("LIGHT    Work light"):INVTEXT("LIGHT    Empty");
                })]];
        }
        auto Actions=SNew(SHorizontalBox);
        auto Action=[&](FText Label,TFunction<void()> Run)
        {
            Actions->AddSlot().FillWidth(1).Padding(3)
            [SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin(10,9))
                .ButtonColorAndOpacity(MissionUIStyle::RowSelectedBG)
                .OnClicked_Lambda([Run](){Run();return FReply::Handled();})
                [SNew(STextBlock).Text(Label).Font(MissionUIStyle::GetRowFont(15))]];
        };
        Action(INVTEXT("Save preset"),[State](){State->Message=State->Save()?INVTEXT("Preset saved."):INVTEXT("Unable to save. Check equipment access.");});
        Action(INVTEXT("Equip"),[State,Close](){
            if(State->Pilot.IsValid() && State->Pilot->ApplyOrionEquipmentPreset(State->Draft)) Close();
            else State->Message=INVTEXT("Unable to equip. Check pilot access and the cabin safe.");
        });
        Action(INVTEXT("Close"),Close);
        return SNew(SBox).WidthOverride(760).HeightOverride(560)
        [MissionUIStyle::MakeDataPane(SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight().Padding(6,8)[SNew(STextBlock).Text(FText::FromString(FleetRegister::CarrierPanel().Label+TEXT("   /   PERSONAL EQUIPMENT"))).Font(MissionUIStyle::GetHeaderFont(20))]
            +SVerticalBox::Slot().AutoHeight()[Slots]
            +SVerticalBox::Slot().AutoHeight().Padding(6,10)[SNew(STextBlock).AutoWrapText(true).Font(MissionUIStyle::GetCaptionFont(14))
                .Text(INVTEXT("Click or drag equipment to a matching slot. Click a fitted module to remove it. The work light turns on when the service tool is in hand."))]
            +SVerticalBox::Slot().FillHeight(1)[SNew(SScrollBox)+SScrollBox::Slot()[SNew(SHorizontalBox)
                +SHorizontalBox::Slot().FillWidth(1)[Items]+SHorizontalBox::Slot().FillWidth(1)[Fitted]]]
            +SVerticalBox::Slot().AutoHeight().Padding(6,8)[Status]
            +SVerticalBox::Slot().AutoHeight()[Actions],FMargin(20))];
    }

#if WITH_DEV_AUTOMATION_TESTS
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionEquipmentTest,"Starshatter.Presentation.Orion.EquipmentLoadout",
        EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
    bool FOrionEquipmentTest::RunTest(const FString&)
    {
        FEditor Model;
        TestFalse(TEXT("No unowned sidearm"),Model.Edit(EChoice::Sidearm,false));
        TestTrue(TEXT("Service light fits"),Model.Edit(EChoice::Lamp,false));
        Model.Edit(EChoice::Lamp,false);
        TestTrue(TEXT("Repeated drop keeps module"),Model.Draft.bWorkLight);
        Model.Edit(EChoice::Lamp,true);
        TestFalse(TEXT("Click removes module"),Model.Draft.bWorkLight);
        Model.Draft.bSidearm=true;
        TestFalse(TEXT("Reject incompatible module"),Model.Edit(EChoice::Lamp,false));
        TestFalse(TEXT("No unsaved player writes"),Model.Save());
        const auto Panel=BuildPanel(nullptr,[](){});
        Panel->SlatePrepass(1.f);
        TestTrue(TEXT("Panel layout"),Panel->GetDesiredSize().X>0);
    const auto FindButton = [](auto&& Self, const TSharedRef<SWidget>& Widget, const TCHAR* Label) -> TSharedPtr<SWidget>
    {
        FChildren* Children = Widget->GetChildren();
        for (int32 Index = 0; Index < Children->Num(); ++Index)
        {
            const auto Child = Children->GetChildAt(Index);
            if (Widget->GetType() == TEXT("SButton") && Child->GetType() == TEXT("STextBlock") &&
                StaticCastSharedRef<STextBlock>(Child)->GetText().ToString() == Label)
                return Widget;
            if (auto Found = Self(Self, Child, Label))
                return Found;
        }
        return nullptr;
    };
        const auto Lamp=FindButton(FindButton,Panel,TEXT("Work light"));
        const auto Target=FindButton(FindButton,Panel,TEXT("LIGHT    Empty"));
        const auto Other=FindButton(FindButton,Panel,TEXT("ID    Empty"));
        if(!TestTrue(TEXT("Loadout drag endpoints"),Lamp && Target && Other))return false;
        const FGeometry Geometry;
        const FPointerEvent Pointer;
        const auto Reply=Lamp->OnDragDetected(Geometry,Pointer);
        const FDragDropEvent Drag(Pointer,Reply.GetDragDropContent());
        TestFalse(TEXT("Wrong slot rejects drag"),Other->OnDrop(Geometry,Drag).IsEventHandled());
        TestTrue(TEXT("Light slot accepts drag"),Target->OnDrop(Geometry,Drag).IsEventHandled());
        TestFalse(TEXT("Consume drag once"),Target->OnDrop(Geometry,Drag).IsEventHandled());
        auto* Save=NewObject<UPlayerSaveGame>();
        Save->PlayerInfo.OrionEquipmentPresets.SetNum(3);
        Save->PlayerInfo.OrionEquipmentPresets[2].bDutyMarker=true;
        Save->PlayerInfo.OrionEquippedModules.bWorkLight=true;
        TArray<uint8> Bytes;
        if(!UGameplayStatics::SaveGameToMemory(Save,Bytes))return false;
        auto* Read=Cast<UPlayerSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
        return TestTrue(TEXT("Pilot loadout and active modules survive save/load"),Read &&
            Read->PlayerInfo.OrionEquipmentPresets.Num()==3 &&
            Read->PlayerInfo.OrionEquipmentPresets[2].bDutyMarker &&
            Read->PlayerInfo.OrionEquippedModules.bWorkLight);
    }
#endif
}
