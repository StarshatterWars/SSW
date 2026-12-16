#include "OrionLoadoutPanel.h"
#include "OrionSlotDrag.h"

#include "MissionWeaponDlg.h"
#include "ShipBriefingPreview.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> UOpsLoadoutDlg::RebuildWidget()
{
    if (!Model)
        return SNullWidget::NullWidget;
    const TWeakObjectPtr<UMissionWeaponDlg> Editor(Model);
    const TArray<FString> Presets = Model->GetTerminalLoadoutPresets();
    auto Options = SNew(SScrollBox);
    for (int32 Index = 0; Index < Presets.Num(); ++Index)
        Options->AddSlot().Padding(0, 3)
        [
            SNew(SButton).Text(FText::FromString(Presets[Index]))
                .IsEnabled_Lambda([Editor]() { return Editor.IsValid() && Editor->CanEditLoadout(); })
                .AllowDragDrop(true)
                .OnSlateButtonDragDetected_Lambda([Editor, Index, Name = Presets[Index], Panel = TWeakPtr<SWidget>(Options)](const FGeometry&, const FPointerEvent&)
                {
                    if (!Editor.IsValid() || !Editor->CanEditLoadout() || !Panel.IsValid()) return FReply::Unhandled();
                    auto Apply = [Editor, Index, Name, Design = Editor->GetTerminalShipDesign()]()
                    {
                        if (!Editor.IsValid() || !Editor->CanEditLoadout() || Editor->GetTerminalShipDesign() != Design) return false;
                        const auto Current = Editor->GetTerminalLoadoutPresets();
                        if (!Current.IsValidIndex(Index) || Current[Index] != Name) return false;
                        Editor->ApplyLoadoutPreset(Index);
                        return true;
                    };
                    return FReply::Handled().BeginDragDrop(FOrionSlotDrag::New(FText::FromString(Name), Apply, Panel.Pin().ToSharedRef()));
                })
                .OnClicked_Lambda([Editor, Index]()
                {
                    if (Editor.IsValid())
                        Editor->ApplyLoadoutPreset(Index);
                    return FReply::Handled();
                })
        ];
    if (Presets.IsEmpty())
        Options->AddSlot()[SNew(STextBlock).Text(INVTEXT("No presets are available for the assigned fighter."))];

    Preview = CreateWidget<UShipBriefingPreview>(GetOwningPlayer());
    TSharedRef<SWidget> PreviewWidget = Preview ? Preview->TakeWidget() : SNullWidget::NullWidget;
    RefreshPreview(0, 0);
    const auto Hover = MakeShared<bool>(false);
    auto Panel = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(10)
        [
            SNew(STextBlock).Text_Lambda([Editor]()
            {
                return Editor.IsValid() ? FText::Format(INVTEXT("CURRENT LOADOUT   {0}"), Editor->GetTerminalCurrentPreset())
                    : INVTEXT("LOADOUT UNAVAILABLE");
            })
        ]
        + SVerticalBox::Slot().FillHeight(1).Padding(10)
        [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(.35f).Padding(0, 0, 12, 0)[Options]
            + SHorizontalBox::Slot().FillWidth(.65f)[PreviewWidget]]
        + SVerticalBox::Slot().AutoHeight().Padding(10)
        [SNew(SButton).AllowDragDrop(true).Text(INVTEXT("Drop preset here to apply to assigned craft"))
            .IsEnabled_Lambda([Editor](){return Editor.IsValid() && Editor->CanEditLoadout();})
            .ButtonColorAndOpacity_Lambda([Hover](){return *Hover ? MissionUIStyle::RowSelectedBG : MissionUIStyle::RowBG;})
            .OnSlateButtonDragEnter_Lambda([Options, Hover](const FGeometry&, const FDragDropEvent& Event)
            {
                auto Op = Event.GetOperationAs<FOrionSlotDrag>();
                *Hover = Op && Op->Matches(Options);
            })
            .OnSlateButtonDragLeave_Lambda([Hover](const FDragDropEvent&){ *Hover = false; })
            .OnSlateButtonDragOver_Lambda([Hover](const FGeometry&, const FDragDropEvent&)
            { return *Hover ? FReply::Handled() : FReply::Unhandled(); })
            .OnSlateButtonDrop_Lambda([Options, Hover](const FGeometry&, const FDragDropEvent& Event)
            {
                *Hover = false;
                auto Op = Event.GetOperationAs<FOrionSlotDrag>();
                if (!Op || !Op->Matches(Options)) return FReply::Unhandled();
                const auto Apply = MoveTemp(Op->Equip);
                return Apply() ? FReply::Handled() : FReply::Unhandled();
            })];
    Panel->RegisterActiveTimer(.35f, FWidgetActiveTimerDelegate::CreateUObject(this, &UOpsLoadoutDlg::RefreshPreview));
    return Panel;
}

EActiveTimerReturnType UOpsLoadoutDlg::RefreshPreview(double, float)
{
    if (!Model || !Preview)
        return EActiveTimerReturnType::Stop;
    Model->RefreshTerminalPreview(*Preview);
    return EActiveTimerReturnType::Continue;
}

void UOpsLoadoutDlg::ReleaseSlateResources(bool bReleaseChildren)
{
    Super::ReleaseSlateResources(bReleaseChildren);
    if (Preview)
        Preview->SetPreviewActive(false);
    Preview = nullptr;
}
