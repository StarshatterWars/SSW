// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "NativeChat/NativeChatPreferencesSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include <atomic>

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindPreference(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	auto* Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I)
		if (auto Found = FindPreference(Children->GetChildAt(I), Tag)) return Found;
	return nullptr;
}
void RefreshPreferenceAttributes(const TSharedRef<SWidget>& Widget)
{ Widget->Invalidate(EInvalidateWidgetReason::Layout); Widget->SlatePrepass(); }
void ActivatePreference(const TSharedRef<SWidget>& Control)
{
	const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
	Control->OnKeyDown(Control->GetCachedGeometry(), Key);
	Control->OnKeyUp(Control->GetCachedGeometry(), Key);
}
class FPreferenceWriteCheck final : public IAutomationLatentCommand
{
public:
	explicit FPreferenceWriteCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/NativePreferenceWrites") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
		IFileManager::Get().MakeDirectory(*Directory, true);
		Paths = {Directory / TEXT("native.ini"), Directory / TEXT("NeoStackAI.ini"), TEXT("/Script/NeoStackAI.ACPSettings")};
		Test->TestTrue(TEXT("Owned native fixture exists"), FFileHelper::SaveStringToFile(TEXT("[NeoStack.NativeChat]\nShowTerminal=True\nShowStudio=True\n"), *Paths.NativeIni));
		ReportBefore = TEXT("[/Script/NeoStackAI.ACPSettings]\nbDisableAgentIssueReports=False\nbEnableAnalytics=False\nbEnableCrashReporting=True\n[Unrelated]\nValue=preserve\n");
		Test->TestTrue(TEXT("Owned canonical config fixture exists"), FFileHelper::SaveStringToFile(ReportBefore, *Paths.ReportIni));
		Release = FPlatformProcess::GetSynchEventFromPool(true);
		Service = FNativePreferenceWrites::Create(Paths, [this](ENativePreferenceWrite Preference, bool Value, bool)
		{ bPublishedOffThread |= !IsInGameThread(); Published.Add({Preference, Value}); if (Preference == ENativePreferenceWrite::AllowAgentIssueReports) bFixtureReportsAllowed = Value; });
		FNativePreferenceWritesTest::BeforeWrite(Service.ToSharedRef(), [this]
		{ bEntered.store(true); bWaitTimedOut.store(!Release->Wait(10000)); });
		WatchingPanel = BuildNativePreferencesSettingsForTest(Service.ToSharedRef(), Paths.NativeIni);
		RefreshPreferenceAttributes(WatchingPanel.ToSharedRef());
		WatchingReading = StaticCastSharedPtr<SSpinBox<int32>>(FindPreference(WatchingPanel.ToSharedRef(), "NativePreferences.ReadingSize"));
		WatchingCode = StaticCastSharedPtr<SSpinBox<int32>>(FindPreference(WatchingPanel.ToSharedRef(), "NativePreferences.CodeSize"));
		if (!Test->TestTrue(TEXT("Actual typography draft controls exist"), WatchingReading && WatchingCode)) { bFailed = true; return; }
		const FKeyEvent Up(EKeys::Up, FModifierKeysState(), 0, false, 0, 0);
		Test->TestTrue(TEXT("Real reading control edits an unsaved draft"), WatchingReading->OnKeyDown(WatchingReading->GetCachedGeometry(), Up).IsEventHandled());
		Test->TestTrue(TEXT("Real code control edits an unsaved draft"), WatchingCode->OnKeyDown(WatchingCode->GetCachedGeometry(), Up).IsEventHandled());
		RefreshPreferenceAttributes(WatchingPanel.ToSharedRef());
		Test->TestEqual(TEXT("Reading draft changed without Apply"), WatchingReading->GetValue(), 11);
		Test->TestEqual(TEXT("Code draft changed without Apply"), WatchingCode->GetValue(), 10);
		Panel = BuildNativePreferencesSettingsForTest(Service.ToSharedRef(), Paths.NativeIni);
		RefreshPreferenceAttributes(Panel.ToSharedRef());
		RetainedControl = FindPreference(Panel.ToSharedRef(), "NativePreferences.ShowTerminal");
		if (!Test->TestTrue(TEXT("Actual Terminal preference switch exists"), RetainedControl.IsValid())) { bFailed = true; return; }
		Test->TestTrue(TEXT("Current switch admits intentional input"), RetainedControl->IsEnabled());
		ActivatePreference(RetainedControl.ToSharedRef());
		Test->TestTrue(TEXT("Actual switch starts a bounded asynchronous write"), Service->IsBusy());
		Test->TestEqual(TEXT("UI shows saving without claiming persisted state"), Service->GetState(), ENativePreferenceSaveState::Saving);
		Test->TestFalse(TEXT("Second preference cannot overtake admitted write"), Service->Save(ENativePreferenceWrite::AllowAgentIssueReports, false));
		ShutdownNativePreferencesSettings(Panel.ToSharedRef());
		RefreshPreferenceAttributes(Panel.ToSharedRef());
		Test->TestFalse(TEXT("Retained retired switch is disabled"), RetainedControl->IsEnabled());
		ActivatePreference(RetainedControl.ToSharedRef());
		Panel.Reset();
	}
	~FPreferenceWriteCheck() { Cleanup(); }
	bool Update() override
	{
		if (bFailed || FPlatformTime::Seconds() - Started > 15)
		{ if (!bFailed) Test->AddError(TEXT("Owned preference worker exceeded the test deadline.")); Cleanup(); return true; }
		if (Step == 0)
		{
			if (!bEntered.load()) return false;
			Test->TestEqual(TEXT("No game-thread publication before actual persistence"), Published.Num(), 0);
			Release->Trigger(); ++Step; return false;
		}
		FNativePreferenceWritesTest::Poll(Service.ToSharedRef());
		if (Service->IsBusy()) return false;
		if (Step == 1)
		{
			Test->TestFalse(TEXT("Worker was released by the fixture, not timeout"), bWaitTimedOut.load());
			Test->TestEqual(TEXT("Write succeeds after originating panel retires"), Service->GetState(), ENativePreferenceSaveState::Saved);
			Test->TestEqual(TEXT("Accepted write publishes exactly once"), Published.Num(), 1);
			CheckTypographyDraft();
			Test->TestTrue(TEXT("Exact visibility preference is published"), Published.Num() == 1 && Published[0].Key == ENativePreferenceWrite::ShowTerminal && !Published[0].Value);
			FNativeChatPreferences Preferences; FString Error;
			Test->TestTrue(TEXT("Fresh read proves saved hidden Terminal and unchanged Studio"), LoadNativeChatPreferences(Preferences, Error, Paths.NativeIni) && !Preferences.bShowTerminal && Preferences.bShowStudio);
			ActivatePreference(RetainedControl.ToSharedRef());
			Test->TestFalse(TEXT("Child retained after owner destruction cannot start another save"), Service->IsBusy());
			Test->TestTrue(TEXT("Read-only canonical fixture established"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Paths.ReportIni, true));
			Panel = BuildNativePreferencesSettingsForTest(Service.ToSharedRef(), Paths.NativeIni, TAttribute<bool>::CreateLambda([this] { return bFixtureReportsAllowed; }));
			RefreshPreferenceAttributes(Panel.ToSharedRef());
			ReportControl = FindPreference(Panel.ToSharedRef(), "NativePreferences.AllowAgentIssueReports");
			if (!Test->TestTrue(TEXT("Actual report permission control is present and enabled"), ReportControl && ReportControl->IsEnabled())) { Cleanup(); return true; }
			ActivatePreference(ReportControl.ToSharedRef());
			Test->TestTrue(TEXT("Actual report switch admits its checked canonical save"), Service->IsBusy());
			++Step; return false;
		}
		if (Step == 2)
		{
			Test->TestEqual(TEXT("Write failure is explicit"), Service->GetState(), ENativePreferenceSaveState::Failed);
			Test->TestFalse(TEXT("Failure includes useful recovery text"), Service->GetMessage().IsEmpty());
			Test->TestEqual(TEXT("Failed persistence never changes live report policy"), Published.Num(), 1);
			CheckTypographyDraft();
			FString After; FFileHelper::LoadFileToString(After, *Paths.ReportIni);
			Test->TestEqual(TEXT("Failed report save preserves exact prior config"), After, ReportBefore);
			FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Paths.ReportIni, false);
			Test->TestEqual(TEXT("Failed save keeps the report switch at the prior policy"), StaticCastSharedPtr<SCheckBox>(ReportControl)->GetCheckedState(), ECheckBoxState::Checked);
			ActivatePreference(ReportControl.ToSharedRef());
			Test->TestTrue(TEXT("Same actual switch provides an explicit retry"), Service->IsBusy());
			++Step; return false;
		}
		if (Step == 3)
		{
			Test->TestEqual(TEXT("Successful retry publishes once"), Published.Num(), 2);
			CheckTypographyDraft();
			Test->TestEqual(TEXT("Only successful save updates the visible policy"), StaticCastSharedPtr<SCheckBox>(ReportControl)->GetCheckedState(), ECheckBoxState::Unchecked);
			FConfigFile File; FString Error; bool Disabled = false, Analytics = true, Crash = false; FString Other;
			Test->TestTrue(TEXT("Canonical setting persisted in its actual UE section/key"), ReadNativePreferenceIni(Paths.ReportIni, File, Error)
				&& File.GetBool(*Paths.ReportSection, TEXT("bDisableAgentIssueReports"), Disabled) && Disabled);
			Test->TestTrue(TEXT("No analytics or crash-reporting change"), File.GetBool(*Paths.ReportSection, TEXT("bEnableAnalytics"), Analytics) && !Analytics
				&& File.GetBool(*Paths.ReportSection, TEXT("bEnableCrashReporting"), Crash) && Crash);
			Test->TestTrue(TEXT("Unrelated config entries remain intact"), File.GetString(TEXT("Unrelated"), TEXT("Value"), Other) && Other == TEXT("preserve"));
			const FString Oversize = FString::ChrN(MaxNativePreferenceBytes + 1, TEXT('x'));
			FFileHelper::SaveStringToFile(Oversize, *Paths.ReportIni, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			Test->TestTrue(TEXT("Oversized input admitted only to bounded worker validation"), Service->Save(ENativePreferenceWrite::AllowAgentIssueReports, true));
			++Step; return false;
		}
		Test->TestEqual(TEXT("Oversize save refuses mutation"), Service->GetState(), ENativePreferenceSaveState::Failed);
		Test->TestEqual(TEXT("Oversize cannot publish enabled report policy"), Published.Num(), 2);
		Test->TestFalse(TEXT("Every publication stayed on game thread"), bPublishedOffThread);
		// Module shutdown drains one final admitted write but never calls UI observers.
		int32 AfterStop = 0; Service->Changed.AddLambda([&AfterStop] { ++AfterStop; });
		Test->TestTrue(TEXT("Final module-owned write admitted"), Service->Save(ENativePreferenceWrite::ShowStudio, false));
		const int32 BeforeStop = AfterStop;
		Service->Shutdown(); Service->Shutdown();
		Test->TestEqual(TEXT("Module stop publishes the admitted write after joining"), Published.Num(), 3);
		Test->TestEqual(TEXT("Module stop does not notify retired UI"), AfterStop, BeforeStop);
		Test->TestFalse(TEXT("Stopped service refuses later writes"), Service->Save(ENativePreferenceWrite::ShowTerminal, true));
		Cleanup(); return true;
	}
