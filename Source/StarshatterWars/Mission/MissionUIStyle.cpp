/*
    Project Starshatter Wars
    Fractal Dev Studios

    SUBSYSTEM:    Mission UI
    FILE:         MissionUIStyle.cpp

    OVERVIEW
    ========
    Shared visual style helpers for mission screens.
*/

#include "MissionUIStyle.h"
#include "FlightPanelStyle.h"
#include "PlayerCharacter.h"
#include "Widgets/SToolTip.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Brushes/SlateNoResource.h"
#include "Brushes/SlateColorBrush.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/GameInstance.h"
#include "StarshatterUIStyleSubsystem.h"
#include "Components/Button.h"
#include "Components/Border.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
FSlateBrush MakePanelBrush(const FLinearColor& Tint)
{
    static const TStrongObjectPtr<UTexture2D> Panel(LoadObject<UTexture2D>(nullptr,
        TEXT("/Game/UI/Marakan/TiltedPanel.TiltedPanel")));
    if (!Panel.IsValid())
        return FSlateColorBrush(Tint);

    FSlateBrush Brush;
    Brush.SetResourceObject(Panel.Get());
    Brush.DrawAs = ESlateBrushDrawType::Box;
    Brush.ImageSize = FVector2D(128.0, 128.0);
    Brush.Margin = FMargin(.25f);
    Brush.TintColor = FSlateColor(Tint);
    return Brush;
}
}

bool FlightPanelStyle::IsMarakan()
{
    const auto* Pilot = PlayerCharacter::GetCurrentPlayer();
    return Pilot && Pilot->GetEmpire() == EEMPIRE_NAME::Marakan;
}

const FSlateBrush& FlightPanelStyle::Glass()
{
    static const auto Alliance = MakePanelBrush(FLinearColor(.012f, .024f, .038f, .82f));
    static const auto Marakan = MakePanelBrush(FLinearColor(.082f, .030f, .025f, .93f));
    return IsMarakan() ? Marakan : Alliance;
}

const FSlateBrush& FlightPanelStyle::Window()
{
    static const auto Alliance = MakePanelBrush(FLinearColor(.035f, .051f, .069f, 1.f));
    static const auto Marakan = MakePanelBrush(FLinearColor(.099f, .040f, .027f, 1.f));
    return IsMarakan() ? Marakan : Alliance;
}

const FSlateBrush& FlightPanelStyle::TitleBar()
{
    static const auto Alliance = MakePanelBrush(FLinearColor(.045f, .088f, .125f, 1.f));
    static const auto Marakan = MakePanelBrush(FLinearColor(.28f, .067f, .045f, 1.f));
    return IsMarakan() ? Marakan : Alliance;
}

namespace MissionUIStyle
{
    TSharedRef<IToolTip> MakeToolTip(TAttribute<FText> Text)
    {
        return SNew(SToolTip).Font(GetLimerickFont(12)).TextMargin(FMargin(10,7))
            .Text_Lambda([Text=MoveTemp(Text)](){return Text.Get(FText::GetEmpty()).ToUpper();});
    }

    void SetToolTip(UWidget* Widget, const FText& Text)
    {
        if (!Widget) return;
        if (Text.IsEmpty())
        {
            Widget->SetToolTip(nullptr);
            Widget->SetToolTipText(FText::GetEmpty());
            return;
        }

        const FText Uppercase = Text.ToUpper();
        Widget->SetToolTipText(Uppercase);
        auto* Content = NewObject<UTextBlock>(Widget);
        Content->SetText(Uppercase);
        Content->SetFont(GetLimerickFont(12));
        Content->SetColorAndOpacity(FSlateColor(FLinearColor::White));
        Content->SetWrapTextAt(420.f);
        auto* Border = NewObject<UBorder>(Widget);
        Border->SetBrushColor(PanelBG.CopyWithNewOpacity(1.f));
        Border->SetPadding(FMargin(10,7));
        Border->SetContent(Content);
        Widget->SetToolTip(Border);
    }

    const FTableRowStyle& FlightTableRowStyle()
    {
        const auto Style = [](const FLinearColor& SelectedTint, const FLinearColor& HoverTint)
        {
            FTableRowStyle Row = FCoreStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row");
            const FSlateColorBrush Selected(SelectedTint);
            const FSlateColorBrush Hovered(HoverTint);
            Row.SetActiveBrush(Selected).SetInactiveBrush(Selected)
                .SetActiveHoveredBrush(Hovered).SetInactiveHoveredBrush(Hovered);
            return Row;
        };
        static const auto Alliance = Style(RowSelectedBG, FLinearColor(.20f, .34f, .56f));
        static const auto Marakan = Style(FLinearColor(.28f, .08f, .052f), FLinearColor(.42f, .16f, .086f));
        return FlightPanelStyle::IsMarakan() ? Marakan : Alliance;
    }

    TSharedRef<SWidget> MakeDataPane(TSharedRef<SWidget> Content, FMargin Padding)
    {
        return SNew(SBorder).Padding(Padding)
            .BorderImage_Lambda([] { return &FlightPanelStyle::Window(); })
            [Content];
    }


