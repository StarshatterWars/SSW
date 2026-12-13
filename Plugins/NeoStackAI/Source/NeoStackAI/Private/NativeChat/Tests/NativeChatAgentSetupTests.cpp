// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatAgentSetupSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "ACPSettings.h"
#include "AgentRuntime/CustomAgentConfiguration.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include <atomic>

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentSetupStateTest, "NeoStack.NativeChat.Settings.AgentSetupStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentSetupStateTest::RunTest(const FString&)
{
	FNativeAgentSetupSnapshot Row;
	Row.Family = ENativeAgentSetupFamily::Cloud;
	auto View = FormatNativeAgentSetup(Row, {});
	TestTrue(TEXT("Cloud recovery targets native account"), View.RecoverySection == TEXT("Account"));
	TestFalse(TEXT("Cloud never needs an external executable probe"), View.bCanCheckFiles);
	TestTrue(TEXT("Signed-out account is not shown authenticated"), View.Authentication.ToString().Contains(TEXT("signed out")));
	Row.bSignedIn = true;
	View = FormatNativeAgentSetup(Row, {});
	TestTrue(TEXT("Cached sign-in does not certify cloud completions"), View.Authentication.ToString().Contains(TEXT("not tested")));
	Row.bAccountUnreachable = true;
	TestTrue(TEXT("Network loss does not become missing login guidance"), FormatNativeAgentSetup(Row, {}).Authentication.ToString().Contains(TEXT("unreachable")));
	Row.Family = ENativeAgentSetupFamily::LocalByok; Row.ConfiguredProviders = 2;
	View = FormatNativeAgentSetup(Row, {});
	TestTrue(TEXT("Local/BYOK navigates to providers"), View.RecoverySection == TEXT("Providers"));
	TestTrue(TEXT("Configured endpoint is not labeled reachable"), View.Configuration.ToString().Contains(TEXT("endpoint: 2")) && View.Configuration.ToString().Contains(TEXT("not tested")));
	Row.ConfiguredProviders = 0;
	TestTrue(TEXT("Missing local configuration is actionable"), FormatNativeAgentSetup(Row, {}).Configuration.ToString().Contains(TEXT("No enabled provider")));
	Row.Family = ENativeAgentSetupFamily::Registry; Row.bEnabled = true; Row.bSupported = false;
	Row.Distribution = FText::FromString(TEXT("uvx-only distribution is not supported")); Row.Files.RuntimeExecutable = TEXT("fixture-hostd.exe");
	View = FormatNativeAgentSetup(Row, {});
	TestTrue(TEXT("Registry enabled state is explicitly saved configuration"), View.Configuration.ToString().Contains(TEXT("Saved as enabled")));
	TestTrue(TEXT("Unsupported distribution remains visible"), View.Authentication.ToString().Contains(TEXT("cannot be launched")));
	TestTrue(TEXT("Opening does not invent a file check"), View.Runtime.ToString().Contains(TEXT("has not been checked")));
	FNativeAgentProbeResult Found; Found.bRuntimeChecked = Found.bRuntimeFound = true;
	View = FormatNativeAgentSetup(Row, Found);
	TestTrue(TEXT("A found runtime is not certified as launchable"), View.Runtime.ToString().Contains(TEXT("file found")) && View.Runtime.ToString().Contains(TEXT("not tested")));
	TestTrue(TEXT("No implicit CLI authentication claim"), View.Authentication.ToString().Contains(TEXT("Login is not checked")));
	Found.bRuntimeFound = false;
	TestTrue(TEXT("Missing runtime supplies plugin/override recovery"), FormatNativeAgentSetup(Row, Found).Runtime.ToString().Contains(TEXT("not found")));
	FACPAgentSettingsEntry Entry;
	Entry.AgentName = TEXT("Private adapter"); Entry.ExecutablePath.FilePath = TEXT("C:/fixture/adapter.exe");
	Entry.ApiKey = TEXT("fixture-secret-never-in-diagnostics"); Entry.Arguments = {TEXT("--token"), TEXT("fixture-secret-argument")};
	Entry.EnvironmentVariables.Add(TEXT("SECRET"), TEXT("fixture-secret-environment"));
	Row = CaptureNativeCustomAgentSetup(Entry, 0, TEXT("fixture-hostd.exe"));
	TestEqual(TEXT("Custom sign-in targets the exact runtime provider ID"), Row.AuthProviderId, NeoStackCustomAgents::CustomProviderId(Entry.AgentName));
	View = FormatNativeAgentSetup(Row, Found);
	TestTrue(TEXT("Custom executable recovery opens native Advanced settings"), View.RecoverySection == TEXT("Advanced"));
	TestTrue(TEXT("Custom adapters do not inherit a presumed CLI login scheme"), View.Authentication.ToString().Contains(TEXT("depends on this custom adapter"))
		&& View.Authentication.ToString().Contains(TEXT("Login is not checked")) && !View.Authentication.ToString().Contains(TEXT("existing login")));
	TestEqual(TEXT("Custom file lookup receives only executable"), Row.Files.AgentExecutable, Entry.ExecutablePath.FilePath);
	const FString AllSnapshotText = Row.Id + Row.Name + Row.RegistryId + Row.AuthProviderId + Row.Website + Row.Repository + Row.Distribution.ToString()
		+ Row.Files.AgentId + Row.Files.RuntimeExecutable + Row.Files.AgentExecutable + Row.StoredOnlyFields
		+ View.Configuration.ToString() + View.Runtime.ToString() + View.Authentication.ToString() + View.ProjectTools.ToString();
	TestFalse(TEXT("Real custom snapshot conversion excludes key, command arguments and environment"), AllSnapshotText.Contains(TEXT("fixture-secret")));
	Entry.ExecutablePath.FilePath.Empty();
	TestFalse(TEXT("Incomplete custom definition is not considered configured"), CaptureNativeCustomAgentSetup(Entry, 0, FString()).bEnabled);
	for (const TCHAR* Url : {TEXT("https://example.test/docs"), TEXT("http://example.test/agent?guide=1")})
		TestTrue(TEXT("HTTP documentation links accepted"), IsNativeAgentDocumentationUrl(Url));
	for (const TCHAR* Url : {TEXT("file:///C:/run.exe"), TEXT("javascript:alert(1)"), TEXT("https://"), TEXT("https:///evil"), TEXT("https://user:secret@example.test"), TEXT("https://example.test\n/run"), TEXT("https://example.test\\run")})
		TestFalse(TEXT("Executable, credential-bearing and malformed URLs rejected"), IsNativeAgentDocumentationUrl(Url));
	return true;
}

