#include "OrionAnimationMenu.h"
#include "Display/OrionEquipmentPanel.h"

#include "Animation/AnimSequence.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "GameFramework/PlayerController.h"
#include "SSWCharacterActor.h"
#include "StarshatterWarsCharacter.h"
#include "View/HUDView.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "OrionAnimationMenu"

namespace
{
    FSlateColor EmoteTextColor()
    {
        return FSlateColor(FLinearColor(HUDView::ConfiguredHUDColor()));
    }

    struct FWheelSlice
    {
        TSharedRef<SWidget> Content;
        FOnClicked Confirm;
        bool bEnabled = true;
    };

    class SOrionActionWheel : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SOrionActionWheel) : _SlicesPerRing(8) {}
            SLATE_ARGUMENT(TArray<FWheelSlice>, Slices)
            SLATE_ARGUMENT(int32, SlicesPerRing)
            SLATE_ARGUMENT(FText, Caption)
            SLATE_EVENT(FOnClicked, OnClose)
        SLATE_END_ARGS()

        void Construct(const FArguments& Args)
        {
            Slices = Args._Slices;
            OnClose = Args._OnClose;
            PerRing = Args._SlicesPerRing;
            const int32 Rings = FMath::Max(1, FMath::DivideAndRoundUp(Slices.Num(), PerRing));
            const float Diameter = 2.f * (CenterRadius + RingWidth * Rings);
            const auto Canvas = SNew(SConstraintCanvas);
            for (int32 Index = 0; Index < Slices.Num(); ++Index)
            {
                const int32 Ring = Index / PerRing;
                const double Angle = CenterAngle(Index);
                const double Radius = CenterRadius + (Ring + .5) * RingWidth;
                Canvas->AddSlot().Anchors(FAnchors(.5f, .5f)).Alignment(FVector2D(.5, .5))
                    .Offset(FMargin(float(Radius * FMath::Cos(Angle)), float(Radius * FMath::Sin(Angle)), 130.f, 44.f))
                    [SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
                        .Visibility(EVisibility::HitTestInvisible).IsEnabled(Slices[Index].bEnabled)
                        [Slices[Index].Content]];
            }
            Canvas->AddSlot().Anchors(FAnchors(.5f, .5f)).Alignment(FVector2D(.5, .5))
                .Offset(FMargin(0.f, 0.f, 136.f, 48.f))
                [SNew(STextBlock).Text(Args._Caption).Justification(ETextJustify::Center)
                    .Visibility(EVisibility::HitTestInvisible).ColorAndOpacity_Static(&EmoteTextColor)];
            ChildSlot [SNew(SBox).WidthOverride(Diameter).HeightOverride(Diameter)[Canvas]];
        }

        FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
        {
            const int32 Index = FindSlice(Geometry, Event.GetScreenSpacePosition());
            if (Hovered != Index)
            {
                Hovered = Index;
                Invalidate(EInvalidateWidgetReason::Paint);
            }
            return FReply::Handled();
        }

        void OnMouseLeave(const FPointerEvent& Event) override
        {
            SCompoundWidget::OnMouseLeave(Event);
            Hovered = INDEX_NONE;
            Invalidate(EInvalidateWidgetReason::Paint);
        }

        FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent& Event) override
        {
            return Event.GetEffectingButton() == EKeys::LeftMouseButton
                ? FReply::Handled().CaptureMouse(AsShared()) : FReply::Handled();
        }

        FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override
        {
            if (Event.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture())
            {
                const int32 Index = FindSlice(Geometry, Event.GetScreenSpacePosition());
                if (Slices.IsValidIndex(Index) && Slices[Index].bEnabled && Slices[Index].Confirm.IsBound())
                    Slices[Index].Confirm.Execute();
                else if (Index == INDEX_NONE && OnClose.IsBound())
                    OnClose.Execute();
            }
            return FReply::Handled().ReleaseMouseCapture();
        }

    protected:
        int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Cull,
            FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
        {
            const FSlateResourceHandle White = FSlateApplication::Get().GetRenderer()->GetResourceHandle(
                *FCoreStyle::Get().GetBrush("WhiteBrush"));
            const FVector2D Center = Geometry.GetLocalSize() * .5;
            const FLinearColor Hud(HUDView::ConfiguredHUDColor());
            PaintArc(Geometry, Elements, Layer, White, Center, 0., CenterRadius - 2., 0., UE_TWO_PI,
                FLinearColor(.022f, .043f, .06f, .97f));
            for (int32 Index = 0; Index < Slices.Num(); ++Index)
            {
                const int32 Ring = Index / PerRing;
                const double HalfAngle = UE_PI / InRing(Ring);
                const double Angle = CenterAngle(Index);
                const double Inner = CenterRadius + Ring * RingWidth;
                const double Outer = Inner + RingWidth - 3.0;
                const bool bHighlight = Index == Hovered && Slices[Index].bEnabled;
                const FLinearColor Color = bHighlight ? FLinearColor::LerpUsingHSV(
                    FLinearColor(.033f, .075f, .095f, .98f), Hud, .27f) : FLinearColor(.025f, .054f, .074f, .97f);
                PaintArc(Geometry, Elements, Layer, White, Center, Inner, Outer,
                    Angle - HalfAngle + .018, Angle + HalfAngle - .018, Color);
                PaintArc(Geometry, Elements, Layer + 1, White, Center, Outer - 2.0, Outer,
                    Angle - HalfAngle + .018, Angle + HalfAngle - .018,
                    FLinearColor(Hud.R, Hud.G, Hud.B, bHighlight ? 1.f : .32f));
            }
            return SCompoundWidget::OnPaint(Args, Geometry, Cull, Elements, Layer + 2, Style, bEnabled);
        }

    private:
        static constexpr float CenterRadius = 76.f;
        static constexpr float RingWidth = 136.f;
        TArray<FWheelSlice> Slices;
        FOnClicked OnClose;
        int32 PerRing = 8;
        int32 Hovered = INDEX_NONE;

        int32 InRing(int32 Ring) const { return FMath::Min(PerRing, Slices.Num() - Ring * PerRing); }
        double CenterAngle(int32 Index) const { return -UE_HALF_PI + UE_TWO_PI * (Index % PerRing) / InRing(Index / PerRing); }

        int32 FindSlice(const FGeometry& Geometry, const FVector2D& ScreenPosition) const
        {
            const FVector2D Delta = Geometry.AbsoluteToLocal(ScreenPosition) - Geometry.GetLocalSize() * .5;
            const double Radius = Delta.Size();
            if (Radius < CenterRadius)
                return INDEX_NONE;
            const int32 Ring = FMath::FloorToInt((Radius - CenterRadius) / RingWidth);
            const int32 Count = InRing(Ring);
            if (Count <= 0)
                return INDEX_NONE;
            const double Turn = (FMath::Atan2(Delta.Y, Delta.X) + UE_HALF_PI) / UE_TWO_PI;
            const int32 Slice = (FMath::RoundToInt(Turn * Count) + Count) % Count;
            return Ring * PerRing + Slice;
        }

        static void PaintArc(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
            const FSlateResourceHandle& Resource, const FVector2D& Center, double Inner, double Outer,
            double Start, double End, const FLinearColor& Color)
        {
            const int32 Steps = FMath::Max(3, FMath::CeilToInt((End - Start) * 13.));
            const FColor Tint = Color.ToFColorSRGB();
            TArray<FSlateVertex> Vertices;
            TArray<SlateIndex> Indices;
            for (int32 Step = 0; Step <= Steps; ++Step)
            {
                const double Angle = FMath::Lerp(Start, End, double(Step) / Steps);
                const FVector2D Direction(FMath::Cos(Angle), FMath::Sin(Angle));
                for (const double Radius : {Inner, Outer})
                    Vertices.Add(FSlateVertex::Make(Geometry.GetAccumulatedRenderTransform(),
                        FVector2f(Center + Direction * Radius), FVector2f(.5f, .5f), Tint));
                if (Step == Steps)
                    continue;
                const SlateIndex First = static_cast<SlateIndex>(Step * 2);
                Indices.Append({First, SlateIndex(First+1), SlateIndex(First+2),
                    SlateIndex(First+1), SlateIndex(First+3), SlateIndex(First+2)});
            }
            FSlateDrawElement::MakeCustomVerts(Elements, Layer, Resource, Vertices, Indices, nullptr, 0, 0);
        }
    };
}