    const FSliderStyle& OptionsSliderStyle()
    {
        static const FSliderStyle Style = []()
        {
            FSliderStyle Result = FCoreStyle::Get().GetWidgetStyle<FSliderStyle>("Slider");
            FSlateRoundedBoxBrush Thumb(FLinearColor(.83f, .94f, 1.f), 3.f);
            Thumb.ImageSize = FVector2f(20.f, 18.f);
            const FSlateNoResource Empty;
            return Result.SetNormalThumbImage(Thumb).SetHoveredThumbImage(Thumb).SetDisabledThumbImage(Thumb)
                .SetNormalBarImage(Empty).SetHoveredBarImage(Empty).SetDisabledBarImage(Empty);
        }();
        return Style;
    }

    const FSliderStyle& StandaloneSliderStyle()
    {
        static const FSliderStyle Style=[]()
        {
            FSliderStyle Result=OptionsSliderStyle();
            const FSlateRoundedBoxBrush Bar(FLinearColor::White,4.f);
            return Result.SetNormalBarImage(Bar).SetHoveredBarImage(Bar).SetDisabledBarImage(Bar).SetBarThickness(8.f);
        }();
        return Style;
    }

    TSharedRef<SWidget> MakeOptionsSliderTrack(TSharedRef<SWidget> Slider, TAttribute<float> Value)
    {
        static const FProgressBarStyle Track = FProgressBarStyle()
            .SetBackgroundImage(FSlateRoundedBoxBrush(FLinearColor(.06f, .12f, .18f), 4.f))
            .SetFillImage(FSlateRoundedBoxBrush(FLinearColor(.14f, .8f, .95f), 4.f));

        return SNew(SOverlay)
            + SOverlay::Slot().VAlign(VAlign_Center).Padding(10, 0)
            [
                SNew(SBox).HeightOverride(8).Visibility(EVisibility::HitTestInvisible)
                [
                    SNew(SProgressBar).Style(&Track).Percent_Lambda([Value]() -> TOptional<float> { return Value.Get(); }).BorderPadding(FVector2D::ZeroVector)
                    .FillColorAndOpacity(FLinearColor::White).BarFillStyle(EProgressBarFillStyle::Mask)
                ]
            ]
            + SOverlay::Slot()[Slider];
    }

    UTexture2D* LoadCampaignArt(int32 CampaignId)
    {
        static const TCHAR* Assets[] = {
            TEXT("main"), TEXT("main"), TEXT("01-Campaign-Start"),
            TEXT("01-Campaign-Start"), TEXT("01-Operation-Nightfall")
        };
        if (CampaignId < 1 || CampaignId > UE_ARRAY_COUNT(Assets)) return nullptr;
        const TCHAR* Asset = Assets[CampaignId - 1];
        const FString Path = FString::Printf(TEXT("/Game/UI/Campaigns/%02d/%s.%s"), CampaignId, Asset, Asset);
        return LoadObject<UTexture2D>(nullptr, *Path);
    }

    void ApplyMenuButtonStyle(UButton* Button, UGameInstance* GameInstance)
    {
        if (Button && GameInstance)
            if (auto* Style = GameInstance->GetSubsystem<UStarshatterUIStyleSubsystem>())
                Style->ApplyMenuButtonStyle(Button);
    }

