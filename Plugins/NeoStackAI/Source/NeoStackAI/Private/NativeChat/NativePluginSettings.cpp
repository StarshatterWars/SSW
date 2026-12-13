// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativePluginSettings.h"
#include "NativeChat/NativeChatSettings.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatFirstUseLayout.h"
#include "NativeChat/NativeChatStyle.h"
#include "AgentRuntime/CustomAgentDraftEditor.h"
#include "ACPSettings.h"
#include "NeoTelemetry.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/UnrealType.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "UObject/StrongObjectPtr.h"
#endif

#define LOCTEXT_NAMESPACE "NeoStack.NativePluginSettings"

namespace NeoStackNativeChat
{
namespace PluginSettingsPrivate
{
struct FPluginOperationResult { FPluginSettingSnapshot Snapshot; FString Error; bool bSaved = false; };
// Module-owned so closing a page never abandons a committed write or joins a worker.
class FPluginSettingsService : public TSharedFromThis<FPluginSettingsService>
{
public:
	FPluginSettingFiles Files;
	TWeakObjectPtr<UACPSettings> Settings;
	bool bFixture = false;
	FPluginSettingSnapshot Snapshot;
	TMap<FName, FString> Values;
	FText Message;
	bool bReady = false, bStopped = false;
	FSimpleMulticastDelegate Changed;
	bool Busy() const { return Future.IsValid(); }
	void Load()
	{
		if (Busy() || bStopped) return;
		bReady = false; Pending.Reset(); Message = LOCTEXT("Settings908dfd2801", "Loading saved plugin settings…");
		if (!Jobs.Start(1, 1)) { Message = LOCTEXT("Settings185a7152a6", "Settings could not be loaded. Reopen this page to retry."); return; }
		Future = Jobs.Submit<FPluginOperationResult>(Scope, [Paths = Files](const FBackgroundJobCancellation&)
		{ FPluginOperationResult R; R.Snapshot = ReadNativePluginSettingFile(Paths); R.Error = R.Snapshot.Error; return R; });
		Observe();
	}
	bool Save(const FPluginSetting& Field, FString Value)
	{
		if (Busy() || !bReady || bStopped) return false;
		if (IsShadowed(Field)) { Message = LOCTEXT("Settingsba9f7a94e5", "A startup override controls this setting, or its config hierarchy is unavailable. Remove the override and restart before editing it here."); Changed.Broadcast(); return false; }
		FString ValidationError;
		if (!ValidateNativePluginSetting(Field, Value, ValidationError)) { Message = FText::FromString(ValidationError); Changed.Broadcast(); return false; }
		Pending = Field; PendingValue = Value; Message = LOCTEXT("Settings56a2285c5b", "Saving…");
		const auto Expected = Snapshot.Values.FindRef(Field.Key);
		Future = Jobs.Submit<FPluginOperationResult>(Scope, [Paths = Files, Field, Value, Expected](const FBackgroundJobCancellation&)
		{
			FPluginOperationResult R; R.bSaved = WriteNativePluginSetting(Paths, Field, Expected, Value, R.Error);
			if (R.bSaved) R.Snapshot = ReadNativePluginSettingFile(Paths); return R;
		});
		Observe(); return true;
	}
	void Stop()
	{
		if (bStopped) return; bStopped = true;
		if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
		Ticker.Reset(); Changed.Clear();
		if (Future.IsValid()) Future.Wait();
		Jobs.Shutdown(); Complete();
	}
	~FPluginSettingsService() { Stop(); }
private:
	bool IsShadowed(const FPluginSetting& Field) const
	{
		if (bFixture) return false;
		if (!GConfig) return true;
		const auto Owns = [&](const FConfigCommandStream& Stream)
		{ const auto* Section = Stream.Find(Files.Section); return Section && Section->Contains(Field.Key); };
		const auto* Branch = GConfig->FindBranchWithNoReload(FName(TEXT("NeoStackAI")), Files.Path);
		if (!Branch || Branch->bIsSafeUnloaded || Owns(Branch->CommandLineOverrides)) return true;
		int32 Layers = 0;
		for (FConfigBranch::DynamicLayerList::TIterator Node(Branch->DynamicLayers.GetHead()); Node; ++Node)
		{
			if (++Layers > 64) return true;
			if (const auto* Stream = Node.GetNode()->GetValue()) if (Owns(*Stream)) return true;
		}
		return false;
	}
	void Observe()
	{
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FPluginSettingsService::Poll), .05f);
		Changed.Broadcast();
	}
	bool Poll(float)
	{
		const auto KeepAlive = AsShared();
		if (!Future.IsReady() || Jobs.GetOutstandingJobs() != 0) return true;
		Ticker.Reset(); Complete(); return false;
	}
	void Complete()
	{
		if (!Future.IsValid()) return;
		const auto Result = Future.Get(); Future = {};
		if (!Result) { Message = LOCTEXT("Settingsd807c0c449", "Settings operation did not complete. Reopen this page to retry."); }
		else if (!Result->Error.IsEmpty()) Message = FText::FromString(Result->Error);
		else
		{
			if (Pending && Result->bSaved)
			{
				// Update only the changed cache key so a later UE flush cannot restore
				// this editor's old value over the checked write.
				const auto Encoded = Result->Snapshot.Values.FindRef(Pending->Key);
				if (!bFixture && GConfig)
				{
					if (Pending->Kind == EPluginSettingKind::Lines) GConfig->SetArray(*Files.Section, *Pending->Key.ToString(), Encoded, Files.Path);
					else if (Encoded.Num()) GConfig->SetString(*Files.Section, *Pending->Key.ToString(), *Encoded.Last(), Files.Path);
				}
				// A restart-only setting must not silently disconnect active sessions.
				if (!Pending->bRestart && !bStopped)
				{
					if (auto* Object = Settings.Get()) ApplyNativePluginSetting(*Object, *Pending, PendingValue);
					if (!bFixture && Pending->Key == TEXT("bEnableAnalytics")) FNeoTelemetry::Get().RefreshPrivacySettings();
				}
				Message = Pending->bRestart ? LOCTEXT("Settingsfbee9b7dab", "Saved. Restart Unreal to apply this change fully.") : LOCTEXT("Settings9fa79cb50d", "Saved. Applies to new requests; running work is unchanged.");
			}
			else Message = LOCTEXT("Settings148480f800", "For this Unreal project, on this computer.");
			Snapshot = Result->Snapshot; bReady = Snapshot.Error.IsEmpty();
			if (!bReady) Message = LOCTEXT("Settingsaaaa737966", "Saved, but settings could not be reloaded. Reopen this page before editing again.");
			Values.Reset();
			bool RefreshPrivacy = false;
			for (const auto& Field : NativePluginSettingCatalog())
			{
				FString Value = Settings.IsValid() ? ReadNativePluginSetting(*Settings.Get(), Field) : FString();
				const auto Saved = Snapshot.Values.FindRef(Field.Key);
				if (Saved.Num() && !IsShadowed(Field))
				{
					Value = Field.Kind == EPluginSettingKind::Lines ? FString::Join(Saved, TEXT("\n")) : Saved.Last();
					if (Field.Kind == EPluginSettingKind::FilePath)
					{
						FFilePath Path;
						if (const auto* Property = FindFProperty<FProperty>(UACPSettings::StaticClass(), Field.Key))
							Property->ImportText_Direct(*Value, &Path, nullptr, PPF_None);
						Value = Path.FilePath;
					}
					if (Field.Key == TEXT("bDisableAgentIssueReports")) Value = Value.Equals(TEXT("True"), ESearchCase::IgnoreCase) || Value == TEXT("1") ? TEXT("False") : TEXT("True");
				}
				// Reopening settings reconciles non-restart policies saved by another
				// editor. Never display an analytics opt-out while leaving it enabled.
				FString Valid = Value, Error;
				if (Field.Kind == EPluginSettingKind::Number && ValidateNativePluginSetting(Field, Valid, Error)) Value = Valid;
				if (!bStopped && !Field.bRestart && !IsShadowed(Field) && Settings.IsValid()
					&& ValidateNativePluginSetting(Field, Valid, Error) && ReadNativePluginSetting(*Settings.Get(), Field) != Valid)
				{
					ApplyNativePluginSetting(*Settings.Get(), Field, Valid);
					RefreshPrivacy |= Field.Key == TEXT("bEnableAnalytics");
				}
				Values.Add(Field.Key, MoveTemp(Value));
			}
			if (RefreshPrivacy && !bFixture) FNeoTelemetry::Get().RefreshPrivacySettings();
		}
		Pending.Reset();
		if (!bStopped) Changed.Broadcast();
	}
	FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
	TFuture<TOptional<FPluginOperationResult>> Future;
	FTSTicker::FDelegateHandle Ticker;
	TOptional<FPluginSetting> Pending; FString PendingValue;
};
TSharedPtr<FPluginSettingsService> Service;
TSharedRef<FPluginSettingsService> GetService()
{
	check(IsInGameThread());
	if (!Service)
	{
		Service = MakeShared<FPluginSettingsService>();
		Service->Settings = GetMutableDefault<UACPSettings>();
		Service->Files = {GConfig ? GConfig->GetConfigFilename(TEXT("NeoStackAI")) : FString(), GetDefault<UACPSettings>()->GetClass()->GetPathName()};
		Service->Load();
	}
	return Service.ToSharedRef();
}
class SPluginSettingsPage : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPluginSettingsPage) {} SLATE_ARGUMENT(FName, Page) SLATE_ARGUMENT(TSharedPtr<FPluginSettingsService>, Store) SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Page = Args._Page; Store = Args._Store ? Args._Store : GetService();
		if (!Store->Busy()) Store->Load();
		Handle = Store->Changed.AddSP(this, &SPluginSettingsPage::Refresh);
		const auto& D = FNativeChatDesign::Get();
		const auto Layout = MakeShared<FNativeFirstUseLayout>();
		Width = TAttribute<float>::CreateLambda([Layout] { return Layout->ContentWidth > 0 ? Layout->ContentWidth : 520.f; });
		const auto Body = SNew(SVerticalBox);
		const FText Title = Page == TEXT("Privacy") ? LOCTEXT("Page48c6612200", "Privacy & reports") : Page == TEXT("Updates") ? LOCTEXT("Page44571d15ac", "Update preferences") : LOCTEXT("Page2e8bbf396d", "Advanced settings");
		const FText Description = Page == TEXT("Privacy") ? LOCTEXT("Page371aba0dd6", "Choose what NeoStack can collect and share.")
			: Page == TEXT("Updates") ? FText()
			: LOCTEXT("Page1e55c0574f", "Automatic defaults work for most projects. Change these only when your setup requires it.");
		Body->AddSlot().AutoHeight()[MakeNativeDesignHeading(Title,
			Description,
			ENativeDesignIcon::None, Width, ENativeDesignDescriptionRole::Supporting)];
		AddFields(Body, Page);
		if (Page == TEXT("Advanced"))
		{
			const auto Developer = SNew(SVerticalBox); AddFields(Developer, "Developer");
			Body->AddSlot().AutoHeight().Padding(0,D.SectionGap,0,0)[SNew(SExpandableArea).Tag("NativePluginSettings.Developer").InitiallyCollapsed(true)
				.HeaderContent()[SNew(STextBlock).Text(LOCTEXT("DeveloperOverrides1559a0", "Developer overrides")).Font(D.SectionFont)]
				.BodyContent()[Developer]];
			Body->AddSlot().AutoHeight().Padding(0,D.SectionGap,0,8)[SNew(STextBlock).Text(LOCTEXT("CustomAdaptersf0d534", "Custom adapters")).Font(D.SectionFont)];
			Body->AddSlot().AutoHeight().Padding(0,0,0,8)[SNew(STextBlock).Text(LOCTEXT("CustomAdapterConfigurationIsSavedWithTheProjectThePreferencesAbo321ce5", "Custom adapter configuration is saved with the project. The preferences above apply on this computer."))
				.Font(D.HelperFont).ColorAndOpacity(D.MutedText).WrapTextAt(Width)];
			Body->AddSlot().AutoHeight()[MakeNativeDesignCard(NeoStackCustomAgents::BuildCustomAgentDraftEditor(GetMutableDefault<UACPSettings>()))];
		}
		FNativeDesignAction Reload; Reload.Label = LOCTEXT("ReloadSavedSettingsc23649", "Reload saved settings"); Reload.Emphasis = ENativeDesignEmphasis::Quiet;
		Reload.ToolTip = LOCTEXT("DiscardUnsavedValuesOnThisPageAndReloadSavedSettings123dd3", "Discard unsaved values on this page and reload saved settings.");
		Reload.IsEnabled = TAttribute<bool>::CreateLambda([Weak = TWeakPtr<SPluginSettingsPage>(SharedThis(this))] { const auto Self = Weak.Pin(); return Self && !Self->Store->Busy() && !Self->Store->bStopped; });
		Reload.OnClicked = FOnClicked::CreateLambda([Weak = TWeakPtr<SPluginSettingsPage>(SharedThis(this))]
		{ if (auto Self = Weak.Pin()) { Self->Dirty.Reset(); Self->Store->Load(); } return FReply::Handled(); });
		const auto Bar = SNew(SScrollBar).Thickness(FVector2D(NativeFirstUseScrollbarThickness));
		// The FArguments form of ScrollbarDisabledVisibility is UE 5.8-only; the setter exists on 5.5+.
		Bar->SetScrollbarDisabledVisibility(EVisibility::Hidden);
		static const FScrollBoxStyle ScrollAppearance = FScrollBoxStyle(FNativeChatStyle::Get().ComposerScroll).SetVerticalScrolledContentPadding(FMargin(0));
		const auto Scroll = SNew(SScrollBox).Tag("NativePluginSettings.Scroll").Style(&ScrollAppearance).ExternalScrollbar(Bar)
			.ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
			+ SScrollBox::Slot()[SNew(SBox).WidthOverride(TAttribute<FOptionalSize>::CreateLambda([W = Width] { return FOptionalSize(W.Get()); }))[Body]];
		ChildSlot[MakeNativeFirstUseViewport(SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight(1)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[Scroll]
			+ SHorizontalBox::Slot().AutoWidth().Padding(NativeFirstUseScrollbarMargin,0)[SNew(SBox).WidthOverride(NativeFirstUseScrollbarThickness)[Bar]]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,4)[SAssignNew(Status, STextBlock).Tag("NativePluginSettings.Status").Font(D.HelperFont).ColorAndOpacity(D.MutedText).WrapTextAt(Width)]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[MakeNativeDesignAction(MoveTemp(Reload))], Layout, TNumericLimits<float>::Max())];
		Refresh();
	}
	~SPluginSettingsPage() { Store->Changed.Remove(Handle); }
