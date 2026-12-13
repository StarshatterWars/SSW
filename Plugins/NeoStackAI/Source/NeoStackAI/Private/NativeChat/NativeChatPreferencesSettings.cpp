// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPreferencesSettings.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "NativeChat/NativeChatLocalization.h"
#include "NativeChat/NativeChatOptionPicker.h"
#include "Widgets/Input/SComboButton.h"
#include "ACPSettings.h"
#include "ISettingsModule.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatFirstUseLayout.h"
#include "NativeChat/NativeSettingsWake.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatPreferencesSettings"

namespace NeoStackNativeChat
{
namespace PreferencesSettingsPrivate
{
constexpr const TCHAR* Section = TEXT("NeoStack.NativeChat");
bool ReadBool(const FConfigFile& File, const TCHAR* Key, bool& Value, FString& Error)
{
	FString Encoded;
	if (!File.GetString(Section, Key, Encoded)) return true;
	Encoded.TrimStartAndEndInline();
	if (Encoded.Equals(TEXT("True"), ESearchCase::IgnoreCase) || Encoded == TEXT("1")) Value = true;
	else if (Encoded.Equals(TEXT("False"), ESearchCase::IgnoreCase) || Encoded == TEXT("0")) Value = false;
	else { Error = FText::Format(LOCTEXT("InvalidSavedPreference", "Saved {Preference} preference is invalid. Nothing was changed."), FFormatNamedArguments{{TEXT("Preference"), FText::FromString(Key)}}).ToString(); return false; }
	return true;
}
bool ReadSize(const FConfigFile& File, const TCHAR* Key, int32 Minimum, int32 Maximum, int32& Value, FString& Error)
{
	FString Encoded;
	if (!File.GetString(Section, Key, Encoded)) return true;
	Encoded.TrimStartAndEndInline();
	int32 Parsed = 0;
	bool bDigits = !Encoded.IsEmpty();
	for (TCHAR Character : Encoded) bDigits &= Character >= TEXT('0') && Character <= TEXT('9');
	if (!bDigits || !LexTryParseString(Parsed, *Encoded) || Parsed < Minimum || Parsed > Maximum)
	{ Error = FText::Format(LOCTEXT("InvalidSavedTextSize", "Saved {Preference} must be a whole number from {Minimum} to {Maximum}. Nothing was changed."), FFormatNamedArguments{{TEXT("Preference"), FText::FromString(Key)}, {TEXT("Minimum"), Minimum}, {TEXT("Maximum"), Maximum}}).ToString(); return false; }
	Value = Parsed; return true;
}
bool ReadSizes(const FConfigFile& File, FNativeChatPreferences& Values, FString& Error)
{
	return ReadSize(File, TEXT("ReadingTextSize"), 9, 12, Values.ReadingTextSize, Error)
		&& ReadSize(File, TEXT("CodeTextSize"), 8, 11, Values.CodeTextSize, Error);
}
}
FOnNativeChatPreferencesChanged& OnNativeChatPreferencesChanged()
{
	static FOnNativeChatPreferencesChanged Event; return Event;
}
bool LoadNativeChatPreferences(FNativeChatPreferences& Out, FString& Error, const FString& OverridePath)
{
	using namespace PreferencesSettingsPrivate;
	check(IsInGameThread()); Error.Reset();
	FConfigFile File;
	const bool bExplicit = !OverridePath.IsEmpty();
	// An explicit test path is strict: the file is the only source and any
	// problem fails the load. Production never disables the panel over a file:
	// the in-memory layer (published from NeoStack's own store at startup and
	// on every save) is the truth, and a store problem is reported as a notice.
	FString ReadError;
	const bool bRead = ReadNativePreferenceIni(bExplicit ? OverridePath : GetNativeUserPreferencePath(), File, ReadError);
	if (!bRead && bExplicit) { Error = ReadError; return false; }
	FNativeChatPreferences Next;
	if (!bExplicit && GConfig)
	{
		GConfig->GetBool(Section, TEXT("EnterToSend"), Next.bEnterToSend, GEditorPerProjectIni);
		GConfig->GetBool(Section, TEXT("ShowHistory"), Next.bShowHistory, GEditorPerProjectIni);
		GConfig->GetBool(Section, TEXT("ShowStudio"), Next.bShowStudio, GEditorPerProjectIni);
		GConfig->GetBool(Section, TEXT("ShowTerminal"), Next.bShowTerminal, GEditorPerProjectIni);
		int32 Size = 0;
		if (GConfig->GetInt(Section, TEXT("ReadingTextSize"), Size, GEditorPerProjectIni) && Size >= 9 && Size <= 12) Next.ReadingTextSize = Size;
		if (GConfig->GetInt(Section, TEXT("CodeTextSize"), Size, GEditorPerProjectIni) && Size >= 8 && Size <= 11) Next.CodeTextSize = Size;
	}
	if (!bRead) { Out = Next; Error = ReadError; return true; }
	FNativeChatPreferences Stored = Next; FString StoreError;
	if (!ReadBool(File, TEXT("EnterToSend"), Stored.bEnterToSend, StoreError) || !ReadBool(File, TEXT("ShowHistory"), Stored.bShowHistory, StoreError)
		|| !ReadBool(File, TEXT("ShowStudio"), Stored.bShowStudio, StoreError) || !ReadBool(File, TEXT("ShowTerminal"), Stored.bShowTerminal, StoreError)
		|| !ReadSizes(File, Stored, StoreError))
	{
		if (bExplicit) { Error = StoreError; return false; }
		Out = Next; Error = StoreError; return true;
	}
	Out = Stored; return true;
}
bool SetNativeChatPreferenceChecked(ENativeChatPreference Preference, bool Value, FString& Error, const FString& OverridePath)
{
	using namespace PreferencesSettingsPrivate;
	check(IsInGameThread()); Error.Reset(); const TCHAR* Key = nullptr;
	switch (Preference)
	{
	case ENativeChatPreference::EnterToSend: Key = TEXT("EnterToSend"); break;
	case ENativeChatPreference::ShowHistory: Key = TEXT("ShowHistory"); break;
	case ENativeChatPreference::ShowStudio: Key = TEXT("ShowStudio"); break;
	case ENativeChatPreference::ShowTerminal: Key = TEXT("ShowTerminal"); break;
	default: Error = LOCTEXT("UnknownChatPreference3a368d", "Unknown chat preference.").ToString(); return false;
	}
	const FString Path = OverridePath.IsEmpty() ? GetNativeUserPreferencePath() : OverridePath;
	{
		// Share the existing integration writer's lock: both mutate this generated
		// INI. Merge the latest file and change exactly one key, never a stale snapshot.
		FSystemWideCriticalSection Lock(TEXT("NeoStackIntegrationOverrides"), FTimespan::Zero());
		if (!Lock.IsValid()) { Error = LOCTEXT("AnotherEditorIsSavingProjectPreferencesRetryShortly4ac6a6", "Another editor is saving project preferences. Retry shortly.").ToString(); return false; }
		FConfigFile File;
		if (!ReadNativePreferenceIni(Path, File, Error)) return false;
		bool Existing = false;
		if (!ReadBool(File, TEXT("EnterToSend"), Existing, Error) || !ReadBool(File, TEXT("ShowHistory"), Existing, Error)) return false;
		FNativeChatPreferences ExistingSizes;
		if (!ReadSizes(File, ExistingSizes, Error)) return false;
		File.SetString(Section, Key, Value ? TEXT("True") : TEXT("False"));
		FString Contents; File.WriteToString(Contents, Path);
		if (FTCHARToUTF8(*Contents).Length() > MaxNativePreferenceBytes) { Error = LOCTEXT("ProjectPreferencesExceedTheSupported1MibLimitNothingWasCfe1952", "Project preferences exceed the supported 1 MiB limit. Nothing was changed.").ToString(); return false; }
		if (!NeoStackSettingsPersistence::WriteChecked(Path, Contents, Error)) return false;
	}

	if (OverridePath.IsEmpty())
	{
		if (GConfig) GConfig->SetBool(Section, Key, Value, GEditorPerProjectIni);
		OnNativeChatPreferencesChanged().Broadcast();
	}
	return true;
}

bool SetNativeChatTextSizesChecked(int32 ReadingSize, int32 CodeSize, FString& Error, const FString& OverridePath)
{
	using namespace PreferencesSettingsPrivate;
	check(IsInGameThread()); Error.Reset();
	if (ReadingSize < 9 || ReadingSize > 12 || CodeSize < 8 || CodeSize > 11)
	{ Error = LOCTEXT("ReadingSizeMustBe912PointsAndCodeSize811Pointsa5353e", "Reading size must be 9–12 points and code size 8–11 points.").ToString(); return false; }
	const FString Path = OverridePath.IsEmpty() ? GetNativeUserPreferencePath() : OverridePath;
	{
		FSystemWideCriticalSection Lock(TEXT("NeoStackIntegrationOverrides"), FTimespan::Zero());
		if (!Lock.IsValid()) { Error = LOCTEXT("AnotherEditorIsSavingProjectPreferencesRetryShortly4ac6a6", "Another editor is saving project preferences. Retry shortly.").ToString(); return false; }
		FConfigFile File;
		if (!ReadNativePreferenceIni(Path, File, Error)) return false;
		bool Existing = false; FNativeChatPreferences ExistingSizes;
		if (!ReadBool(File, TEXT("EnterToSend"), Existing, Error) || !ReadBool(File, TEXT("ShowHistory"), Existing, Error)
			|| !ReadSizes(File, ExistingSizes, Error)) return false;
		File.SetString(Section, TEXT("ReadingTextSize"), *FString::FromInt(ReadingSize));
		File.SetString(Section, TEXT("CodeTextSize"), *FString::FromInt(CodeSize));
		FString Contents; File.WriteToString(Contents, Path);
		if (FTCHARToUTF8(*Contents).Length() > MaxNativePreferenceBytes) { Error = LOCTEXT("ProjectPreferencesExceedTheSupported1MibLimitNothingWasCfe1952", "Project preferences exceed the supported 1 MiB limit. Nothing was changed.").ToString(); return false; }
		if (!NeoStackSettingsPersistence::WriteChecked(Path, Contents, Error)) return false;
	}
	if (OverridePath.IsEmpty())
	{
		if (GConfig)
		{
			GConfig->SetInt(Section, TEXT("ReadingTextSize"), ReadingSize, GEditorPerProjectIni);
			GConfig->SetInt(Section, TEXT("CodeTextSize"), CodeSize, GEditorPerProjectIni);
		}
		OnNativeChatPreferencesChanged().Broadcast();
	}
	return true;
}

class SNativePreferencesSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativePreferencesSettings) {} SLATE_ARGUMENT(TSharedPtr<FNativePreferenceWrites>, Writes) SLATE_ARGUMENT(FString, PreferencePath) SLATE_ATTRIBUTE(bool, ReportsAllowed) SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Writes = Args._Writes ? Args._Writes : GetNativePreferenceWrites(); PreferencePath = Args._PreferencePath;
		ReportsAllowed = Args._ReportsAllowed.IsSet() ? Args._ReportsAllowed : TAttribute<bool>::CreateLambda([] { return !GetDefault<UACPSettings>()->bDisableAgentIssueReports; });
		WriteHandle = Writes->Changed.AddSP(this, &SNativePreferencesSettings::WriteChanged);
		const auto& Design = FNativeChatDesign::Get();
		// Reuse the shipped viewport boundary: know the actual allocated width
		// before arranging wrapped rows, including the first visit and DPI changes.
		// The value-only state owns no model, callbacks or preference work.
		const auto Layout = MakeShared<FNativeFirstUseLayout>();
		const auto ContentWidth = TAttribute<float>::CreateLambda([Layout] { return Layout->ContentWidth > 0.f ? Layout->ContentWidth : 520.f; });
		static const FScrollBoxStyle ScrollAppearance = FScrollBoxStyle(FNativeChatStyle::Get().ComposerScroll).SetVerticalScrolledContentPadding(FMargin(0));
		const auto Bar = SNew(SScrollBar).Thickness(FVector2D(NativeFirstUseScrollbarThickness));
		// The FArguments form of ScrollbarDisabledVisibility is UE 5.8-only; the setter exists on 5.5+.
		Bar->SetScrollbarDisabledVisibility(EVisibility::Hidden);
		const TWeakPtr<SNativePreferencesSettings> Weak = SharedThis(this);
		FNativeDesignAction Apply;
		Apply.Label = LOCTEXT("ApplyTextSizes800882", "Apply text sizes");
		Apply.Emphasis = ENativeDesignEmphasis::Primary;
		Apply.Tag = "NativePreferences.ApplySizes";
		Apply.IsEnabled = TAttribute<bool>::CreateLambda([Weak]
		{
			const auto Self = Weak.Pin();
			return Self && !Self->bStopped && Self->bLoaded && !Self->Writes->IsBusy() && (Self->DraftReading != Self->Preferences.ReadingTextSize || Self->DraftCode != Self->Preferences.CodeTextSize);
		});
		Apply.OnClicked = FOnClicked::CreateSP(this, &SNativePreferencesSettings::ApplySizes);
		FNativeDesignAction Reset;
		Reset.Label = LOCTEXT("ResetToDefault39c90e", "Reset to default");
		Reset.Emphasis = ENativeDesignEmphasis::Quiet;
		Reset.Tag = "NativePreferences.ResetSizes";
		Reset.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->bLoaded && !Self->Writes->IsBusy(); });
		Reset.OnClicked = FOnClicked::CreateSP(this, &SNativePreferencesSettings::ResetSizes);
		FNativeDesignAction ReloadAction;
		ReloadAction.Label = LOCTEXT("ReloadPreferences5c8280", "Reload preferences");
		ReloadAction.Tag = "NativePreferences.Reload";
		ReloadAction.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && !Self->Writes->IsBusy(); });
		ReloadAction.OnClicked = FOnClicked::CreateSP(this, &SNativePreferencesSettings::ReloadClicked);

		FNativeDesignAction EditorAppearance;
		EditorAppearance.Label = LOCTEXT("EditorAppearance906045", "Editor appearance");
		EditorAppearance.Tag = "NativePreferences.EditorAppearance";
		EditorAppearance.Icon = ENativeDesignIcon::External;
		EditorAppearance.Emphasis = ENativeDesignEmphasis::Secondary;
		EditorAppearance.OnClicked = FOnClicked::CreateSPLambda(this, [this]
		{
			if (!bStopped) FModuleManager::LoadModuleChecked<ISettingsModule>("Settings").ShowViewer("Editor", "General", "Appearance");
			return FReply::Handled();
		});

		const auto Scroll = SNew(SScrollBox).Tag("NativePreferences.Scroll").Style(&ScrollAppearance).ExternalScrollbar(Bar)
			.ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
		+ SScrollBox::Slot()[SNew(SBox).WidthOverride(TAttribute<FOptionalSize>::CreateLambda([ContentWidth] { return FOptionalSize(ContentWidth.Get()); }))[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[MakeNativeDesignHeading(LOCTEXT("ChatPreferences5f76a0", "Chat preferences"),
			FText::GetEmpty(), ENativeDesignIcon::None, ContentWidth, ENativeDesignDescriptionRole::Supporting)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.SectionGap,0,10)
		[SNew(STextBlock).Text(LOCTEXT("General9239ee", "General")).Font(Design.SectionFont).ColorAndOpacity(Design.Text)]
		+ SVerticalBox::Slot().AutoHeight()
		[MakeNativeDesignGroup({
			MakeNativeDesignSettingRow(LOCTEXT("EnterSendsMessagescfaf9e", "Enter sends messages"),
				LOCTEXT("ShiftEnterAddsANewLineCtrlCmdEnterSends4417cf", "Shift+Enter adds a new line; Ctrl/Cmd+Enter sends."),
				Toggle(ENativeChatPreference::EnterToSend, LOCTEXT("EnterSendsMessagescfaf9e", "Enter sends messages"), "NativePreferences.EnterToSend"), ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal, ContentWidth, ENativeDesignDescriptionRole::Supporting),
			MakeNativeDesignSettingRow(LOCTEXT("ShowChatHistory9232d5", "Show chat history"),
				LOCTEXT("KeepConversationsInTheSidebarcb642a", "Keep conversations in the sidebar."),
				Toggle(ENativeChatPreference::ShowHistory, LOCTEXT("ShowChatHistory9232d5", "Show chat history"), "NativePreferences.ShowHistory"), ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal, ContentWidth, ENativeDesignDescriptionRole::Supporting)
		})]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.SectionGap,0,10)
		[SNew(STextBlock).Text(LOCTEXT("WorkspaceTabs41a974", "Workspace tabs")).Font(Design.SectionFont).ColorAndOpacity(Design.Text)]
		+ SVerticalBox::Slot().AutoHeight()
		[MakeNativeDesignGroup({
			MakeNativeDesignSettingRow(LOCTEXT("ShowStudio2d0f73", "Show Studio"),
				LOCTEXT("ShowYourCloudJobsAndDrafts69859a", "Show your cloud jobs and drafts."),
				GeneralToggle(ENativePreferenceWrite::ShowStudio, LOCTEXT("ShowStudio2d0f73", "Show Studio"), "NativePreferences.ShowStudio"), ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal, ContentWidth, ENativeDesignDescriptionRole::Supporting),
			MakeNativeDesignSettingRow(LOCTEXT("ShowTerminal9ca0f2", "Show Terminal"),
				LOCTEXT("ShowTerminalsWithoutStoppingHiddenCommandscae173", "Show terminals without stopping hidden commands."),
				GeneralToggle(ENativePreferenceWrite::ShowTerminal, LOCTEXT("ShowTerminal9ca0f2", "Show Terminal"), "NativePreferences.ShowTerminal"), ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal, ContentWidth, ENativeDesignDescriptionRole::Supporting)
		})]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.SectionGap,0,10)
		[SNew(STextBlock).Text(LOCTEXT("AgentFeedback8a62d0", "Agent feedback")).Font(Design.SectionFont).ColorAndOpacity(Design.Text)]
		+ SVerticalBox::Slot().AutoHeight()
		[MakeNativeDesignGroup({ MakeNativeDesignSettingRow(LOCTEXT("AllowAgentIssueReports7f4496", "Allow agent issue reports"),
			LOCTEXT("LetAgentsReportIssuesToNeoStack", "Let agents report issues to NeoStack."),
			GeneralToggle(ENativePreferenceWrite::AllowAgentIssueReports, LOCTEXT("AllowAgentIssueReports7f4496", "Allow agent issue reports"), "NativePreferences.AllowAgentIssueReports"), ENativeDesignIcon::None, ENativeDesignSettingLayout::Responsive, ContentWidth, ENativeDesignDescriptionRole::Supporting) })]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.SectionGap,0,10)
		[SNew(STextBlock).Text(LOCTEXT("Appearance41def7", "Appearance")).Font(Design.SectionFont).ColorAndOpacity(Design.Text)]
		+ SVerticalBox::Slot().AutoHeight()
		[MakeNativeDesignGroup({
			MakeNativeDesignSettingRow(LOCTEXT("Language", "Language"),
				LOCTEXT("LanguageHelp", "Choose the language for NeoStack. Unreal Editor keeps its own language."),
				SNew(SComboButton).Tag("NativePreferences.Language")
				.IsEnabled_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->bLoaded && !Self->Writes->IsBusy(); })
				.OnGetMenuContent(this, &SNativePreferencesSettings::LanguageMenu)
				.ButtonContent()[SNew(STextBlock).Font(Design.LabelFont)
					.Text_Lambda([this] { return NativeLanguageDisplayName(PreferencePath.IsEmpty() ? GetNativeLanguageOverride() : TestLanguage); })],
				ENativeDesignIcon::None, ENativeDesignSettingLayout::Responsive, ContentWidth, ENativeDesignDescriptionRole::Supporting),
			MakeNativeDesignSettingRow(LOCTEXT("EditorAppearance906045", "Editor appearance"),
				LOCTEXT("ChangeTheEditorThemeAndInterfaceSize6c9889", "Change the editor theme and interface size."), MakeNativeDesignAction(MoveTemp(EditorAppearance)), ENativeDesignIcon::None, ENativeDesignSettingLayout::Responsive, ContentWidth, ENativeDesignDescriptionRole::Supporting),
			MakeNativeDesignSettingRow(LOCTEXT("ReadingAndComposereb8e74", "Reading and composer"),
				LOCTEXT("MessageAndDraftTextSize9787b9", "Message and draft text size."), SizeControl(true), ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal, ContentWidth, ENativeDesignDescriptionRole::Supporting),
			MakeNativeDesignSettingRow(LOCTEXT("Codeadac69", "Code"),
				LOCTEXT("CodeBlockTextSize5f9686", "Code block text size."), SizeControl(false), ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal, ContentWidth, ENativeDesignDescriptionRole::Supporting)
		})]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)
		[SNew(SWrapBox).PreferredSize(ContentWidth).UseAllottedSize(false).InnerSlotPadding(FVector2D(8,8))
			+ SWrapBox::Slot()[MakeNativeDesignAction(MoveTemp(Apply))]
			+ SWrapBox::Slot()[MakeNativeDesignAction(MoveTemp(Reset))]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,Design.SectionGap,0,0)
		[MakeNativeDesignDetails(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(LOCTEXT("ColorsFollowTheEditorThemeSelectedTextKeepsItsLayoutUntilYouFinieb965e", "Colors follow the editor theme. Selected text keeps its layout until you finish selecting. Preferences are saved for you in this Unreal project."))
				.Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).WrapTextAt(ContentWidth)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)[SNew(STextBlock).Text(LOCTEXT("AgentIssueReportsDetail", "Turning off agent issue reports blocks new agent reports; it does not change crash reporting or analytics."))
				.Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).WrapTextAt(ContentWidth)]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,8,0,0)[MakeNativeDesignAction(MoveTemp(ReloadAction))], "NativePreferences.Details")]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)
		[SAssignNew(Status, STextBlock).Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).WrapTextAt(ContentWidth)]]];
		// Reserve the same fixed lane used by the width boundary, even before the
		// scroll extent is known. No width feedback, timer or hidden render pass.
		ChildSlot[MakeNativeFirstUseViewport(SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[Scroll]
			+ SHorizontalBox::Slot().AutoWidth().Padding(NativeFirstUseScrollbarMargin,0)
				[SNew(SBox).Tag("NativePreferences.ScrollbarLane").WidthOverride(NativeFirstUseScrollbarThickness)[Bar]],
			Layout, TNumericLimits<float>::Max())];
		Handle = OnNativeChatPreferencesChanged().AddSP(this, &SNativePreferencesSettings::Reload); Reload();
		if (Writes->GetState() != ENativePreferenceSaveState::Idle) WriteChanged();
	}
	~SNativePreferencesSettings() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return; bStopped = true;
		OnNativeChatPreferencesChanged().Remove(Handle);
		if (Writes) Writes->Changed.Remove(WriteHandle);
		Wake.Stop();
	}
