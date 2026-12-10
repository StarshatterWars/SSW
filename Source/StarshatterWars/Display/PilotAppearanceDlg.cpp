#include "PilotAppearanceDlg.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "InputCoreTypes.h"
#include "MissionUIStyle.h"

TSharedRef<SWidget> UPilotAppearanceDlg::RebuildWidget()
{
    if (!Host)
    {
        SetIsFocusable(true);
        if (!WidgetTree)
            WidgetTree = NewObject<UWidgetTree>(this, NAME_None, RF_Transient);

        auto* Backdrop = WidgetTree->ConstructWidget<UBorder>();
        Backdrop->SetBrushColor(FLinearColor(.012f, .023f, .037f));
        Backdrop->SetPadding(FMargin(30.f));
        WidgetTree->RootWidget = Backdrop;
        auto* Column = WidgetTree->ConstructWidget<UVerticalBox>();
        Backdrop->SetContent(Column);

        auto* Header = WidgetTree->ConstructWidget<UHorizontalBox>();
        Column->AddChildToVerticalBox(Header)->SetPadding(FMargin(0, 0, 0, 18.f));
        auto* Title = WidgetTree->ConstructWidget<UTextBlock>();
        Title->SetText(INVTEXT("PILOT APPEARANCE"));
        Title->SetFont(MissionUIStyle::GetHeaderFont(28));
        Header->AddChildToHorizontalBox(Title)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));

        auto* Done = WidgetTree->ConstructWidget<UButton>();
        MissionUIStyle::ApplyActionButtonStyle(Done, TEXT("Green"));
        auto* Label = WidgetTree->ConstructWidget<UTextBlock>();
        Label->SetText(INVTEXT("Back to application"));
        Label->SetFont(MissionUIStyle::GetRowFont(16));
        Done->SetContent(Label);
        Done->OnClicked.AddDynamic(this, &UPilotAppearanceDlg::CloseEditor);
        Header->AddChildToHorizontalBox(Done);

        Host = WidgetTree->ConstructWidget<UBorder>();
        Host->SetPadding(FMargin(0.f));
        Column->AddChildToVerticalBox(Host)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }
    return Super::RebuildWidget();
}

void UPilotAppearanceDlg::SetAppearancePanel(UWidget* Panel)
{
    TakeWidget();
    Host->SetContent(Panel);
}

FReply UPilotAppearanceDlg::NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    if (Event.GetKey() == EKeys::Escape)
    {
        CloseEditor();
        return FReply::Handled();
    }
    return Super::NativeOnKeyDown(Geometry, Event);
}

void UPilotAppearanceDlg::CloseEditor()
{
    OnDone.ExecuteIfBound();
}
