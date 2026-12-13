// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatNotificationSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Notifications/NeoStackNotificationService.h"
#include "UserPreferencesSubsystem.h"
#include "PropertyCustomizationHelpers.h"
#include "Sound/SoundBase.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatNotificationSettings"

namespace NeoStackNativeChat
{
class SNativeNotificationSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeNotificationSettings) {} SLATE_END_ARGS()
	void Construct(const FArguments&)
	{
		Preferences = UUserPreferencesSubsystem::Get();
		const auto& Design = FNativeChatDesign::Get();
		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		Content->AddSlot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("Notifications753a22", "Notifications"),
			LOCTEXT("ChooseHowUnrealAlertsYoue2ab49", "Choose how Unreal alerts you."))];
		const auto Section = [&Content, &Design](FText Title, TArray<TSharedRef<SWidget>> Rows)
		{
			Content->AddSlot().AutoHeight().Padding(0,Design.SectionGap,0,10)
			[SNew(STextBlock).Text(Title).Font(Design.SectionFont).ColorAndOpacity(Design.Text)];
			Content->AddSlot().AutoHeight()[MakeNativeDesignGroup(MoveTemp(Rows))];
		};
		Section(LOCTEXT("Delivery9631af", "Delivery"), {
			Toggle(LOCTEXT("OnlyWhenUnfocusedd41aba", "Only when unfocused"), LOCTEXT("AlertWhenYouSwitchAwayFromUnreal7d5b48", "Alert when you switch away from Unreal."), TEXT("onlyWhenUnfocused"), &UUserPreferencesSubsystem::bOnlyNotifyWhenUnfocused)
		});
		Section(LOCTEXT("TaskCompletione6ac09", "Task completion"), {
			Toggle(LOCTEXT("ShowNotifications9b35fd", "Show notifications"), LOCTEXT("ShowCompletedTasksInUnreal18ff25", "Show completed tasks in Unreal."), TEXT("notifyOnComplete"), &UUserPreferencesSubsystem::bNotifyOnTaskComplete),
			Toggle(LOCTEXT("TaskbarAttention348ded", "Taskbar attention"), LOCTEXT("HighlightUnrealWhenATaskFinishes460216", "Highlight Unreal when a task finishes."), TEXT("flashTaskbar"), &UUserPreferencesSubsystem::bFlashTaskbarOnComplete),
			Toggle(LOCTEXT("CompletionSound8cb7ed", "Completion sound"), LOCTEXT("PlayASoundWhenATaskFinishesdaf88f", "Play a sound when a task finishes."), TEXT("playSound"), &UUserPreferencesSubsystem::bPlayCompletionSound),
			Volume(LOCTEXT("CompletionVolume81c4a1", "Completion volume"), TEXT("soundVolume"), &UUserPreferencesSubsystem::CompletionSoundVolume),
			Sound(LOCTEXT("SuccessSound24baf1", "Success sound"), TEXT("completionSound"), &UUserPreferencesSubsystem::CompletionSound, &UUserPreferencesSubsystem::CompletionSoundVolume,
				TEXT("/Engine/EditorSounds/Notifications/CompileSuccess_Cue.CompileSuccess_Cue")),
			Sound(LOCTEXT("ErrorSoundcff81c", "Error sound"), TEXT("errorSound"), &UUserPreferencesSubsystem::ErrorSound, &UUserPreferencesSubsystem::CompletionSoundVolume,
				TEXT("/Engine/EditorSounds/Notifications/CompileFailed_Cue.CompileFailed_Cue"))
		});
		Section(LOCTEXT("PermissionRequestsf377fe", "Permission requests"), {
			Toggle(LOCTEXT("PermissionSoundd75ffb", "Permission sound"), LOCTEXT("PlayASoundWhenApprovalIsNeeded1812aa", "Play a sound when approval is needed."), TEXT("playPermissionSound"), &UUserPreferencesSubsystem::bPlayPermissionRequestSound),
			Volume(LOCTEXT("PermissionVolumeab410c", "Permission volume"), TEXT("permissionSoundVolume"), &UUserPreferencesSubsystem::PermissionRequestSoundVolume),
			Sound(LOCTEXT("PermissionSoundd75ffb", "Permission sound"), TEXT("permissionRequestSound"), &UUserPreferencesSubsystem::PermissionRequestSound, &UUserPreferencesSubsystem::PermissionRequestSoundVolume, TEXT(""))
		});
		Content->AddSlot().AutoHeight().Padding(0,Design.SectionGap,0,0)[MakeNativeDesignDetails(
			SNew(STextBlock).Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).AutoWrapText(true)
			.Text(LOCTEXT("PreferencesApplyAcrossProjectsLocalAlertsWorkEvenWhenTheChatPaneeba52d", "Preferences apply across projects. Local alerts work even when the chat panel is closed.\n\nClear success/error selections to use the editor's default sounds. Taskbar attention depends on your operating system.\n\nChoose a permission sound to enable playback. Repeated requests are limited to one sound every two seconds; resolved requests never play late. Preview ignores notification toggles.")),
			"NativeSettings.Notifications.Details")];
		FNativeDesignAction Reload;
		Reload.Label = LOCTEXT("ReloadSavedPreferences467530", "Reload saved preferences"); Reload.Tag = "NativeSettings.Notifications.Reload";
		Reload.OnClicked = FOnClicked::CreateSPLambda(this, [this]
		{
			FString Error; auto* Prefs = Preferences.Get(); const bool Loaded = Prefs && Prefs->LoadPreferencesChecked(Error);
			SetStatus(Loaded ? LOCTEXT("Loaded", "Preferences loaded.") : (Error.IsEmpty() ? LOCTEXT("Unavailable", "User preferences are unavailable.") : FText::FromString(Error))); return FReply::Handled();
		});
		Content->AddSlot().AutoHeight().Padding(0,Design.SectionGap,0,0).HAlign(HAlign_Left)[MakeNativeDesignAction(MoveTemp(Reload))];
		Content->AddSlot().AutoHeight().Padding(0,10,0,0)[SAssignNew(Status, STextBlock).Tag("NativeSettings.Notifications.Status").Font(Design.BodyFont).ColorAndOpacity(Design.Text).AutoWrapText(true)];
		ChildSlot[SNew(SScrollBox).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot()[Content]];
		if (auto* Prefs = Preferences.Get()) Changed = Prefs->OnPreferencesChanged.AddSP(this, &SNativeNotificationSettings::PreferencesChanged);
		SetStatus(Preferences.IsValid() ? LOCTEXT("Autosave", "Changes save automatically.") : LOCTEXT("Unavailable", "User preferences are unavailable."));
	}
	~SNativeNotificationSettings()
	{
		if (auto* Prefs = Preferences.Get()) Prefs->OnPreferencesChanged.Remove(Changed);
		NeoStackNotifications::CancelPreview(Preview); Wake.Stop();
	}
