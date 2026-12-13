// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace CrashHistoryStateTestsPrivate
{
constexpr EAutomationTestFlags CpuFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const FString ValidHistory = TEXT("[{\"crashId\":\"Crash-Owned\",\"timestamp\":\"2000-01-01T00:00:00Z\",\"crashType\":\"Assert\",\"errorMessage\":\"Owned fixture only\",\"callstackSummary\":\"Frame A\\nFrame B\",\"fullLogSent\":false}]");

// No recursive cleanup or ACL edits. Only this fresh UUID folder and its exact
// test file are mutated; the project's real crash-history folder is never opened.
struct FOwnedCrashHistoryFile
{
	FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/CrashHistoryState") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FString Path = Directory / TEXT("history.json");
	bool bOwned = false;
	FOwnedCrashHistoryFile()
	{
		bOwned = !IFileManager::Get().DirectoryExists(*Directory) && IFileManager::Get().MakeDirectory(*Directory, true);
	}
	~FOwnedCrashHistoryFile()
	{
		if (!bOwned) return;
		IFileManager::Get().Delete(*Path, false, false, true);
		IFileManager::Get().DeleteDirectory(*Directory, false, false);
	}
	bool Write(const FString& Text) const { return bOwned && FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM); }
	bool Remove() const { return bOwned && IFileManager::Get().Delete(*Path, false, false, true); }
	NeoStackNativeChat::FMaintenanceCrashHistory Read() const
	{
		return NeoStackNativeChat::ProjectMaintenanceCrashHistory(FNSAICrashReporter::ReadCrashHistoryFile(Path, [] { return false; }));
	}
};

NeoStackNativeChat::FMaintenanceCrashHistory Project(const FString& Json)
{
	FNSAICrashHistoryRead Read; Read.State = ENSAICrashHistoryReadState::Readable; Read.Json = Json;
	return NeoStackNativeChat::ProjectMaintenanceCrashHistory(MoveTemp(Read));
}

