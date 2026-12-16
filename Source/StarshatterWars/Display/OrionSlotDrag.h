#pragma once
#include "Input/DragAndDrop.h"
#include "MissionUIStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

// Scope each operation to one live panel. Source inventory stays untouched until drop.
class FOrionSlotDrag : public FDragDropOperation
{
public:
    DRAG_DROP_OPERATOR_TYPE(FOrionSlotDrag, FDragDropOperation)

    static TSharedRef<FOrionSlotDrag> New(const FText& Label, TFunction<bool()> Equip,
        const TSharedRef<SWidget>& Status)
    {
        auto Operation = MakeShared<FOrionSlotDrag>();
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
    TWeakPtr<SWidget> Target;
    int32 SlotValue = INDEX_NONE;
    bool Matches(const TSharedPtr<SWidget>& Panel) const
    {
        return Panel.IsValid() && Target.Pin() == Panel && !!Equip;
    }
};