    void ApplyActionButtonStyle(UButton* Button, const TCHAR* Color)
    {
        if (!Button) return;
        FButtonStyle Style = Button->GetStyle();
        auto Brush = [Color](const TCHAR* State)
        {
            FSlateBrush Result;
            const FString Path = FString::Printf(TEXT("/Game/SciFiUIComponents/Textures/Button/T_Btn01%s_%s.T_Btn01%s_%s"), Color, State, Color, State);
            if (UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Path))
            {
                Result.SetResourceObject(Texture);
                Result.DrawAs = ESlateBrushDrawType::Image;
                Result.ImageSize = FVector2D(64.f, 64.f);
            }
            return Result;
        };
        Style.Normal = Brush(TEXT("n"));
        Style.Hovered = Brush(TEXT("p"));
        Style.Pressed = Style.Hovered;
        Style.Disabled = Style.Normal;
        Style.Disabled.TintColor = FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.35f));
        Button->SetStyle(Style);
        Button->SetBackgroundColor(FLinearColor::White);
        Button->SetColorAndOpacity(FLinearColor::White);
        TFunction<void(UWidget*)> StyleCaption = [&](UWidget* Widget)
        {
            if (UTextBlock* Text = Cast<UTextBlock>(Widget))
            {
                Text->SetColorAndOpacity(FSlateColor(FLinearColor::White));
                Text->SetFont(GetHeaderFont(16));
            }
            if (UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
                for (UWidget* Child : Panel->GetAllChildren()) StyleCaption(Child);
        };
        StyleCaption(Button->GetContent());
    }

    void SetActionIcon(UImage* Image, const TCHAR* TexturePath, const FLinearColor& Color)
    {
        if (!Image) return;
        UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, TexturePath);
        UMaterialInterface* Mask = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/UI/Materials/M_UIIconAlpha.M_UIIconAlpha"));
        if (Texture && Mask)
        {
            UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Mask, Image);
            Instance->SetTextureParameterValue(TEXT("IconTexture"), Texture);
            Image->SetBrushFromMaterial(Instance);
        }
        else if (Texture) Image->SetBrushFromTexture(Texture, true);
        Image->SetColorAndOpacity(Color);
        Image->SetVisibility(ESlateVisibility::HitTestInvisible);
    }

    const FLinearColor HeaderBG = FLinearColor(0.08f, 0.08f, 0.08f, 1.0f);
    const FLinearColor HeaderTopLine = FLinearColor(0.35f, 0.40f, 0.50f, 1.0f);
    const FLinearColor HeaderBottomLine = FLinearColor(0.05f, 0.05f, 0.05f, 1.0f);
    const FLinearColor HeaderText = FLinearColor(0.85f, 0.87f, 0.90f, 1.0f);

    const FLinearColor PanelBG = FLinearColor(0.06f, 0.07f, 0.08f, 0.95f);

    const FLinearColor RowBG = FLinearColor(0.04f, 0.04f, 0.05f, 1.0f);
    const FLinearColor RowText = FLinearColor::White;
    const FLinearColor RowSelected = FLinearColor(0.65f, 0.65f, 0.35f, 0.35f);

    const FLinearColor InfoLabelText = FLinearColor(0.80f, 0.82f, 0.85f, 1.0f);
    const FLinearColor InfoValueText = FLinearColor(0.92f, 0.94f, 0.97f, 1.0f);

    const FLinearColor RowSelectedBG = FLinearColor(0.15f, 0.25f, 0.45f, 1.f);

    const FLinearColor ComboBG = FLinearColor(0.07f, 0.08f, 0.10f, 1.0f);
    const FLinearColor ComboHoverBG = FLinearColor(0.14f, 0.18f, 0.24f, 1.0f);
    const FLinearColor ComboPressedBG = FLinearColor(0.35f, 0.35f, 0.18f, 1.0f);
    const FLinearColor ComboText = FLinearColor(0.95f, 0.95f, 0.95f, 1.0f);
    const FLinearColor ComboMenuBG = FLinearColor(0.05f, 0.06f, 0.08f, 1.0f);
    const FLinearColor ComboItemBG = FLinearColor(0.08f, 0.09f, 0.11f, 1.0f);
    const FLinearColor ComboItemHoverBG = FLinearColor(0.18f, 0.22f, 0.30f, 1.0f);
    const FLinearColor ComboItemSelectedBG = FLinearColor(0.42f, 0.42f, 0.18f, 1.0f);

    const FLinearColor DropdownHoverBG = FLinearColor(0.15f, 0.25f, 0.35f, 1.f);

    const FLinearColor SSWHeaderBG = FLinearColor(0.08f, 0.10f, 0.14f, 1.0f);

    const TCHAR* GetSerpentineFontPath()
    {
        return TEXT("/Game/Font/SERPNTB_Font.SERPNTB_Font");
    }

    const TCHAR* GetLimerickFontPath()
    {
        return TEXT("/Game/Font/Limerick-Serial_Bold_Font.Limerick-Serial_Bold_Font");
    }

    static UObject* GetCachedFontObject(const TCHAR* Path)
    {
        static TMap<FString, TStrongObjectPtr<UObject>> Cache;

        const FString Key(Path);

        if (const auto* Found = Cache.Find(Key))
        {
            return Found->Get();
        }

        UObject* FontObj = LoadObject<UObject>(nullptr, Path);

        if (FontObj)
        {
            Cache.Add(Key, TStrongObjectPtr<UObject>(FontObj));
        }

        return FontObj;
    }

    FSlateFontInfo GetSerpentineFont(int32 Size)
    {
        FSlateFontInfo FontInfo;
        FontInfo.FontObject = GetCachedFontObject(GetSerpentineFontPath());
        FontInfo.Size = Size;
        FontInfo.TypefaceFontName = NAME_None;
        return FontInfo;
    }

    FSlateFontInfo GetLimerickFont(int32 Size)
    {
        FSlateFontInfo FontInfo;
        FontInfo.FontObject = GetCachedFontObject(GetLimerickFontPath());
        FontInfo.Size = Size;
        FontInfo.TypefaceFontName = FName(TEXT("Default"));
        return FontInfo;
    }

    FSlateFontInfo GetCaptionFont(int32 Size)
    {
        FSlateFontInfo Font = GetLimerickFont(Size);
        Font.LetterSpacing = 24;
        return Font;
    }

    FSlateFontInfo GetHeaderFont(int32 Size)
    {
        return GetSerpentineFont(Size);
    }

    FSlateFontInfo GetRowFont(int32 Size)
    {
        return GetLimerickFont(Size);
    }

    FSlateFontInfo GetInfoLabelFont(int32 Size)
    {
        return GetLimerickFont(Size);
    }

    FSlateFontInfo GetInfoValueFont(int32 Size)
    {
        return GetLimerickFont(Size);
    }

    FSlateFontInfo GetTableRowFont()
    {
        return GetLimerickFont(16);
    }
}
