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
#include "Widgets/SCompoundWidget.h"

namespace
{
class SPilotAppearancePreview final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SPilotAppearancePreview) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&, const TSharedRef<SWidget>& Preview,
        TFunction<bool()> InCanInteract, TFunction<bool()> InCanShapeBody,
        TFunction<void(FVector2D, bool)> InOnDrag, TFunction<void(float)> InOnZoom)
    {
        CanInteract = MoveTemp(InCanInteract);
        CanShapeBody = MoveTemp(InCanShapeBody);
        OnDrag = MoveTemp(InOnDrag);
        OnZoom = MoveTemp(InOnZoom);
        ChildSlot[Preview];
    }

    FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent& Event) override
    {
        const FKey Button = Event.GetEffectingButton();
        if (HasMouseCapture() || !CanInteract() ||
            (Button != EKeys::RightMouseButton && (Button != EKeys::LeftMouseButton || !CanShapeBody())))
            return FReply::Unhandled();

        DragButton = Button;
        return FReply::Handled().CaptureMouse(AsShared());
    }

    FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event) override
    {
        if (!HasMouseCapture() || DragButton != Event.GetEffectingButton())
            return FReply::Unhandled();

        DragButton = FKey();
        return FReply::Handled().ReleaseMouseCapture();
    }

    FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
    {
        if (!HasMouseCapture() || !CanInteract())
            return FReply::Unhandled();

        const FVector2D Delta = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()) -
            Geometry.AbsoluteToLocal(Event.GetLastScreenSpacePosition());
        OnDrag(Delta, DragButton == EKeys::RightMouseButton);
        return FReply::Handled();
    }

    FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override
    {
        if (!CanInteract())
            return FReply::Unhandled();

        OnZoom(Event.GetWheelDelta());
        return FReply::Handled();
    }

private:
    TFunction<bool()> CanInteract;
    TFunction<bool()> CanShapeBody;
    TFunction<void(FVector2D, bool)> OnDrag;
    TFunction<void(float)> OnZoom;
    FKey DragButton;
};
}

TSharedRef<SWidget> UPilotAppearanceDlg::WrapPreview(const TSharedRef<SWidget>& Preview,
    TFunction<bool()> CanInteract, TFunction<bool()> CanShapeBody,
    TFunction<void(FVector2D, bool)> OnDrag, TFunction<void(float)> OnZoom)
{
    return SNew(SPilotAppearancePreview, Preview, MoveTemp(CanInteract), MoveTemp(CanShapeBody),
        MoveTemp(OnDrag), MoveTemp(OnZoom));
}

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