private:
	bool CanEdit() const { return Store->bReady && !Store->Busy() && !Store->bStopped; }
	bool CanDraft() const { return Store->bReady && !Store->bStopped; }
	void Refresh()
	{
		if (!Status) return;
		Status->SetText(Store->Message);
		if (!Store->bReady || Store->Busy()) return;
		for (const auto& Pair : Store->Values)
		{
			// Keep unfinished drafts when another control is saved.
			if (Drafts.FindRef(Pair.Key) == Pair.Value) Dirty.Remove(Pair.Key);
			if (Dirty.Contains(Pair.Key)) continue;
			Drafts.Add(Pair.Key, Pair.Value);
			bRefreshingInputs = true;
			if (auto* Input = Inputs.Find(Pair.Key)) (*Input)->SetText(FText::FromString(Pair.Value));
			if (auto* Input = Multiline.Find(Pair.Key)) (*Input)->SetText(FText::FromString(Pair.Value));
			bRefreshingInputs = false;
		}
	}
	void Save(FPluginSetting Field, FString Value)
	{
		if (!CanEdit()) return;
		Store->Save(Field, Value);
	}
	TSharedRef<SWidget> Control(const FPluginSetting& Field)
	{
		const TWeakPtr<SPluginSettingsPage> Weak = SharedThis(this);
		const FName ControlTag(*(TEXT("NativePluginSettings.") + Field.Key.ToString()));
		if (Field.Kind == EPluginSettingKind::Toggle)
		{
			FNativeDesignSwitch Switch; Switch.Label = Field.Label; Switch.Tag = ControlTag;
			Switch.IsEnabled = TAttribute<bool>::CreateSP(this, &SPluginSettingsPage::CanEdit);
			Switch.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Weak, Field]
			{ const auto Self = Weak.Pin(); const FString V = Self ? Self->Store->Values.FindRef(Field.Key) : FString(); return V.Equals(TEXT("true"), ESearchCase::IgnoreCase) || V == TEXT("1") ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; });
			Switch.OnChanged = FOnCheckStateChanged::CreateLambda([Weak, Field](ECheckBoxState State)
			{ if (auto Self = Weak.Pin()) if (State != ECheckBoxState::Undetermined) Self->Save(Field, State == ECheckBoxState::Checked ? TEXT("True") : TEXT("False")); });
			return MakeNativeDesignSwitch(MoveTemp(Switch));
		}
		const auto& D = FNativeChatDesign::Get();
		static const FEditableTextBoxStyle InputStyle = FEditableTextBoxStyle(FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"))
			.SetBackgroundImageNormal(D.Inset).SetBackgroundImageHovered(D.Inset).SetBackgroundImageFocused(D.FocusRing)
			.SetBackgroundImageReadOnly(D.Inset).SetPadding(FMargin(8,6));
		TSharedPtr<SWidget> Input;
		if (Field.Kind == EPluginSettingKind::Lines)
		{
			const auto Edit = SNew(SMultiLineEditableTextBox).Style(&InputStyle).Tag(ControlTag).Font(D.BodyFont).AutoWrapText(true)
				.IsEnabled(TAttribute<bool>::CreateSP(this, &SPluginSettingsPage::CanDraft))
				.OnTextChanged_Lambda([Weak, Key = Field.Key](const FText& Text) { if (auto Self = Weak.Pin()) if (!Self->bRefreshingInputs) { Self->Drafts.Add(Key, Text.ToString()); Self->Dirty.Add(Key); } });
			Multiline.Add(Field.Key, Edit); Input = SNew(SBox).HeightOverride(100)[Edit];
		}
		else
		{
			const auto Edit = SNew(SEditableTextBox).Style(&InputStyle).MinDesiredWidth(Field.Kind == EPluginSettingKind::Number ? 64.f : 160.f).Tag(ControlTag).Font(D.BodyFont).SelectAllTextWhenFocused(true)
				.IsEnabled(TAttribute<bool>::CreateSP(this, &SPluginSettingsPage::CanDraft))
				.OnTextChanged_Lambda([Weak, Key = Field.Key](const FText& Text) { if (auto Self = Weak.Pin()) if (!Self->bRefreshingInputs) { Self->Drafts.Add(Key, Text.ToString()); Self->Dirty.Add(Key); } });
			Inputs.Add(Field.Key, Edit); Input = Edit;
		}
		FNativeDesignAction Apply; Apply.Label = LOCTEXT("Saveefc007", "Save"); Apply.Tag = FName(*(ControlTag.ToString() + TEXT(".Save")));
		Apply.IsEnabled = TAttribute<bool>::CreateLambda([Weak, Key = Field.Key] { const auto Self = Weak.Pin(); return Self && Self->CanEdit() && Self->Drafts.FindRef(Key) != Self->Store->Values.FindRef(Key); });
		Apply.OnClicked = FOnClicked::CreateLambda([Weak, Field] { if (auto Self = Weak.Pin()) Self->Save(Field, Self->Drafts.FindRef(Field.Key)); return FReply::Handled(); });
		return SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Input.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0).HAlign(HAlign_Right)[MakeNativeDesignAction(MoveTemp(Apply))];
	}
	void AddFields(const TSharedRef<SVerticalBox>& Body, FName Section)
	{
		FString Group; TArray<TSharedRef<SWidget>> Rows;
		auto Flush = [&] { if (Rows.Num()) { Body->AddSlot().AutoHeight()[MakeNativeDesignGroup(MoveTemp(Rows))]; Rows.Reset(); } };
		for (const auto& Field : NativePluginSettingCatalog()) if (Field.Page == Section)
		{
			if (Group != Field.Group)
			{
				Flush(); Group = Field.Group;
				if ((Section == TEXT("Privacy") && Group == TEXT("Privacy & reports")) || Section == TEXT("Updates"))
					Body->AddSlot().AutoHeight()[SNew(SBox).HeightOverride(16)];
				else Body->AddSlot().AutoHeight().Padding(0,20,0,8)[SNew(STextBlock).Text(NativePluginSettingGroup(Group)).Font(FNativeChatDesign::Get().SectionFont)];
			}
			Rows.Add(MakeNativeDesignSettingRow(Field.Label, Field.Description, Control(Field), ENativeDesignIcon::None,
				Section == TEXT("Updates") ? ENativeDesignSettingLayout::SingleLineHorizontal : Field.Kind == EPluginSettingKind::Toggle ? ENativeDesignSettingLayout::CompactHorizontal : ENativeDesignSettingLayout::Responsive, Width, ENativeDesignDescriptionRole::Supporting));
		}
		Flush();
	}
	FName Page; TSharedPtr<FPluginSettingsService> Store; FDelegateHandle Handle;
	bool bRefreshingInputs = false;
	TAttribute<float> Width; TSharedPtr<STextBlock> Status;
	TMap<FName, FString> Drafts; TSet<FName> Dirty;
	TMap<FName, TSharedPtr<SEditableTextBox>> Inputs;
	TMap<FName, TSharedPtr<SMultiLineEditableTextBox>> Multiline;
};
TUniquePtr<FNativeChatSettingsWindow> Standalone;
}
TSharedRef<SWidget> BuildNativePluginSettings(FName Page) { return SNew(PluginSettingsPrivate::SPluginSettingsPage).Page(Page); }
void ShutdownNativePluginSettings() { auto Old = MoveTemp(PluginSettingsPrivate::Service); if (Old) Old->Stop(); }
void OpenStandaloneNativeSettings(FName Section)
{
	if (!FSlateApplication::IsInitialized()) return;
	if (!PluginSettingsPrivate::Standalone) PluginSettingsPrivate::Standalone = MakeUnique<FNativeChatSettingsWindow>([](const TSharedRef<SWindow>& Window, bool bNew)
	{ if (bNew) FSlateApplication::Get().AddWindow(Window); else Window->BringToFront(); });
	PluginSettingsPrivate::Standalone->OpenSection(Section);
}
void CloseStandaloneNativeSettings() { PluginSettingsPrivate::Standalone.Reset(); }
static FAutoConsoleCommand OpenSettingsCommand(TEXT("NSAI.Settings"), TEXT("Open native NeoStack settings without starting an agent."),
	FConsoleCommandDelegate::CreateLambda([] { OpenStandaloneNativeSettings(); }));
