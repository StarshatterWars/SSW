#include "PlayerWardrobeDlg.h"

#include "MissionUIStyle.h"
#include "OrionArmorVariants.h"
#include "Input/DragAndDrop.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
    class FWardrobeDrag : public FDragDropOperation
    {
    public:
        DRAG_DROP_OPERATOR_TYPE(FWardrobeDrag, FDragDropOperation)

        static TSharedRef<FWardrobeDrag> New(const FText& Label, TFunction<bool()> Equip,
            const TSharedRef<STextBlock>& Status)
        {
            auto Operation = MakeShared<FWardrobeDrag>();
            Operation->Label = Label;
            Operation->Equip = MoveTemp(Equip);
            Operation->Target = Status;
            Operation->Construct();
            return Operation;
        }

        TSharedPtr<SWidget> GetDefaultDecorator() const override
        {
            return SNew(SBorder).Padding(FMargin(12, 6))
                [SNew(STextBlock).Text(Label).Font(MissionUIStyle::GetRowFont(13))];
        }

        FText Label;
        TFunction<bool()> Equip;
        TWeakPtr<STextBlock> Target;
    };
}

TSharedRef<SWidget> UPlayerWardrobeDlg::RebuildWidget()
{
    return MissionUIStyle::MakeDataPane(BuildCatalog(ChangeOutfit, ChangeBoots, ChangeHelmet, OwnedClothing, ChangeArmor, WearingBoots, WearingHelmet, CanRemoveBoots, ChangeBaseLayer));
}