namespace
{
struct FSetupProbeGate
{
	FEventRef Started{EEventMode::ManualReset}; FEventRef Release{EEventMode::ManualReset};
	std::atomic<bool> bCanceled{false}, bOnGameThread{false}, bFinished{false};
};
bool WaitProbe(FNativeAgentSetupProbe& Probe)
{
	const double End = FPlatformTime::Seconds() + 5;
	while (Probe.IsPending() && FPlatformTime::Seconds() < End) { Probe.Poll(FPlatformTime::Seconds()); FPlatformProcess::Sleep(0.001f); }
	return !Probe.IsPending();
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentSetupLifecycleTest, "NeoStack.NativeChat.Settings.AgentSetupProbeLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentSetupLifecycleTest::RunTest(const FString&)
{
	FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Isolated worker starts"), Jobs.Start(1, 4))) return false;
	FNativeAgentSetupProbe Probe;
	FNativeAgentProbeInput Input{TEXT("fixture-a"), TEXT("old-hostd"), TEXT("old-adapter")}; Probe.SetInput(Input);
	const auto Gate = MakeShared<FSetupProbeGate, ESPMode::ThreadSafe>();
	Probe.Start(Jobs, [Gate](const FNativeAgentProbeInput&, const FBackgroundJobCancellation& Cancellation)
	{
		Gate->bOnGameThread.store(IsInGameThread()); Gate->Started->Trigger(); Gate->Release->Wait(5000);
		Gate->bCanceled.store(Cancellation.IsCancelled()); Gate->bFinished.store(true);
		FNativeAgentProbeResult Result; Result.bAgentChecked = Result.bAgentFound = true; return Result;
	});
	const bool Started = Gate->Started->Wait(5000);
	TestTrue(TEXT("Real worker reaches controlled old-config check"), Started);
	if (!Started) { Gate->Release->Trigger(); Jobs.Shutdown(); return false; }
	Input.AgentExecutable = TEXT("changed-adapter");
	TestTrue(TEXT("Same agent's changed executable invalidates its generation"), Probe.SetInput(Input));
	TestFalse(TEXT("Configuration change returns without waiting for running IO"), Gate->bFinished.load());
	TestFalse(TEXT("Changed configuration has no inherited result"), Probe.GetResult().IsSet());
	TestTrue(TEXT("Fresh configuration can queue another check"), Probe.Start(Jobs, [](const FNativeAgentProbeInput& Snapshot, const FBackgroundJobCancellation&)
	{
		FNativeAgentProbeResult Result; Result.bAgentChecked = true;
		Result.ResolvedAgentPath = Snapshot.AgentExecutable; return Result;
	}));
	Gate->Release->Trigger();
	TestTrue(TEXT("Fresh check completes"), WaitProbe(Probe));
	TestTrue(TEXT("Old running check observes cancellation"), Gate->bCanceled.load());
	TestFalse(TEXT("Probe runs off the game thread"), Gate->bOnGameThread.load());
	TestTrue(TEXT("Late found result cannot override fresh missing result"), Probe.GetResult() && !Probe.GetResult()->bAgentFound
		&& Probe.GetResult()->ResolvedAgentPath == TEXT("changed-adapter"));
	const auto CloseGate = MakeShared<FSetupProbeGate, ESPMode::ThreadSafe>();
	Probe.Start(Jobs, [CloseGate](const FNativeAgentProbeInput&, const FBackgroundJobCancellation& Cancellation)
	{
		CloseGate->Started->Trigger(); CloseGate->Release->Wait(5000); CloseGate->bCanceled.store(Cancellation.IsCancelled());
		CloseGate->bFinished.store(true); return FNativeAgentProbeResult();
	});
	const bool CloseStarted = CloseGate->Started->Wait(5000); TestTrue(TEXT("Close fixture starts"), CloseStarted);
	Probe.Shutdown();
	TestFalse(TEXT("Closing the page does not wait for its running job"), CloseGate->bFinished.load());
	TestFalse(TEXT("Shutdown rejects new checks"), Probe.Start(Jobs));
	CloseGate->Release->Trigger(); Jobs.Shutdown();
	TestTrue(TEXT("Close invalidates the running check"), CloseGate->bCanceled.load());
	TestFalse(TEXT("No late result can publish into the closed probe"), Probe.Poll(FPlatformTime::Seconds()));
	TestFalse(TEXT("Closed probe owns no result"), Probe.GetResult().IsSet());
	FNativeAgentSetupProbe Rejected; Rejected.SetInput(Input); Rejected.Start(Jobs);
	TestTrue(TEXT("Unavailable queue completes without starting work"), Rejected.Poll(FPlatformTime::Seconds()));
	TestTrue(TEXT("Unavailable queue is reported instead of indefinite checking"), Rejected.GetMessage().ToString().Contains(TEXT("unavailable")) && !Rejected.IsPending());
	if (!TestTrue(TEXT("Worker can restart for bounded local file fixture"), Jobs.Start(1, 4))) return false;
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat/Tests") / (FGuid::NewGuid().ToString() + TEXT(".txt"));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	if (TestTrue(TEXT("Create inert file, never an executable process"), FFileHelper::SaveStringToFile(TEXT("not a runnable agent"), *Path)))
	{
		FNativeAgentSetupProbe FileProbe; FileProbe.SetInput({TEXT("fixture-file"), Path, Path}); FileProbe.Start(Jobs);
		TestTrue(TEXT("Production file checker completes"), WaitProbe(FileProbe));
		TestTrue(TEXT("File existence is measured without running it"), FileProbe.GetResult() && FileProbe.GetResult()->bRuntimeFound && FileProbe.GetResult()->bAgentFound);
		FNativeAgentProbeInput ExactInput{TEXT("fixture-file"), Path, Path};
		ExactInput.bExactAgentFile = true;
		TestTrue(TEXT("Changing from resolver lookup to exact override invalidates the probe"), FileProbe.SetInput(ExactInput));
		FileProbe.Start(Jobs);
		TestTrue(TEXT("Exact override check completes"), WaitProbe(FileProbe));
		TestTrue(TEXT("Existing exact override file is found without launching it"), FileProbe.GetResult() && FileProbe.GetResult()->bAgentFound
			&& FileProbe.GetResult()->ResolvedAgentPath == Path);
		ExactInput.AgentExecutable += TEXT(".missing");
		FileProbe.SetInput(ExactInput); FileProbe.Start(Jobs);
		TestTrue(TEXT("Missing exact override check completes"), WaitProbe(FileProbe));
		TestTrue(TEXT("Missing exact override does not become a resolver hit"), FileProbe.GetResult() && FileProbe.GetResult()->bAgentChecked
			&& !FileProbe.GetResult()->bAgentFound && FileProbe.GetResult()->ResolvedAgentPath.IsEmpty());
		FileProbe.Shutdown(); IFileManager::Get().Delete(*Path, false, true);
	}
	FNativeAgentSetupProbe Timed; Timed.SetInput(Input);
	const auto TimeGate = MakeShared<FSetupProbeGate, ESPMode::ThreadSafe>();
	Timed.Start(Jobs, [TimeGate](const FNativeAgentProbeInput&, const FBackgroundJobCancellation& Cancellation)
	{
		TimeGate->Started->Trigger(); TimeGate->Release->Wait(5000); TimeGate->bCanceled.store(Cancellation.IsCancelled()); return FNativeAgentProbeResult();
	});
	TestTrue(TEXT("Timeout fixture starts"), TimeGate->Started->Wait(5000));
	TestTrue(TEXT("Finite deadline publishes a timeout"), Timed.Poll(FPlatformTime::Seconds() + 60));
	TestTrue(TEXT("Timed-out view stops checking with truthful message"), !Timed.IsPending() && Timed.GetMessage().ToString().Contains(TEXT("may still be finishing")));
	TimeGate->Release->Trigger(); Jobs.Shutdown();
	TestTrue(TEXT("Deadline cancels outstanding eligibility"), TimeGate->bCanceled.load());
	return true;
}

namespace
{
TSharedPtr<SWidget> FindSetupWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	auto Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto Match = FindSetupWidget(Children->GetChildAt(I), Tag)) return Match;
	return nullptr;
}
class FSetupRenderCheck final : public IAutomationLatentCommand
{
public:
	FSetupRenderCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InRoot, TSharedRef<SWidget> InPage, TWeakPtr<SWidget> InSavedFocus)
		: Test(InTest), Window(InWindow), Root(InRoot), Page(InPage), SavedFocus(InSavedFocus)
	{ SavedScale = FSlateApplication::Get().GetApplicationScale(); SetScale(1.f); }
	~FSetupRenderCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started < 0.4) return false;
		const auto Size = Root->GetCachedGeometry().GetLocalSize(); const FVector2D Target(320, 540);
		if (!Size.Equals(Target, 4) && FPlatformTime::Seconds() - Started < 2)
		{
			if (!bAdjusted && Size.X > 0 && Size.Y > 0) { Window->Resize(Window->GetClientSizeInScreen() + (Target - Size) * Scale); bAdjusted = true; }
			return false;
		}
		Test->TestTrue(TEXT("Setup diagnostics renders at logical 320px width"), Size.Equals(Target, 4));
		Test->TestFalse(TEXT("Opening a rendered setup page performs no local check"), NativeAgentSetupPendingForTest(Page));
		for (FName Tag : {FName(TEXT("NativeSettings.AgentSetup.Picker")), FName(TEXT("NativeSettings.AgentSetup.Check")), FName(TEXT("NativeSettings.AgentSetup.Recovery"))})
		{
			const auto Control = FindSetupWidget(Page, Tag);
			if (!Test->TestTrue(TEXT("Setup control exists"), Control.IsValid())) continue;
			const auto& Geometry = Control->GetCachedGeometry(); const auto& Bounds = Root->GetCachedGeometry();
			const auto Start = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition()), End = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize());
			Test->TestTrue(TEXT("Setup control fits narrow panel without horizontal clipping"), Start.X >= -1 && End.X <= Size.X + 1 && Geometry.GetLocalSize().X > 0 && Geometry.GetLocalSize().Y > 0);
		}
		TArray<FColor> Pixels; FIntVector PixelSize;
		if (Test->TestTrue(TEXT("Capture narrow setup page"), FSlateApplication::Get().TakeScreenshot(Root, Pixels, PixelSize)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / (Stage == 0 ? TEXT("NativeChat/agent-setup320.png") : TEXT("NativeChat/agent-setup320-dpi125.png")); IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save setup screenshot"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), PixelSize.X, PixelSize.Y)));
		}
		if (Stage++ == 0) { SetScale(1.25f); return false; }
		Cleanup(); return true;
	}