private:
	FString TestLanguage;
	TSharedRef<SWidget> LanguageMenu()
	{
		FAgentOption Option;
		Option.Id = TEXT("language"); Option.Name = LOCTEXT("Language", "Language").ToString();
		Option.Current = PreferencePath.IsEmpty() ? GetNativeLanguageOverride() : TestLanguage;
		Option.Choices.Add({FString(), NativeLanguageDisplayName(FString()).ToString(), FString(), FString()});
		Option.Choices.Add({TEXT("en"), NativeLanguageDisplayName(TEXT("en")).ToString(), FString(), FString()});
		for (const auto& Culture : ReleasedCultures())
			Option.Choices.Add({Culture, NativeLanguageDisplayName(Culture).ToString(), FString(), FString()});
		const TWeakPtr<SNativePreferencesSettings> Weak = SharedThis(this);
		return MakeOptionPicker(Option, [Weak](const FString& Culture)
		{
			const auto Self = Weak.Pin();
			if (!Self || Self->bStopped || Self->Writes->IsBusy()) return;
			FText Error;
			if (WriteNativeLanguagePreference(Culture, Error, Self->PreferencePath))
			{
				Self->TestLanguage = Culture;
				Self->SetStatus(LOCTEXT("LanguageSaved", "Language saved.").ToString());
			}
			else Self->SetStatus(Error.ToString(), true);
		});
	}
	TSharedRef<SWidget> GeneralToggle(ENativePreferenceWrite Preference, FText Label, FName ControlTag)
	{
		const TWeakPtr<SNativePreferencesSettings> Weak = SharedThis(this);
		FNativeDesignSwitch Args;
		Args.Label = Label; Args.ToolTip = Args.Label; Args.Tag = ControlTag;
		Args.IsEnabled = TAttribute<bool>::CreateLambda([Weak, Preference]
		{ const auto Self = Weak.Pin(); return Self && !Self->bStopped && (Self->bLoaded || Preference == ENativePreferenceWrite::AllowAgentIssueReports) && !Self->Writes->IsBusy(); });
		Args.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Weak, Preference]
		{
			const auto Self = Weak.Pin(); if (!Self) return ECheckBoxState::Unchecked;
			const bool Value = Preference == ENativePreferenceWrite::ShowStudio ? Self->Preferences.bShowStudio
				: Preference == ENativePreferenceWrite::ShowTerminal ? Self->Preferences.bShowTerminal : Self->ReportsAllowed.Get();
			return Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		});
		Args.OnChanged = FOnCheckStateChanged::CreateLambda([Weak, Preference](ECheckBoxState State)
		{
			const auto Self = Weak.Pin();
			if (Self && !Self->bStopped && (Self->bLoaded || Preference == ENativePreferenceWrite::AllowAgentIssueReports) && !Self->Writes->IsBusy() && State != ECheckBoxState::Undetermined)
				Self->Writes->Save(Preference, State == ECheckBoxState::Checked);
		});
		return MakeNativeDesignSwitch(MoveTemp(Args));
	}
	void WriteChanged()
	{
		if (bStopped) return;
		const auto KeepAlive = SharedThis(this);
		if (Writes->GetState() == ENativePreferenceSaveState::Saved)
		{
			// Worker success updates only its exact field. Do not re-read the INI or
			// reset unsaved typography drafts. Report permission reads the canonical
			// game-thread value already published by this service.
			if (Writes->GetPreference() == ENativePreferenceWrite::ShowStudio) Preferences.bShowStudio = Writes->GetValue();
			else if (Writes->GetPreference() == ENativePreferenceWrite::ShowTerminal) Preferences.bShowTerminal = Writes->GetValue();
		}
		if (!bStopped) SetStatus(Writes->GetMessage(), Writes->GetState() == ENativePreferenceSaveState::Failed);
	}
	TSharedRef<SWidget> Toggle(ENativeChatPreference Preference, FText Label, FName ControlTag)
	{
		const TWeakPtr<SNativePreferencesSettings> Weak = SharedThis(this);
		FNativeDesignSwitch Args;
		Args.Label = Label; Args.ToolTip = Args.Label; Args.Tag = ControlTag;
		Args.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->bLoaded && !Self->Writes->IsBusy(); });
		Args.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Weak,Preference]
		{
			const auto Self = Weak.Pin();
			return Self && (Preference == ENativeChatPreference::EnterToSend ? Self->Preferences.bEnterToSend : Self->Preferences.bShowHistory)
				? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		});
		Args.OnChanged = FOnCheckStateChanged::CreateSP(this, &SNativePreferencesSettings::ChangePreference, Preference);
		return MakeNativeDesignSwitch(MoveTemp(Args));
	}
	TSharedRef<SWidget> SizeControl(bool bReading)
	{
		const TWeakPtr<SNativePreferencesSettings> Weak = SharedThis(this);
		return SNew(SSpinBox<int32>).Delta(1).MinDesiredWidth(68).MinValue(bReading ? 9 : 8).MaxValue(bReading ? 12 : 11)
			.Font(FNativeChatDesign::Get().LabelFont)
			.Tag(bReading ? "NativePreferences.ReadingSize" : "NativePreferences.CodeSize")
			.ToolTipText((bReading ? LOCTEXT("ReadingSizeTip", "Reading and composer text size, in points") : LOCTEXT("CodeSizeTip", "Code text size, in points")))
			.IsEnabled_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->bLoaded && !Self->Writes->IsBusy(); })
			.Value_Lambda([Weak,bReading] { const auto Self = Weak.Pin(); return Self ? (bReading ? Self->DraftReading : Self->DraftCode) : (bReading ? 10 : 9); })
			.OnValueChanged_Lambda([Weak,bReading](int32 Value)
			{ if (const auto Self = Weak.Pin()) if (!Self->bStopped && !Self->Writes->IsBusy()) (bReading ? Self->DraftReading : Self->DraftCode) = Value; });
	}
	void ChangePreference(ECheckBoxState State, ENativeChatPreference Preference)
	{
		if (!bStopped && bLoaded && !Writes->IsBusy() && State != ECheckBoxState::Undetermined) Save(Preference, State == ECheckBoxState::Checked);
	}
	FReply ApplySizes() { if (!bStopped && bLoaded && !Writes->IsBusy()) SaveSizes(DraftReading, DraftCode); return FReply::Handled(); }
	FReply ResetSizes() { if (!bStopped && bLoaded && !Writes->IsBusy()) SaveSizes(10,9); return FReply::Handled(); }
	FReply ReloadClicked()
	{
		if (bStopped || Writes->IsBusy()) return FReply::Handled();
		Reload(); if (bLoaded) SetStatus(LOCTEXT("PreferenceStatus33c1ae69", "Preferences reloaded.")); return FReply::Handled();
	}
	void SetStatus(const FString& Message, bool bError = false) { SetStatus(FText::FromString(Message), bError); }
	void SetStatus(const FText& Message, bool bError = false)
	{
		if (bStopped) return;
		Status->SetText(Message);
		Status->SetColorAndOpacity(bError ? FSlateColor(FStyleColors::Error) : FNativeChatDesign::Get().MutedText);
		Status->SetVisibility(Message.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		Wake.Request();
	}
	void SaveSizes(int32 Reading, int32 Code)
	{
		FString Error;
		const bool bSaved = SetNativeChatTextSizesChecked(Reading,Code,Error,PreferencePath);
		SetStatus(bSaved ? LOCTEXT("TextSizesSaved", "Text sizes saved.") : FText::FromString(Error), !bSaved);
	}
	void Reload()
	{
		if (bStopped) return;
		FString Error; bLoaded = LoadNativeChatPreferences(Preferences, Error, PreferencePath);
		if (bLoaded && !PreferencePath.IsEmpty())
		{
			FConfigFile File;
			bLoaded = ReadNativePreferenceIni(PreferencePath, File, Error);
			TestLanguage.Reset();
			if (bLoaded) File.GetString(PreferencesSettingsPrivate::Section, TEXT("Language"), TestLanguage);
		}
		if (bLoaded) { DraftReading = Preferences.ReadingTextSize; DraftCode = Preferences.CodeTextSize; }
		// A store notice never disables the controls: the values shown are the
		// live ones, and the next save reports its own outcome.
		if (!bLoaded || !Error.IsEmpty()) SetStatus(Error, true);
		else if (PreferencePath.IsEmpty() && !GetNativeLocalizationNotice().IsEmpty()) SetStatus(GetNativeLocalizationNotice(), true);
		else SetStatus(FText());
	}
	void Save(ENativeChatPreference Preference, bool Value)
	{
		FString Error;
		if (SetNativeChatPreferenceChecked(Preference, Value, Error, PreferencePath))
		{
			// A successful write synchronously broadcasts Reload to this widget and
			// all open chat surfaces; only then report saved state.
			SetStatus(LOCTEXT("PreferenceStatusd6ceea92", "Preference saved."));
		}
		else SetStatus(Error, true);
	}
	FNativeChatPreferences Preferences; FString PreferencePath; TAttribute<bool> ReportsAllowed;
	int32 DraftReading = 10, DraftCode = 9;
	bool bLoaded = false, bStopped = false;
	TSharedPtr<FNativePreferenceWrites> Writes; FDelegateHandle WriteHandle;
	FNativeSettingsWake Wake{*this}; FDelegateHandle Handle;
	TSharedPtr<STextBlock> Status;
};
TSharedRef<SWidget> BuildNativePreferencesSettings(TSharedPtr<FNativePreferenceWrites> Writes) { return SNew(SNativePreferencesSettings).Writes(Writes).Tag("NativeSettings.Content.Preferences"); }
void ShutdownNativePreferencesSettings(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativePreferencesSettings>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativePreferencesSettingsForTest(TSharedRef<FNativePreferenceWrites> Writes, FString PreferencePath, TAttribute<bool> ReportsAllowed) { return SNew(SNativePreferencesSettings).Writes(Writes).PreferencePath(PreferencePath).ReportsAllowed(ReportsAllowed); }
#endif
}

#undef LOCTEXT_NAMESPACE
