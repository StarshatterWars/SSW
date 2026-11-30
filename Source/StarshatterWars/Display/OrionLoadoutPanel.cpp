#include "OrionLoadoutPanel.h"

#include "MissionWeaponDlg.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> MakeOrionLoadoutPanel(UMissionWeaponDlg& Editor)
{
    const TWeakObjectPtr<UMissionWeaponDlg> Model(&Editor);
    const TArray<FString> Presets = Editor.GetTerminalLoadoutPresets();
    auto Options = SNew(SScrollBox);
    for (int32 Index = 0; Index < Presets.Num(); ++Index)
        Options->AddSlot().Padding(0, 3)
        [
            SNew(SButton).Text(FText::FromString(Presets[Index]))
                .IsEnabled_Lambda([Model]() { return Model.IsValid() && Model->CanEditLoadout(); })
                .OnClicked_Lambda([Model, Index]()
                {
                    if (Model.IsValid())
                        Model->ApplyLoadoutPreset(Index);
                    return FReply::Handled();
                })
        ];
    if (Presets.IsEmpty())
        Options->AddSlot()[SNew(STextBlock).Text(INVTEXT("No presets are available for the assigned fighter."))];

    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(10)
        [
            SNew(STextBlock).Text_Lambda([Model]()
            {
                return Model.IsValid() ? FText::Format(INVTEXT("CURRENT LOADOUT   {0}"), Model->GetTerminalCurrentPreset())
                    : INVTEXT("LOADOUT UNAVAILABLE");
            })
        ]
        + SVerticalBox::Slot().FillHeight(1).Padding(10)[Options];
}