TSharedPtr<SWidget> FindCrashStateWidget(const TSharedRef<SWidget>& Root, FName Tag, int32& Remaining)
{
	if (--Remaining < 0 || !Root->GetVisibility().IsVisible()) return nullptr;
	if (Root->GetTag() == Tag) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindCrashStateWidget(Children->GetChildAt(Index), Tag, Remaining)) return Found;
	return nullptr;
}
TSharedPtr<SWidget> FindCrashStateWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	int32 Remaining = 2000; return FindCrashStateWidget(Root, Tag, Remaining);
}
// Direct retained-control delivery deliberately bypasses Slate's cached enabled
// state so the callback itself must reject a retired or destroyed owner.
void PressRetained(const TSharedPtr<SWidget>& Button)
{
	if (!Button) return;
	const FKeyEvent Event(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
	Button->OnKeyDown(Button->GetCachedGeometry(), Event); Button->OnKeyUp(Button->GetCachedGeometry(), Event);
}

class FCrashHistoryStateRender final : public IAutomationLatentCommand
{
public:
	explicit FCrashHistoryStateRender(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		bReady = File.bOwned && File.Write(ValidHistory) && Jobs.Start(1, 4);
		if (!bReady) { Test->AddError(TEXT("Owned crash-history fixture could not initialize.")); return; }
		Panel = NeoStackNativeChat::BuildNativeCrashesSettingsForTest(File.Path, [this](const FString& Id)
		{
			++Requests; LastRequestedId = Id; return bAccept;
		}, Jobs);
		Root = SNew(SBox).Padding(8)[Panel.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned crash-history state test"))).ClientSize(FVector2D(320, 500))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FCrashHistoryStateRender() { Cleanup(); }
	bool Update() override
	{
		if (!bReady) { Cleanup(); return true; }
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 30) { Test->AddError(FString::Printf(TEXT("Crash history state fixture timed out at stage %d: %s"), Stage, *Status())); Capture(TEXT("failure")); Cleanup(); return true; }
		if (Now - Changed < 0.15) return false;
		const auto Report = Find(TEXT("NativeSettings.Crash.Report"));
		switch (Stage)
		{
		case 0:
			if (!Report || !Report->IsEnabled() || !ReadyToRefresh()) return false;
			Test->TestEqual(TEXT("Opening and reading history never requests a report"), Requests, 0);
			Capture(TEXT("ready-320")); Retired = Report;
			if (!Write(TEXT("{broken"))) return true;
			if (!Refresh()) { Capture(TEXT("input-failure")); Cleanup(); return true; } PressRetained(Retired);
			Test->TestEqual(TEXT("Starting refresh immediately retires retained Send action"), Requests, 0); break;
		case 1:
			if (!Status().Contains(TEXT("invalid format")) || Report || !ReadyToRefresh()) return false;
			PressRetained(Retired); Test->TestEqual(TEXT("Malformed history cannot leave the old report action live"), Requests, 0);
			Capture(TEXT("malformed-320")); if (!Write(TEXT("[]"))) return true; if (!Refresh()) { Capture(TEXT("input-failure")); Cleanup(); return true; } break;
		case 2:
			if (!Status().Contains(TEXT("contains no records")) || !ReadyToRefresh()) return false;
			Test->TestFalse(TEXT("Valid empty history has no report controls"), Report.IsValid());
			if (!Write(FString())) return true; if (!Refresh()) { Capture(TEXT("input-failure")); Cleanup(); return true; } break;
		case 3:
			if (!Status().Contains(TEXT("file is empty")) || !ReadyToRefresh()) return false;
			Capture(TEXT("empty-file-320")); if (!Test->TestTrue(TEXT("Only the owned history file is removed"), File.Remove())) { Cleanup(); return true; }
			if (!Refresh()) { Capture(TEXT("input-failure")); Cleanup(); return true; } break;
		case 4:
			if (!Status().Contains(TEXT("No crash history file exists")) || !ReadyToRefresh()) return false;
			if (!Write(ValidHistory)) return true; if (!Refresh()) { Capture(TEXT("input-failure")); Cleanup(); return true; } break;
		case 5:
			if (!Report || !Report->IsEnabled()) return false;
			PressRetained(Retired);
			Test->TestEqual(TEXT("A new record with the same ID cannot revive a retired control"), Requests, 0);
			if (!PressVisible(Report)) { Capture(TEXT("input-failure")); Cleanup(); return true; }
			Test->TestEqual(TEXT("Only the explicit current Send click reaches the fixture sink"), Requests, 1);
			Test->TestEqual(TEXT("The exact current crash ID reaches the request sink"), LastRequestedId, FString(TEXT("Crash-Owned"))); break;
		case 6:
			if (!Status().Contains(TEXT("request was not accepted")) || !Report || !Report->IsEnabled()) return false;
			Capture(TEXT("rejected-320")); bAccept = true; Accepted = Report; if (!PressVisible(Report)) { Capture(TEXT("input-failure")); Cleanup(); return true; } PressRetained(Accepted);
			Test->TestEqual(TEXT("An admitted request cannot be double-clicked through a retained button"), Requests, 2); break;
		case 7:
		{
			if (!Find(TEXT("NativeSettings.Crash.Requested")) || Report || !Status().Contains(TEXT("Report requested."))) return false;
			const auto SavedHistory = File.Read();
			Test->TestTrue(TEXT("Known admission survives a refresh even without a persisted request flag"), SavedHistory.Records.Num() == 1 && !SavedHistory.Records[0].bFullLogSent);
			Test->TestTrue(TEXT("Request status explicitly withholds delivery acknowledgement"), Status().Contains(TEXT("Upload completion is not verified")));
			Capture(TEXT("requested-320")); Window->Resize(FVector2D(960, 500) * Window->GetDPIScaleFactor()); break;
		}
		case 8:
			if (!ReadyToRefresh()) return false;
			Capture(TEXT("requested-960"));
			if (!Write(ValidHistory.Replace(TEXT("Owned fixture only"), TEXT("A replacement record")))) return true;
			if (!Refresh()) { Capture(TEXT("input-failure")); Cleanup(); return true; } break;
		case 9:
			if (!Report || !Report->IsEnabled()) return false;
			PressRetained(Accepted);
			Test->TestEqual(TEXT("Changed record content does not inherit a previous request action"), Requests, 2);
			Retired = Report;
			Root->SetContent(SNullWidget::NullWidget); Panel.Reset();
			PressRetained(Retired);
			Test->TestEqual(TEXT("Retained Send control cannot call after its panel is destroyed"), Requests, 2);
			Cleanup(); return true;
		}
		++Stage; Changed = Now; return false;
	}
private:
	TSharedPtr<SWidget> Find(FName Tag) const { return Panel ? FindCrashStateWidget(Panel.ToSharedRef(), Tag) : nullptr; }
	FString Status() const
	{
		const auto Label = Find(TEXT("NativeSettings.Maintenance.Status"));
		return Label ? StaticCastSharedPtr<STextBlock>(Label)->GetText().ToString() : FString();
	}
	bool Write(const FString& Text)
	{
		const FTCHARToUTF8 Utf8(*Text);
		if (Test->TestTrue(TEXT("Owned crash fixture write succeeds"), File.Write(Text))
			&& Test->TestEqual(TEXT("Owned fixture bytes match the exact requested transition"), IFileManager::Get().FileSize(*File.Path), static_cast<int64>(Utf8.Length()))) return true;
		Capture(TEXT("write-failure")); Cleanup(); return false;
	}
	bool ReadyToRefresh() const
	{
		const auto Button = Find(TEXT("NativeSettings.Maintenance.Refresh"));
		return Button && Button->IsEnabled() && Button->GetCachedGeometry().GetLocalSize().Y > 0;
	}
	bool PressVisible(const TSharedPtr<SWidget>& Button)
	{
		if (!Test->TestTrue(TEXT("Current native action exists"), Button.IsValid())) return false;
		if (!Test->TestTrue(TEXT("Current native action is enabled before keyboard delivery"), Button->IsEnabled())) return false;
		FSlateApplication::Get().SetKeyboardFocus(Button);
		if (!Test->TestTrue(TEXT("Keyboard focus belongs to the exact action before Enter"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Button)) return false;
		const FKeyEvent Event(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Event);
		const bool Up = FSlateApplication::Get().ProcessKeyUpEvent(Event);
		Test->AddInfo(FString::Printf(TEXT("CrashHistory input stage=%d tag=%s keyDown=%d keyUp=%d fileBytes=%lld"), Stage, *Button->GetTag().ToString(), Down, Up, IFileManager::Get().FileSize(*File.Path)));
		return Test->TestTrue(TEXT("Enter down and up are handled by the focused native action"), Down && Up);
	}
	bool Refresh()
	{
		return PressVisible(Find(TEXT("NativeSettings.Maintenance.Refresh")))
			&& Test->TestTrue(TEXT("Real Refresh action synchronously begins a new history read"), Status().StartsWith(TEXT("Reading crash history...")));
	}
	void Capture(const FString& Case)
	{
		if (!Root) return;
		TArray<FColor> Pixels; FIntVector Size;
		const bool Captured = FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size);
		if (!Test->TestTrue(TEXT("Crash history states render real pixels"), Captured && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("crash-history-") + Case + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Crash history capture saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
			if (Root) Root->SetContent(SNullWidget::NullWidget);
			if (Window) Window->SetContent(SNullWidget::NullWidget);
		}
		Panel.Reset(); Root.Reset(); Retired.Reset(); Accepted.Reset();
		// Drop widgets/cancel their scope before draining this fixture's workers.
		Jobs.Shutdown();
		if (Window && FSlateApplication::IsInitialized()) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset();
		if (FSlateApplication::IsInitialized()) if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	FOwnedCrashHistoryFile File;
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	TSharedPtr<SWidget> Panel, Retired, Accepted;
	TSharedPtr<SBox> Root;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> SavedFocus;
	FString LastRequestedId;
	int32 Stage = 0, Requests = 0;
	bool bReady = false, bCleaned = false, bAccept = false;
	double Started = FPlatformTime::Seconds(), Changed = Started;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashHistoryFilesTest, "NeoStack.NativeChat.CrashHistory.FileStates", CrashHistoryStateTestsPrivate::CpuFlags)
bool FNativeCrashHistoryFilesTest::RunTest(const FString&)
{
	using namespace CrashHistoryStateTestsPrivate; using namespace NeoStackNativeChat;
	FOwnedCrashHistoryFile File;
	if (!TestTrue(TEXT("Unique owned crash-history directory created"), File.bOwned)) return false;
	TestTrue(TEXT("Missing is distinct from a successful empty history"), File.Read().State == EMaintenanceCrashHistoryState::Missing);
	if (!TestTrue(TEXT("Owned empty file written"), File.Write(FString()))) return false;
	TestTrue(TEXT("A zero-byte file is not proof of no records"), File.Read().State == EMaintenanceCrashHistoryState::EmptyFile);
	if (!TestTrue(TEXT("Owned valid empty history written"), File.Write(TEXT("[]")))) return false;
	TestTrue(TEXT("An actual JSON empty array is a successful empty history"), File.Read().State == EMaintenanceCrashHistoryState::EmptyHistory);
	if (!TestTrue(TEXT("Owned malformed file written"), File.Write(TEXT("[broken")))) return false;
	TestTrue(TEXT("Malformed data is explicit"), File.Read().State == EMaintenanceCrashHistoryState::Malformed);
	if (!TestTrue(TEXT("Owned valid history written"), File.Write(ValidHistory))) return false;
	const auto Read = File.Read();
	TestTrue(TEXT("A complete valid record is loaded"), Read.State == EMaintenanceCrashHistoryState::Ready && Read.Records.Num() == 1);
#if PLATFORM_WINDOWS
	HANDLE Locked = ::CreateFileW(*File.Path, GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (TestTrue(TEXT("Owned fixture file exclusively locked"), Locked != INVALID_HANDLE_VALUE))
	{
		const auto Blocked = File.Read(); ::CloseHandle(Locked);
		TestTrue(TEXT("A real sharing/read failure is Unreadable, never Missing or Empty"), Blocked.State == EMaintenanceCrashHistoryState::Unreadable);
	}
#endif
	TestTrue(TEXT("A directory at the file path is unreadable history, not absent"),
		FNSAICrashReporter::ReadCrashHistoryFile(File.Directory, [] { return false; }).State == ENSAICrashHistoryReadState::Unreadable);
	if (!TestTrue(TEXT("Owned oversized file written"), File.Write(FString::ChrN(FNSAICrashReporter::MaxHistoryReadBytes + 1, TEXT('x'))))) return false;
	TestTrue(TEXT("File size bound is enforced before allocating payload"), File.Read().State == EMaintenanceCrashHistoryState::TooLarge);
	if (!TestTrue(TEXT("Owned chunked file written"), File.Write(FString::ChrN(256 * 1024, TEXT('x'))))) return false;
	int32 Checks = 0;
	const auto Cancelled = FNSAICrashReporter::ReadCrashHistoryFile(File.Path, [&Checks] { return ++Checks >= 4; });
	TestTrue(TEXT("Cancellation between bounded reads discards payload"), Cancelled.State == ENSAICrashHistoryReadState::Cancelled && Cancelled.Json.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashHistorySchemaTest, "NeoStack.NativeChat.CrashHistory.SchemaAndRequestProjection", CrashHistoryStateTestsPrivate::CpuFlags)
bool FNativeCrashHistorySchemaTest::RunTest(const FString&)
{
	using namespace CrashHistoryStateTestsPrivate; using namespace NeoStackNativeChat;
	for (const FString& Invalid : { FString(TEXT(" ")), FString(TEXT("{}")), FString(TEXT("[null]")),
		FString(TEXT("[{\"crashId\":\"..\"}]")), FString(TEXT("[{\"crashId\":\"../other\"}]")),
		FString(TEXT("[{\"crashId\":\"same\"},{\"crashId\":\"same\"}]")), FString(TEXT("[{\"crashId\":\"one\",\"fullLogSent\":\"false\"}]")),
		FString(TEXT("[{\"crashId\":\"one\",\"errorMessage\":42}]")) })
	{
		const auto Result = Project(Invalid);
		TestTrue(TEXT("Malformed schema never publishes partial actionable records"), Result.State == EMaintenanceCrashHistoryState::Malformed && Result.Records.IsEmpty());
	}
	const FString Deep = TEXT("[{\"crashId\":\"one\",\"ignored\":") + FString::ChrN(20000, TEXT('[')) + TEXT("0")
		+ FString::ChrN(20000, TEXT(']')) + TEXT("}]");
	TestTrue(TEXT("A small deeply nested unknown field is rejected before allocating a recursive DOM"), Project(Deep).State == EMaintenanceCrashHistoryState::Malformed);
	const FString QuotedBrackets = TEXT("[{\"crashId\":\"escaped\",\"errorMessage\":\"") + FString::ChrN(1000, TEXT('['))
		+ TEXT("\\\"quoted\\\"") + FString::ChrN(1000, TEXT(']')) + TEXT("\"}]");
	TestTrue(TEXT("Escaped quotes and bracket text do not count as nested containers"), Project(QuotedBrackets).State == EMaintenanceCrashHistoryState::Ready);
	const auto CaseDistinct = Project(TEXT("[{\"crashId\":\"Case\"},{\"crashId\":\"case\"}]"));
	TestEqual(TEXT("Crash identities retain exact case"), CaseDistinct.Records.Num(), 2);
	const auto Requested = Project(ValidHistory.Replace(TEXT("false"), TEXT("true")));
	if (TestEqual(TEXT("Legacy report flag record parses"), Requested.Records.Num(), 1))
	{
		TestTrue(TEXT("Legacy fullLogSent is only a request projection"), Requested.Records[0].bFullLogSent);
		TestEqual(TEXT("Complete diagnostic text survives projection"), Requested.Records[0].Detail, FString(TEXT("Owned fixture only\nFrame A\nFrame B")));
	}
	FString Many = TEXT("[");
	for (int32 Index = 0; Index < 257; ++Index)
	{
		if (Index) Many += TEXT(",");
		Many += FString::Printf(TEXT("{\"crashId\":\"owned-%d\"}"), Index);
	}
	Many += TEXT("]");
	TestTrue(TEXT("Imported record count is bounded without publishing partial results"), Project(Many).State == EMaintenanceCrashHistoryState::Malformed);
	TestFalse(TEXT("Ready copy makes no delivery claim"), DescribeMaintenanceCrashHistory(EMaintenanceCrashHistoryState::Ready).ToString().Contains(TEXT("delivered")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashHistoryStateRenderingTest, "NeoStack.NativeChat.CrashHistory.StateAndRequestRendering", CrashHistoryStateTestsPrivate::CpuFlags | EAutomationTestFlags::NonNullRHI)
bool FNativeCrashHistoryStateRenderingTest::RunTest(const FString&)
{
	using namespace CrashHistoryStateTestsPrivate;
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FCrashHistoryStateRender(this));
	return true;
}
#endif