TSharedRef<SWidget> UPlayerWardrobeDlg::BuildCatalog(const TFunction<bool(bool)>& ChangeOutfit,
    const TFunction<bool(bool)>& ChangeBoots, const TFunction<bool(bool)>& ChangeHelmet,
    const TSet<FName>& OwnedClothing, const TFunction<bool(FName)>& ChangeArmor,
    const TFunction<bool()>& WearingBoots, const TFunction<bool()>& WearingHelmet, const TFunction<bool()>& CanRemoveBoots,
    const TFunction<bool(bool)>& ChangeBaseLayer)
{
    auto Tabs = SNew(SHorizontalBox);
    auto Pages = SNew(SWidgetSwitcher);
    TSharedPtr<SVerticalBox> Rows;
    int32 NextCategory = 0;
    const auto AddCategory = [&](const FText& Label)
    {
        const int32 Index = NextCategory++;
        Rows = SNew(SVerticalBox);
        Pages->AddSlot()[SNew(SScrollBox) + SScrollBox::Slot().Padding(8)[Rows.ToSharedRef()]];
        Tabs->AddSlot().FillWidth(1).Padding(2, 0)
            [SNew(SButton)
                .ButtonColorAndOpacity_Lambda([Pages, Index]()
                {
                    return Pages->GetActiveWidgetIndex() == Index ? MissionUIStyle::RowSelectedBG : MissionUIStyle::RowBG;
                })
                .OnClicked_Lambda([Pages, Index]()
                {
                    Pages->SetActiveWidgetIndex(Index);
                    return FReply::Handled();
                })
                [SNew(STextBlock).Text(Label).Font(MissionUIStyle::GetRowFont(13))]];
    };
    const auto AddItem = [&Rows](const FText& Name, const FText& Details)
    {
        Rows->AddSlot().AutoHeight().Padding(0, 1)
            [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                .BorderBackgroundColor(MissionUIStyle::RowBG).Padding(FMargin(10, 8))
                [SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()
                        [SNew(STextBlock).Text(Name).Font(MissionUIStyle::GetRowFont(16))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
                        [SNew(STextBlock).Text(Details).Font(MissionUIStyle::GetRowFont(13)).AutoWrapText(true)]]];
    };

    const auto Status = SNew(STextBlock);
    const auto AddEquip = [&Rows, &Status](const TFunction<bool(bool)>& Change, bool bEquip, const FText& Label)
    {
        if (!Change)
            return;
        Rows->AddSlot().AutoHeight().Padding(0, 2, 0, 6).HAlign(HAlign_Left)
            [SNew(SButton).ContentPadding(FMargin(12, 6))
                .ButtonColorAndOpacity(MissionUIStyle::RowSelectedBG)
                .AllowDragDrop(true)
                .OnSlateButtonDragDetected_Lambda([Change, Status, bEquip, Label](const FGeometry&, const FPointerEvent&)
                {
                    return FReply::Handled().BeginDragDrop(FWardrobeDrag::New(Label,
                        [Change, bEquip]() { return Change(bEquip); }, Status));
                })
                .OnClicked_Lambda([Change, Status, bEquip]()
            {
                Status->SetText(Change(bEquip)
                    ? INVTEXT("Wardrobe updated.") : INVTEXT("Could not change equipment."));
                return FReply::Handled();
            })
                [SNew(STextBlock).Text(Label).Font(MissionUIStyle::GetRowFont(13))]];
    };

    AddCategory(INVTEXT("Uniforms"));
    AddItem(INVTEXT("Orion Jumpsuit"), INVTEXT("One-piece shipboard uniform with duty boots."));
    AddEquip(ChangeOutfit, true, INVTEXT("Wear jumpsuit"));
    if (ChangeBaseLayer)
    {
        AddItem(INVTEXT("Base layer"), INVTEXT("Cabin wear. Put on a uniform or armor before leaving."));
        AddEquip(ChangeBaseLayer, true, INVTEXT("Change to base layer"));
    }
    AddItem(INVTEXT("Orion Flight Suit"), INVTEXT("The pilot's flight armor set."));
    if (ChangeArmor)
    {
        AddEquip([ChangeArmor](bool){ return ChangeArmor(NAME_None); }, true, INVTEXT("Wear gray armor"));
        for (const TCHAR* Color : OrionArmorVariants::Colors)
        {
            const FName Variant = OrionArmorVariants::IdForColor(Color);
            if (OwnedClothing.Contains(Variant))
                AddEquip([ChangeArmor, Variant](bool){ return ChangeArmor(Variant); }, true,
                    FText::Format(INVTEXT("Wear {0} armor"), FText::FromString(Color)));
        }
    }
    else
        AddEquip(ChangeOutfit, false, INVTEXT("Wear flight armor"));
    bool bHasOutfit = false;
    if (ChangeArmor)
    {
        for (const auto& Pack : OrionArmorVariants::Packs)
        {
            const FName Id(Pack.Id);
            if (OwnedClothing.Contains(Id) && OrionArmorVariants::IsAvailable(Id))
            {
                bHasOutfit = true;
                AddEquip([ChangeArmor, Id](bool){ return ChangeArmor(Id); }, true,
                    FText::Format(INVTEXT("Wear {0}"), FText::FromString(Pack.DisplayName)));
            }
        }
    }
    if (!bHasOutfit)
        AddItem(INVTEXT("No purchased outfits"), INVTEXT("Find outfits under Clothing in the Ship Store."));
    AddCategory(INVTEXT("Individual Items"));
    const auto AddToggle = [&Rows, &Status](const TFunction<bool(bool)>& Change, const TFunction<bool()>& IsWorn,
        const FText& Wear, const FText& Remove, const TFunction<bool()>& CanRemove = {})
    {
        if (!Change || !IsWorn)
            return;
        Rows->AddSlot().AutoHeight().Padding(0, 4, 0, 10).HAlign(HAlign_Left)
            [SNew(SButton).ContentPadding(FMargin(12, 6))
                .IsEnabled_Lambda([IsWorn, CanRemove](){ return !CanRemove || !IsWorn() || CanRemove(); }).ButtonColorAndOpacity_Lambda([IsWorn]()
                {
                    return IsWorn() ? MissionUIStyle::RowSelectedBG : MissionUIStyle::RowBG;
                })
                .AllowDragDrop(true)
                .OnSlateButtonDragDetected_Lambda([Change, Status, Wear](const FGeometry&, const FPointerEvent&)
                {
                    return FReply::Handled().BeginDragDrop(FWardrobeDrag::New(Wear,
                        [Change]() { return Change(true); }, Status));
                })
                .OnClicked_Lambda([Change, IsWorn, Status]()
                {
                    Status->SetText(Change(!IsWorn())
                        ? INVTEXT("Wardrobe updated.") : INVTEXT("Could not change equipment."));
                    return FReply::Handled();
                })
                [SNew(STextBlock).Font(MissionUIStyle::GetRowFont(13))
                    .Text_Lambda([IsWorn, Wear, Remove, CanRemove](){ return IsWorn() ? ((!CanRemove || CanRemove()) ? Remove : INVTEXT("Boots equipped")) : Wear; })]];
    };
    AddItem(INVTEXT("Orion Boots"), INVTEXT("Flight boots stay on with the armor."));
    AddToggle(ChangeBoots, WearingBoots, INVTEXT("Wear boots"), INVTEXT("Remove boots"), CanRemoveBoots);
    AddItem(INVTEXT("Flight Helmet"), INVTEXT("The pilot's removable flight helmet."));
    AddToggle(ChangeHelmet, WearingHelmet, INVTEXT("Wear helmet"), INVTEXT("Stow helmet"));
    if (!ChangeBoots && !ChangeHelmet)
        AddItem(INVTEXT("Change gear in your cabin"), INVTEXT("Use the wardrobe to equip your boots and helmet."));

    auto Catalog = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(6, 4)[Tabs]
        + SVerticalBox::Slot().FillHeight(1)[Pages]
        + SVerticalBox::Slot().AutoHeight().Padding(8, 4)[Status];
    if (ChangeOutfit || ChangeArmor || ChangeBoots || ChangeHelmet || ChangeBaseLayer)
    {
        auto Highlight = MakeShared<bool>(false);
        Catalog->AddSlot().AutoHeight().Padding(8, 3, 8, 8)
            [SNew(SButton)
                .ContentPadding(FMargin(10, 9))
                .IsFocusable(false)
                .AllowDragDrop(true)
                .ButtonColorAndOpacity_Lambda([Highlight]()
                { return *Highlight ? MissionUIStyle::RowSelectedBG : MissionUIStyle::RowBG; })
                .OnSlateButtonDragEnter_Lambda([Highlight, Status](const FGeometry&, const FDragDropEvent& Event)
                {
                    const auto Operation = Event.GetOperationAs<FWardrobeDrag>();
                    *Highlight = Operation && Operation->Target.Pin() == Status;
                })
                .OnSlateButtonDragLeave_Lambda([Highlight](const FDragDropEvent&) { *Highlight = false; })
                .OnSlateButtonDragOver_Lambda([Highlight](const FGeometry&, const FDragDropEvent&)
                { return *Highlight ? FReply::Handled() : FReply::Unhandled(); })
                .OnSlateButtonDrop_Lambda([Highlight, Status](const FGeometry&, const FDragDropEvent& Event)
                {
                    *Highlight = false;
                    const auto Operation = Event.GetOperationAs<FWardrobeDrag>();
                    if (!Operation || Operation->Target.Pin() != Status || !Operation->Equip)
                        return FReply::Unhandled();
                    const auto Equip = MoveTemp(Operation->Equip);
                    Status->SetText(Equip()
                        ? INVTEXT("Wardrobe updated.") : INVTEXT("Could not change equipment."));
                    return FReply::Handled();
                })
                [SNew(STextBlock).Text(INVTEXT("Drop here to equip")).Font(MissionUIStyle::GetRowFont(13))]];
    }
    return Catalog;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWardrobeDragDropTest, "Starshatter.Presentation.WardrobeDragAndDrop",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWardrobeDragDropTest::RunTest(const FString&)
{
    int32 Changes = 0;
    const auto Catalog = UPlayerWardrobeDlg::BuildCatalog([&Changes](bool bJumpsuit)
    {
        Changes += bJumpsuit ? 1 : 100;
        return true;
    });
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
    const auto Item = FindButton(FindButton, Catalog, TEXT("Wear jumpsuit"));
    const auto Target = FindButton(FindButton, Catalog, TEXT("Drop here to equip"));
    if (!TestTrue(TEXT("The wardrobe has a draggable uniform and an equip target"), Item.IsValid() && Target.IsValid()))
        return false;
    const FGeometry Geometry;
    const FPointerEvent Pointer;
    const auto Reply = Item->OnDragDetected(Geometry, Pointer);
    const FDragDropEvent Drag(Pointer, Reply.GetDragDropContent());
    TestEqual(TEXT("Starting a drag leaves the outfit alone"), Changes, 0);
    TestTrue(TEXT("Dropping on the wardrobe uses its uniform change callback"), Target->OnDrop(Geometry, Drag).IsEventHandled());
    TestEqual(TEXT("The jumpsuit is equipped once"), Changes, 1);
    TestFalse(TEXT("A consumed drag cannot equip the item twice"), Target->OnDrop(Geometry, Drag).IsEventHandled());
    return true;
}
#endif