private:
	void CheckTypographyDraft()
	{
		RefreshPreferenceAttributes(WatchingPanel.ToSharedRef());
		if (Panel) RefreshPreferenceAttributes(Panel.ToSharedRef());
		Test->TestEqual(TEXT("General save/failure preserves unsaved reading draft"), WatchingReading->GetValue(), 11);
		Test->TestEqual(TEXT("General save/failure preserves unsaved code draft"), WatchingCode->GetValue(), 10);
		const auto Apply = FindPreference(WatchingPanel.ToSharedRef(), "NativePreferences.ApplySizes");
		Test->TestTrue(TEXT("Unapplied typography remains available to Apply"), Apply && Apply->IsEnabled());
		FNativeChatPreferences Saved; FString Error;
		Test->TestTrue(TEXT("General save never silently persists typography drafts"), LoadNativeChatPreferences(Saved, Error, Paths.NativeIni)
			&& Saved.ReadingTextSize == 10 && Saved.CodeTextSize == 9);
	}
	void Cleanup()
	{
		if (bClosed) return; bClosed = true;
		if (Release) Release->Trigger();
		if (Panel) ShutdownNativePreferencesSettings(Panel.ToSharedRef());
		if (WatchingPanel) ShutdownNativePreferencesSettings(WatchingPanel.ToSharedRef());
		if (Service) Service->Shutdown();
		Panel.Reset(); WatchingPanel.Reset(); WatchingReading.Reset(); WatchingCode.Reset(); RetainedControl.Reset(); ReportControl.Reset(); Service.Reset();
		if (Release) { FPlatformProcess::ReturnSynchEventToPool(Release); Release = nullptr; }
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Paths.ReportIni, false);
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	}
	FAutomationTestBase* Test;
	FNativePreferenceWritePaths Paths;
	FString Directory, ReportBefore;
	TSharedPtr<FNativePreferenceWrites> Service;
	TSharedPtr<SWidget> Panel, WatchingPanel, RetainedControl, ReportControl;
	TSharedPtr<SSpinBox<int32>> WatchingReading, WatchingCode;
	TArray<TPair<ENativePreferenceWrite, bool>> Published;
	FEvent* Release = nullptr;
	std::atomic<bool> bEntered{false}, bWaitTimedOut{false};
	int32 Step = 0;
	bool bFailed = false, bClosed = false, bPublishedOffThread = false, bFixtureReportsAllowed = true;
	double Started = FPlatformTime::Seconds();
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePreferenceWriteOwnership, "NeoStack.NativeChat.Settings.PreferenceWriteOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePreferenceWriteOwnership::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FPreferenceWriteCheck(this)); return true;
}
}
#endif