#if WITH_DEV_AUTOMATION_TESTS
namespace PluginSettingsPrivate
{
TSharedPtr<SWidget> FindPluginControl(const TSharedRef<SWidget>& Root, FName Name)
{
	if (Root->GetTag() == Name) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindPluginControl(Children->GetChildAt(Index), Name)) return Found;
	return nullptr;
}
class FPluginSettingsLifecycleCheck : public IAutomationLatentCommand
{
public:
	explicit FPluginSettingsLifecycleCheck(FAutomationTestBase* InTest) : Test(InTest), Settings(NewObject<UACPSettings>())
	{
		Root = FPaths::ProjectSavedDir() / TEXT("NativeChat/Tests/PluginSettingsLifecycle") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		IFileManager::Get().MakeDirectory(*Root, true);
		Store = MakeShared<FPluginSettingsService>(); Store->bFixture = true; Store->Settings = Settings.Get();
		Store->Files = {Root / TEXT("NeoStackAI.ini"), TEXT("/Script/NeoStackAI.ACPSettings")};
		Settings->bEnableAnalytics = true;
		FFileHelper::SaveStringToFile(TEXT("[/Script/NeoStackAI.ACPSettings]\nbEnableAnalytics=True\n"), *Store->Files.Path);
		Page = SNew(SPluginSettingsPage).Page("Privacy").Store(Store);
		DraftPage = SNew(SPluginSettingsPage).Page("Advanced").Store(Store);
		WeakPage = Page;
	}
	~FPluginSettingsLifecycleCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 15) { Test->AddError(TEXT("Plugin setting worker exceeded its test deadline.")); Cleanup(); return true; }
		if (Store->Busy()) return false;
		const auto* Field = NativePluginSettingCatalog().FindByPredicate([](const FPluginSetting& Entry) { return Entry.Key == TEXT("bEnableAnalytics"); });
		if (Step == 0)
		{
			if (!Test->TestTrue(TEXT("Asynchronous initial read completes"), Store->bReady)) { Cleanup(); return true; }
			Page->Invalidate(EInvalidateWidgetReason::Layout); Page->SlatePrepass();
			auto Toggle = FindPluginControl(Page.ToSharedRef(), "NativePluginSettings.bEnableAnalytics");
			if (!Test->TestTrue(TEXT("Production privacy page exposes its native switch"), Toggle.IsValid())) { Cleanup(); return true; }
			const FKeyEvent Space(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0);
			Toggle->OnKeyDown(Toggle->GetCachedGeometry(), Space); Toggle->OnKeyUp(Toggle->GetCachedGeometry(), Space);
			Test->TestTrue(TEXT("Actual native switch admits asynchronous save"), Store->Busy());
			DraftPage->Invalidate(EInvalidateWidgetReason::Layout); DraftPage->SlatePrepass();
			const auto DraftControl = FindPluginControl(DraftPage.ToSharedRef(), "NativePluginSettings.MCPServerPort");
			if (Test->TestTrue(TEXT("A different setting remains editable while a save is running"), DraftControl && DraftControl->IsEnabled()))
			{
				DraftInput = StaticCastSharedPtr<SEditableTextBox>(DraftControl);
				DraftInput->SetText(FText::FromString(TEXT("9")));
			}
			Test->TestFalse(TEXT("Another setting cannot overtake the admitted save"), Store->Save(*Field, TEXT("True")));
			Test->TestTrue(TEXT("No optimistic runtime publication"), Settings->bEnableAnalytics);
			Toggle.Reset(); Page.Reset();
			Test->TestFalse(TEXT("Navigation releases the originating page while work continues"), WeakPage.IsValid());
			++Step; return false;
		}
		if (Step == 1)
		{
			Test->TestFalse(TEXT("Successful checked save publishes to its canonical object after page retirement"), Settings->bEnableAnalytics);
			FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Store->Files.Path, true);
			Test->TestTrue(TEXT("Failed filesystem write is admitted off-thread"), Store->Save(*Field, TEXT("True")));
			++Step; return false;
		}
		Test->TestTrue(TEXT("Failed save has actionable status"), Store->Message.ToString().Contains(TEXT("read-only")));
		if (DraftInput) Test->TestEqual(TEXT("Save success and failure both preserve an unrelated unfinished draft"), DraftInput->GetText().ToString(), FString(TEXT("9")));
		Test->TestFalse(TEXT("Failed save never publishes a changed privacy policy"), Settings->bEnableAnalytics);
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Store->Files.Path, false);
		Test->TestTrue(TEXT("Retry is available"), Store->Save(*Field, TEXT("True")));
		Store->Stop();
		Test->TestFalse(TEXT("Stopped service rejects further saves"), Store->Save(*Field, TEXT("False")));
		const auto Reloaded = ReadNativePluginSettingFile(Store->Files);
		Test->TestTrue(TEXT("Teardown drains the accepted write before code unload"), Reloaded.Values.FindRef(Field->Key) == TArray<FString>{TEXT("True")});
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		Page.Reset(); DraftInput.Reset(); DraftPage.Reset(); if (!Store) return; Store->Stop();
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Store->Files.Path, false);
		IFileManager::Get().Delete(*Store->Files.Path); IFileManager::Get().DeleteDirectory(*Root); Store.Reset();
	}
	FAutomationTestBase* Test;
	TStrongObjectPtr<UACPSettings> Settings;
	TSharedPtr<FPluginSettingsService> Store;
	TSharedPtr<SWidget> Page, DraftPage; TWeakPtr<SWidget> WeakPage;
	TSharedPtr<SEditableTextBox> DraftInput;
	FString Root; int32 Step = 0; double Started = FPlatformTime::Seconds();
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePluginSettingsLifecycleTest, "NeoStack.NativeChat.SettingsConsolidation.AsyncLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePluginSettingsLifecycleTest::RunTest(const FString&)
{
	ADD_LATENT_AUTOMATION_COMMAND(PluginSettingsPrivate::FPluginSettingsLifecycleCheck(this)); return true;
}
#endif
}

#undef LOCTEXT_NAMESPACE
