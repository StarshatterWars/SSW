#include "OrionLoadoutPanel.h"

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
            + SHorizontalBox::Slot().FillWidth(.65f)[PreviewWidget]];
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