void UOrionAnimationMenu::Open(bool bEquipment)
{
    APlayerController* Controller = GetOwningPlayer();
    if (!Controller || IsInViewport())
        return;

    bPreviousShowCursor = Controller->bShowMouseCursor;
    bEquipmentWheel = bEquipment;
    bOwnsInputMode = true;
    SetIsFocusable(true);
    AddToViewport(50);
    Controller->bShowMouseCursor = true;
    FInputModeUIOnly Mode;
    Mode.SetWidgetToFocus(TakeWidget());
    Controller->SetInputMode(Mode);
}

void UOrionAnimationMenu::Close()
{
    RemoveFromParent();
}

void UOrionAnimationMenu::NativeDestruct()
{
    if (bOwnsInputMode)
    {
        bOwnsInputMode = false;
        if (APlayerController* Controller = GetOwningPlayer())
        {
            Controller->bShowMouseCursor = bPreviousShowCursor;
            Controller->SetInputMode(FInputModeGameOnly());
        }
    }
    Super::NativeDestruct();
}

FReply UOrionAnimationMenu::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    if (Event.GetKey() == EKeys::Escape || Event.GetKey() == EKeys::Q || Event.GetKey() == EKeys::L || Event.GetKey() == EKeys::G)
    {
        if (Event.IsRepeat()) return FReply::Handled();
        const bool bOtherWheel = (Event.GetKey() == EKeys::G && !bEquipmentWheel) ||
            (Event.GetKey() == EKeys::L && bEquipmentWheel);
        auto* Pilot = Cast<AStarshatterWarsCharacter>(GetOwningPlayerPawn());
        if (bOtherWheel && Pilot)
            Pilot->ToggleOrionRadialMenu(!bEquipmentWheel);
        else
            Close();
        return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

TSharedRef<SWidget> UOrionAnimationMenu::RebuildWidget()
{
    struct FAction
    {
        FName Id;
        FText Label;
        const TCHAR* Clip;
        bool bSeated;
    };
    static const FAction Actions[] = {
        {TEXT("SittingTalking"), LOCTEXT("SittingTalking", "Talk while seated"), TEXT("MM_Orion_SittingTalking"), true},
        {TEXT("SittingClap"), LOCTEXT("SittingClap", "Clap while seated"), TEXT("MM_Orion_SittingClap"), true},
        {TEXT("HeadNod"), LOCTEXT("HeadNod", "Nod"), TEXT("MM_Orion_HeadNod"), false},
        {TEXT("ButtonPush"), LOCTEXT("ButtonPush", "Button push gesture"), TEXT("MM_Orion_ButtonPushing"), false},
        {TEXT("Salute"), LOCTEXT("Salute", "Salute"), TEXT("MM_Orion_Salute"), false},
    };
    auto* Character = Cast<ASSWCharacterActor>(GetOwningPlayerPawn());
    const bool bSeated = Character && Character->GetActivePoseAction() == TEXT("Sit");
    TArray<FWheelSlice> Segments;
    auto Host=SNew(SBox);
    const auto MakeLabel = [](const FText& Label, const TArray<TObjectPtr<UTexture2D>>& Frames,
        float FramesPerSecond, UTexture2D* Icon) -> TSharedRef<SWidget>
    {
        const auto Brushes = MakeShared<TArray<FSlateBrush>>();
        const auto AddFrame = [&Brushes](UTexture2D* Texture)
        {
            if (!Texture)
                return;
            FSlateBrush& Brush = Brushes->AddDefaulted_GetRef();
            Brush.DrawAs = ESlateBrushDrawType::Image;
            Brush.SetResourceObject(Texture);
        };
        for (UTexture2D* Frame : Frames)
            AddFrame(Frame);
        if (Brushes->IsEmpty())
            AddFrame(Icon);

        if (Brushes->IsEmpty())
            return SNew(STextBlock).Text(Label).ColorAndOpacity_Static(&EmoteTextColor);

        const double Start = FPlatformTime::Seconds();
        const float Rate = FMath::Clamp(FramesPerSecond, 1.f, 30.f);
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
            [
                SNew(SBox).WidthOverride(24.f).HeightOverride(24.f)
                [
                    SNew(SImage).Image_Lambda([Brushes, Start, Rate]() -> const FSlateBrush*
                    {
                        const double Frame = (FPlatformTime::Seconds() - Start) * Rate;
                        const int32 Index = static_cast<int32>(FMath::Fmod(Frame, static_cast<double>(Brushes->Num())));
                        return &(*Brushes)[Index];
                    })
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [ SNew(STextBlock).Text(Label).ColorAndOpacity_Static(&EmoteTextColor) ];
    };

    if (bEquipmentWheel)
    {
        if (const auto* Pilot = Cast<AStarshatterWarsCharacter>(Character))
        {
            const TWeakPtr<SBox> WeakHost=Host;
            Segments.Add({MakeLabel(LOCTEXT("Kit","Loadouts"),{},1.f,nullptr),
                FOnClicked::CreateWeakLambda(this,[this,WeakHost]()
                {
                    if (auto Box=WeakHost.Pin())
                        Box->SetContent(OrionEquipment::BuildPanel(Cast<AStarshatterWarsCharacter>(GetOwningPlayerPawn()),
                            [Weak=TWeakObjectPtr<UOrionAnimationMenu>(this)](){if(Weak.IsValid()) Weak->Close();}));
                    return FReply::Handled();
                }),true});
            for (const bool bWeapon : {true, false})
            {
                const FText Label = bWeapon ? LOCTEXT("Sidearm", "PPG sidearm") : LOCTEXT("CarryTool", "Service tool");
                Segments.Add({MakeLabel(Label, {}, 1.f, nullptr),
                    FOnClicked::CreateWeakLambda(this, [this, bWeapon]()
                    {
                        auto* LocalPilot = Cast<AStarshatterWarsCharacter>(GetOwningPlayerPawn());
                        if (LocalPilot && LocalPilot->ChooseOrionCarryItem(bWeapon))
                            Close();
                        return FReply::Handled();
                    }), !bWeapon || Pilot->CanCarryOrionSidearm()});
            }
        }
    }
    else if (Character && !Character->EmoteSlices.IsEmpty())
    {
        for (const FStarshatterEmoteSlice& Slice : Character->EmoteSlices)
        {
            if (Slice.Action.IsNone() || Slice.bSeated != bSeated)
                continue;

            const FStarshatterEmote* Emote = Character->Emotes.FindByPredicate([&Slice](const FStarshatterEmote& Item)
            {
                return Item.Id == Slice.Action;
            });
            if (Slice.Sequence.IsNull() && (!Emote || !Emote->Montage || bSeated))
                continue;

            const FText Label = !Slice.Label.IsEmpty() ? Slice.Label
                : Emote && !Emote->Label.IsEmpty() ? Emote->Label : FText::FromName(Slice.Action);
            Segments.Add({MakeLabel(Label, Slice.PreviewFrames, Slice.PreviewFramesPerSecond,
                Emote ? Emote->Icon.Get() : nullptr),
                FOnClicked::CreateWeakLambda(this,
                    [this, Action = Slice.Action, Sequence = Slice.Sequence, bSeated]()
                    {
                        auto* Pawn = Cast<ASSWCharacterActor>(GetOwningPlayerPawn());
                        if (Pawn && (Sequence.IsNull() ? Pawn->TryPlayEmote(Action)
                            : Pawn->TryPlayAnimationAction(Action, Sequence.LoadSynchronous(), bSeated)))
                            Close();
                        return FReply::Handled();
                    })});
        }
    }
    else
    {

        for (const FAction& Action : Actions)
        {
            if (Action.bSeated != bSeated)
                continue;
            Segments.Add({MakeLabel(Action.Label, {}, 1.f, nullptr),
                FOnClicked::CreateWeakLambda(this, [this, Action]()
                {
                    auto* Pawn = Cast<ASSWCharacterActor>(GetOwningPlayerPawn());
                    const FString ClipPath = FString::Printf(
                        TEXT("/Game/ThirdPerson/Animations/Orion/Pilots/%s.%s"), Action.Clip, Action.Clip);
                    auto* Clip = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(ClipPath)).LoadSynchronous();
                    if (Pawn && Pawn->TryPlayAnimationAction(Action.Id, Clip, Action.bSeated))
                        Close();
                    return FReply::Handled();
                })});
        }
        if (Character && !bSeated)
        {
            for (const FStarshatterEmote& Emote : Character->Emotes)
            {
                if (!Emote.Montage || Emote.Id.IsNone())
                    continue;
                Segments.Add({MakeLabel(Emote.Label, {}, 1.f, Emote.Icon),
                    FOnClicked::CreateWeakLambda(this, [this, Id = Emote.Id]()
                    {
                        if (auto* Pawn = Cast<ASSWCharacterActor>(GetOwningPlayerPawn()); Pawn && Pawn->TryPlayEmote(Id))
                            Close();
                        return FReply::Handled();
                    })});
            }
        }
    }

    const int32 ActionsPerRing = !bEquipmentWheel && Character ? FMath::Clamp(Character->EmoteSlicesPerRing, 3, 12) : 8;
    Host->SetContent(SNew(SOrionActionWheel).Slices(MoveTemp(Segments)).SlicesPerRing(ActionsPerRing)
            .Caption(bEquipmentWheel ? LOCTEXT("Equipment", "Weapons & tools") : LOCTEXT("Emotes", "Emotes"))
            .OnClose(FOnClicked::CreateWeakLambda(this, [this]()
            {
                Close();
                return FReply::Handled();
            })));
    return SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
        .HAlign(HAlign_Center).VAlign(VAlign_Center)[Host];
}

#undef LOCTEXT_NAMESPACE
