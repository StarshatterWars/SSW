#include "PilotAppearanceDlg.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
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
        MissionUIStyle::SetToolTip(Done, INVTEXT("Back to application"));
        auto* Icon = WidgetTree->ConstructWidget<UImage>();
        MissionUIStyle::SetActionIcon(Icon, TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Check_256x256.T_Check_256x256"), FLinearColor::White);
        Icon->SetVisibility(ESlateVisibility::HitTestInvisible);
        auto* IconSize = WidgetTree->ConstructWidget<USizeBox>();
        IconSize->SetWidthOverride(28.f);
        IconSize->SetHeightOverride(28.f);
        IconSize->SetContent(Icon);
        Done->SetContent(IconSize);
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