private:
	void PreferencesChanged() { Wake.Request(); }
	void SetStatus(FText Text) { Status->SetText(Text); Wake.Request(); }
	void Save(const FString& Key, const FString& Value)
	{
		FString Error; auto* Prefs = Preferences.Get();
		const bool Saved = Prefs && Prefs->SetNotificationPreferenceChecked(Key, Value, Error);
		SetStatus(Saved ? LOCTEXT("Saved", "Preference saved.") : (Error.IsEmpty() ? LOCTEXT("Unavailable", "User preferences are unavailable.") : FText::FromString(Error)));
	}
	TSharedRef<SWidget> Toggle(FText Label, FText Description, FString Key, bool UUserPreferencesSubsystem::* Member)
	{
		const TWeakPtr<SNativeNotificationSettings> Weak = SharedThis(this);
		FNativeDesignSwitch Args; Args.Label = Label;
		Args.Tag = FName(*(TEXT("NativeSettings.Notifications.Toggle.") + Key));
		Args.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->Preferences.IsValid(); });
		Args.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Weak, Member]
		{
			const auto Self = Weak.Pin(); const auto* P = Self ? Self->Preferences.Get() : nullptr;
			return P && P->*Member ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		});
		Args.OnChanged = FOnCheckStateChanged::CreateSPLambda(this, [this, Key](ECheckBoxState State) { Save(Key, State == ECheckBoxState::Checked ? TEXT("true") : TEXT("false")); });
		return MakeNativeDesignSettingRow(Label, Description, MakeNativeDesignSwitch(MoveTemp(Args)),
			ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal);
	}
	TSharedRef<SWidget> Volume(FText Label, FString Key, float UUserPreferencesSubsystem::* Member)
	{
		return MakeNativeDesignSettingRow(Label, LOCTEXT("VolumeFrom0To1009ee12a", "Volume from 0 to 100%."),
			SNew(SNumericEntryBox<float>).Tag(FName(*(TEXT("NativeSettings.Notifications.Volume.") + Key)))
			.Font(FNativeChatDesign::Get().BodyFont).MinDesiredValueWidth(64).MinValue(0).MaxValue(100).AllowSpin(false)
			.Value_Lambda([this, Member]() -> TOptional<float> { const auto* P = Preferences.Get(); return P ? TOptional<float>(P->*Member * 100) : TOptional<float>(); })
			.OnValueCommitted_Lambda([this, Key](float Value, ETextCommit::Type) { Save(Key, FString::SanitizeFloat(Value / 100)); }),
			ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal);
	}
	TSharedRef<SWidget> Sound(FText Label, FString Key, FSoftObjectPath UUserPreferencesSubsystem::* Member,
		float UUserPreferencesSubsystem::* VolumeMember, FString Fallback)
	{
		FNativeDesignAction Play;
		Play.Label = LOCTEXT("Previewf1fbb2", "Preview"); Play.ToolTip = FText::Format(LOCTEXT("PreviewSound", "Preview {Sound}"), FFormatNamedArguments{{TEXT("Sound"), Label}}); Play.Icon = ENativeDesignIcon::Play;
		Play.Tag = FName(*(TEXT("NativeSettings.Notifications.Preview.") + Key));
		Play.OnClicked = FOnClicked::CreateSPLambda(this, [this, Member, VolumeMember, Fallback]
		{
			const auto* P = Preferences.Get(); if (!P) return FReply::Handled();
			NeoStackNotifications::CancelPreview(Preview);
			FSoftObjectPath Path = P->*Member; if (!Path.IsValid()) Path = FSoftObjectPath(Fallback);
			SetStatus(LOCTEXT("LoadingPreview", "Loading sound preview…")); TWeakPtr<SNativeNotificationSettings> Weak = SharedThis(this);
			Preview = NeoStackNotifications::PreviewSound(Path, P->*VolumeMember, [Weak](bool Played, const FString& Error)
			{
				if (auto Self = Weak.Pin()) { Self->Preview.Invalidate(); Self->SetStatus(Played ? LOCTEXT("PreviewPlayed", "Preview played through editor audio.") : FText::FromString(Error)); }
			}); return FReply::Handled();
		});
		const auto& Design = FNativeChatDesign::Get();
		const auto Controls = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
		[MakeNativeDesignIconMenu(FText::Format(LOCTEXT("ChooseSound", "Choose {Sound}"), FFormatNamedArguments{{TEXT("Sound"), Label}}), ENativeDesignIcon::Search,
			FName(*(TEXT("NativeSettings.Notifications.Sound.") + Key)), FOnGetContent::CreateSPLambda(this, [this, Member, Key]
			{
				const TWeakPtr<SNativeNotificationSettings> Weak = SharedThis(this);
				return MakeNativeDesignCard(SNew(SBox).WidthOverride(260)
					[SNew(SObjectPropertyEntryBox).Tag(FName(*(TEXT("NativeSettings.Notifications.SoundEditor.") + Key)))
						.AllowedClass(USoundBase::StaticClass()).AllowClear(true).DisplayThumbnail(false)
						.ObjectPath_Lambda([Weak, Member] { const auto Self = Weak.Pin(); const auto* P = Self ? Self->Preferences.Get() : nullptr; return P ? (P->*Member).ToString() : FString(); })
						.OnObjectChanged_Lambda([Weak, Key](const FAssetData& Asset) { if (const auto Self = Weak.Pin()) Self->Save(Key, Asset.IsValid() ? Asset.GetSoftObjectPath().ToString() : FString()); })]);
			}))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0,0,0)
		[MakeNativeDesignAction(MoveTemp(Play), SNew(SBox).WidthOverride(Design.IconSize).HeightOverride(Design.IconSize)
			[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Play)).ColorAndOpacity(FSlateColor::UseForeground())])];
		return MakeNativeDesignSettingRow(Label,
			(Fallback.IsEmpty() ? LOCTEXT("ChooseAlert", "Choose an alert sound.") : LOCTEXT("DefaultAlert", "Uses the editor default when empty.")),
			Controls, ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal);
	}
	TWeakObjectPtr<UUserPreferencesSubsystem> Preferences; TSharedPtr<STextBlock> Status;
	FGuid Preview; FDelegateHandle Changed; FNativeSettingsWake Wake{*this};
};
TSharedRef<SWidget> BuildNativeNotificationSettings() { return SNew(SNativeNotificationSettings).Tag("NativeSettings.Content.Notifications"); }
}

#undef LOCTEXT_NAMESPACE