private:
	void SetScale(float Value)
	{
		FSlateApplication::Get().SetApplicationScale(Value); Scale = Window->GetDPIScaleFactor() * Value;
		Window->Resize(FVector2D(320, 540) * Scale); Started = FPlatformTime::Seconds(); bAdjusted = false;
	}
	void Cleanup()
	{
		if (bCleaned) return;
		bCleaned = true; ShutdownNativeAgentSetupForTest(Page);
		if (!FSlateApplication::IsInitialized()) return;
		Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window);
		FSlateApplication::Get().SetApplicationScale(SavedScale);
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test; TSharedRef<SWindow> Window; TSharedRef<SWidget> Root, Page;
	TWeakPtr<SWidget> SavedFocus;
	double Started = FPlatformTime::Seconds(); float Scale = 1, SavedScale = 1; int32 Stage = 0; bool bAdjusted = false, bCleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentSetupRenderingTest, "NeoStack.NativeChat.AgentSetupNarrowRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAgentSetupRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	const TWeakPtr<SWidget> SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	FNativeAgentSetupSnapshot Row; Row.Id = TEXT("fixture:adapter"); Row.Name = TEXT("A custom adapter with a long descriptive name");
	Row.Family = ENativeAgentSetupFamily::CustomExecutable; Row.bEnabled = true; Row.Files = {Row.Id, TEXT("fixture-hostd"), TEXT("fixture-adapter")};
	Row.bMcpRunning = true; Row.McpPort = 9315;
	auto Page = BuildNativeAgentSetupSettingsForTest({Row});
	auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)[Page];
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Agent setup narrow test"))).ClientSize(FVector2D(320, 540)).MinWidth(240).MinHeight(240)[Root];
	FSlateApplication::Get().AddWindow(Window); ADD_LATENT_AUTOMATION_COMMAND(FSetupRenderCheck(this, Window, Root, Page, SavedFocus)); return true;
}
}
#endif
