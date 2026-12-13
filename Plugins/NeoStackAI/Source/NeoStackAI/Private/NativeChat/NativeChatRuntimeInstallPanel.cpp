// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatRuntimeInstall.h"

#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatMeter.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatRuntimeInstallPanel"

namespace NeoStackNativeChat
{
namespace
{
/** The install step itself. It holds no state of its own: every frame of it
 *  is FNativeRuntimeInstallService::View(), so the chat page and any other
 *  surface can never disagree about what is happening. */
class SNativeRuntimeInstallPanel final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeRuntimeInstallPanel) {}
		SLATE_EVENT(FSimpleDelegate, OnOpenSettings)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		OpenSettings = Args._OnOpenSettings;
		const auto& D = FNativeChatDesign::Get();
		auto Copy = [&D](TSharedPtr<STextBlock>& Out, FName WidgetTag, const FSlateFontInfo& Font, const FSlateColor& Color)
		{
			return SAssignNew(Out, STextBlock).Tag(WidgetTag).Font(Font).ColorAndOpacity(Color)
				.AutoWrapText(true).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
		};

		FNativeDesignAction Primary;
		Primary.Label = LOCTEXT("PrimaryAccessible3c5d7e", "Install the NeoStack runtime");
		Primary.Emphasis = ENativeDesignEmphasis::Primary;
		Primary.Tag = "NativeChat.RuntimeInstall.Primary";
		Primary.OnClicked = FOnClicked::CreateSP(this, &SNativeRuntimeInstallPanel::OnPrimary);
		PrimaryButton = MakeNativeDesignAction(MoveTemp(Primary), SAssignNew(PrimaryText, STextBlock).Font(D.LabelFont));

		FNativeDesignAction Cancel;
		Cancel.Label = LOCTEXT("CancelInstall8f21b4", "Cancel");
		Cancel.Emphasis = ENativeDesignEmphasis::Secondary;
		Cancel.Tag = "NativeChat.RuntimeInstall.Cancel";
		Cancel.OnClicked = FOnClicked::CreateSP(this, &SNativeRuntimeInstallPanel::OnCancel);
		CancelButton = MakeNativeDesignAction(MoveTemp(Cancel));

		FNativeDesignAction Settings;
		Settings.Label = LOCTEXT("OpenSettingsd6a093", "Open settings");
		Settings.ToolTip = Settings.Label;
		Settings.Emphasis = ENativeDesignEmphasis::Quiet;
		Settings.Icon = ENativeDesignIcon::Settings;
		Settings.Tag = "NativeChat.RuntimeInstall.Settings";
		Settings.OnClicked = FOnClicked::CreateSP(this, &SNativeRuntimeInstallPanel::OnSettings);
		SettingsButton = MakeNativeDesignAction(MoveTemp(Settings));

		Meter = BuildNativeMeterBar(6.f);
		ChildSlot
		[
			SNew(SScrollBox).Tag("NativeChat.RuntimeInstall")
			+ SScrollBox::Slot().HAlign(HAlign_Center).Padding(20)
			[
				SNew(SBox).MaxDesiredWidth(FNativeChatDesign::JourneyWidth)
				[
					MakeNativeDesignCard(
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[Copy(TitleText, "NativeChat.RuntimeInstall.Title", D.SectionFont, D.Text)]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, FNativeChatDesign::HeadingGap, 0, 0)
						[Copy(BodyText, "NativeChat.RuntimeInstall.Body", D.BodyFont, D.MutedText)]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, FNativeChatDesign::SettingRowGap, 0, 0)
						[SAssignNew(MeterBox, SBox).Tag("NativeChat.RuntimeInstall.Progress")[Meter.ToSharedRef()]]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, FNativeChatDesign::SettingRowGap, 0, 0)
						[Copy(DetailText, "NativeChat.RuntimeInstall.Detail", D.BodyFont, D.Text)]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, FNativeChatDesign::CardPadding, 0, 0)
						[MakeNativeDesignActionGroup(PrimaryButton.ToSharedRef(), CancelButton.ToSharedRef(), SNullWidget::NullWidget)]
						// A row of its own: beside the primary action its label is
						// cut off in a 320 px dock, and sooner in longer languages.
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, FNativeChatDesign::HeadingGap, 0, 0)
						[SettingsButton.ToSharedRef()])
				]
			]
		];
		Subscription = FNativeRuntimeInstallService::Get().OnChanged().AddSP(this, &SNativeRuntimeInstallPanel::UpdateView);
		UpdateView();
	}

	~SNativeRuntimeInstallPanel()
	{
		FNativeRuntimeInstallService::Get().OnChanged().Remove(Subscription);
	}

private:
	void UpdateView()
	{
		const FNativeRuntimeInstallView& View = FNativeRuntimeInstallService::Get().View();
		TitleText->SetText(View.Title);
		BodyText->SetText(View.Body);
		DetailText->SetText(View.Detail);
		DetailText->SetVisibility(View.Detail.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		// A failure reads as one; progress and "checking" do not.
		DetailText->SetColorAndOpacity(View.Gate == ENativeRuntimeGate::Failed
			? FSlateColor(FNativeChatStyle::Reject()) : FNativeChatDesign::Get().Text);
		PrimaryText->SetText(View.PrimaryLabel);
		PrimaryButton->SetVisibility(View.PrimaryLabel.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		PrimaryButton->SetAccessibleBehavior(EAccessibleBehavior::Custom, View.PrimaryLabel);
		CancelButton->SetVisibility(View.Gate == ENativeRuntimeGate::Installing ? EVisibility::Visible : EVisibility::Collapsed);
		CancelButton->SetEnabled(View.bCanCancel);
		// Always within reach: sign-in and the path override live there.
		SettingsButton->SetVisibility(OpenSettings.IsBound() ? EVisibility::Visible : EVisibility::Collapsed);
		MeterBox->SetVisibility(View.Gate == ENativeRuntimeGate::Installing ? EVisibility::Visible : EVisibility::Collapsed);
		SetNativeMeter(Meter.ToSharedRef(), View.Fraction, FNativeChatStyle::Working());
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	FReply OnPrimary()
	{
		FNativeRuntimeInstallService::Get().BeginInstall();
		return FReply::Handled();
	}
	FReply OnCancel()
	{
		FNativeRuntimeInstallService::Get().CancelInstall();
		return FReply::Handled();
	}
	FReply OnSettings()
	{
		// Foreign code may replace this view; keep it alive across the call.
		const auto KeepAlive = SharedThis(this);
		OpenSettings.ExecuteIfBound();
		return FReply::Handled();
	}

	FSimpleDelegate OpenSettings;
	FDelegateHandle Subscription;
	TSharedPtr<STextBlock> TitleText, BodyText, DetailText, PrimaryText;
	TSharedPtr<SButton> PrimaryButton, CancelButton, SettingsButton;
	TSharedPtr<SBox> MeterBox;
	TSharedPtr<SWidget> Meter;
};
}

TSharedRef<SWidget> BuildNativeRuntimeInstallPanel(FSimpleDelegate OnOpenSettings)
{
	return SNew(SNativeRuntimeInstallPanel).OnOpenSettings(MoveTemp(OnOpenSettings));
}
}

#undef LOCTEXT_NAMESPACE
