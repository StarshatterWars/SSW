// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatRuntimeInstall.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

#include <atomic>

namespace
{
// The install step inside the real chat page, drawn by the real renderer:
// what it hides, what it leaves alive, that it fits a narrow dock and a wide
// one in every state, and that it lifts the moment a runtime resolves.
class FRuntimeGateRender final : public IAutomationLatentCommand
{
public:
	explicit FRuntimeGateRender(FAutomationTestBase* InTest) : Test(InTest)
	{
		using namespace NeoStackNativeChat;
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (!Jobs.Start(1, 4)) { Test->AddError(TEXT("Owned install worker could not start.")); return; }
		Pin(NeoStackRuntimeBundle::EState::Missing);
		Page = CreateStoredHistoryForTest(TEXT("isolated-runtime-gate"));
		Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(0)[Page.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native runtime install step"))).ClientSize(FVector2D(320, 480))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	~FRuntimeGateRender() override { Cleanup(); }

	bool Update() override
	{
		using namespace NeoStackNativeChat;
		if (!Page) return true;
		FNativeRuntimeInstallService& Service = FNativeRuntimeInstallService::Get();
		Service.PollForTest();
		if (FPlatformTime::Seconds() - Started > 40) { Test->AddError(FString::Printf(TEXT("Runtime gate render timeout at stage %d"), Stage)); Cleanup(); return true; }
		if (GFrameCounter < After) return false;
		switch (Stage)
		{
		case 0:
			if (!Size(320)) return false;
			ExpectBlocked(TEXT("offer"));
			Capture(TEXT("offer-320")); Resize(1024); break;
		case 1:
			if (!Size(1024)) return false;
			ExpectBlocked(TEXT("offer wide"));
			Capture(TEXT("offer-1024")); Click(TEXT("NativeChat.RuntimeInstall.Primary")); break;
		case 2:
			if (!Service.View().Fraction.IsSet()) return false;
			Test->TestTrue(TEXT("Installing shows cancel and progress, not the install action"),
				Visible(TEXT("NativeChat.RuntimeInstall.Cancel")) && Visible(TEXT("NativeChat.RuntimeInstall.Progress")) && !Visible(TEXT("NativeChat.RuntimeInstall.Primary")));
			ExpectBlocked(TEXT("installing"));
			Capture(TEXT("installing-1024")); bRelease.store(true); break;
		case 3:
			if (Service.Gate() != ENativeRuntimeGate::Failed) return false;
			ExpectBlocked(TEXT("failed wide"));
			Capture(TEXT("failed-1024")); Resize(320); break;
		case 4:
			if (!Size(320)) return false;
			// The longest copy the step has: the unpublished-version reason.
			ExpectBlocked(TEXT("failed narrow"));
			Capture(TEXT("failed-320")); Pin(NeoStackRuntimeBundle::EState::Ready); break;
		case 5:
			Test->TestFalse(TEXT("A resolved runtime lifts the step"), Visible(TEXT("NativeChat.RuntimeGate")));
			Test->TestTrue(TEXT("...and the composer is back"), Visible(TEXT("NativeChat.ComposerRegion")));
			if (const auto NewChat = Find(Page.ToSharedRef(), TEXT("NativeChat.NewChat"), true)) Test->TestTrue(TEXT("...and a new chat can start"), NewChat->IsEnabled());
			Capture(TEXT("lifted-320")); Cleanup(); return true;
		}
		++Stage; After = GFrameCounter + 4; return false;
	}

private:
	void Pin(NeoStackRuntimeBundle::EState State)
	{
		using namespace NeoStackNativeChat;
		FNativeRuntimeInstallService::FTestHooks Hooks;
		Hooks.State = State;
		Hooks.bRuntimeResolves = State == NeoStackRuntimeBundle::EState::Ready;
		Hooks.Jobs = &Jobs;
		Hooks.Worker = [this](const NeoStackRuntimeInstall::FInput&, TFunctionRef<bool()> IsCancelled, TFunctionRef<void(const NeoStackRuntimeInstall::FProgress&)> OnProgress)
		{
			OnProgress({ 5 * 1000 * 1000, 15 * 1000 * 1000 });
			const double Deadline = FPlatformTime::Seconds() + 30.0;
			while (!bRelease.load() && !IsCancelled() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::Sleep(0.002f);
			NeoStackRuntimeInstall::FResult Result;
			Result.Failure = NeoStackRuntimeInstall::EFailure::NotPublished;
			Result.HttpStatus = 404;
			return Result;
		};
		FNativeRuntimeInstallService::Get().ResetForTest(MoveTemp(Hooks));
	}

	/** Visible-only search unless bAny: a collapsed ancestor hides its subtree. */
	static TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& From, FName Tag, bool bAny, int32 Depth = 0)
	{
		if (Depth > 96 || (!bAny && !From->GetVisibility().IsVisible())) return {};
		if (From->GetTag() == Tag) return From;
		FChildren* Children = From->GetAllChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Match = Find(Children->GetChildAt(Index), Tag, bAny, Depth + 1)) return Match;
		}
		return {};
	}
	bool Visible(const TCHAR* Tag) const { return Find(Page.ToSharedRef(), Tag, false).IsValid(); }

	void ExpectBlocked(const TCHAR* What)
	{
		Test->TestTrue(FString::Printf(TEXT("%s: the install step is on screen"), What), Visible(TEXT("NativeChat.RuntimeGate")) && Visible(TEXT("NativeChat.RuntimeInstall.Title")));
		Test->TestFalse(FString::Printf(TEXT("%s: the composer is gone"), What), Visible(TEXT("NativeChat.ComposerRegion")));
		Test->TestFalse(FString::Printf(TEXT("%s: the chat list is gone"), What), Visible(TEXT("NativeChat.History")));
		Test->TestTrue(FString::Printf(TEXT("%s: the header stays"), What), Visible(TEXT("NativeChat.Header")));
		if (const auto NewChat = Find(Page.ToSharedRef(), TEXT("NativeChat.NewChat"), true))
		{
			Test->TestFalse(FString::Printf(TEXT("%s: a new chat cannot start"), What), NewChat->IsEnabled());
		}
		Test->TestTrue(FString::Printf(TEXT("%s: Settings is within reach"), What), Visible(TEXT("NativeChat.RuntimeInstall.Settings")));
		// Everything the step shows fits the dock it is in, narrow or wide.
		const FGeometry& View = Root->GetCachedGeometry();
		for (const TCHAR* Tag : { TEXT("NativeChat.RuntimeInstall.Title"), TEXT("NativeChat.RuntimeInstall.Body"), TEXT("NativeChat.RuntimeInstall.Detail"),
			TEXT("NativeChat.RuntimeInstall.Primary"), TEXT("NativeChat.RuntimeInstall.Cancel"), TEXT("NativeChat.RuntimeInstall.Settings") })
		{
			const TSharedPtr<SWidget> Widget = Find(Page.ToSharedRef(), Tag, false);
			if (!Widget) continue;
			const FGeometry& G = Widget->GetCachedGeometry();
			const FVector2D A = View.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), B = View.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
			Test->TestTrue(FString::Printf(TEXT("%s: %s fits the viewport width"), What, Tag), A.X >= -1 && B.X <= View.GetLocalSize().X + 1 && G.GetLocalSize().X > 1);
			// A button that was given less than it asked for shows an ellipsis.
			if (FCString::Strstr(Tag, TEXT("Primary")) || FCString::Strstr(Tag, TEXT("Cancel")) || FCString::Strstr(Tag, TEXT("Settings")))
			{
				Test->TestTrue(FString::Printf(TEXT("%s: %s shows its whole label"), What, Tag), Widget->GetDesiredSize().X <= G.GetLocalSize().X + 1);
			}
		}
		if (const TSharedPtr<SWidget> Title = Find(Page.ToSharedRef(), TEXT("NativeChat.RuntimeInstall.Title"), false))
		{
			Test->TestTrue(FString::Printf(TEXT("%s: the card keeps the shared 420 column"), What), Title->GetCachedGeometry().GetLocalSize().X <= 420.5f);
		}
	}

	void Click(const TCHAR* Tag)
	{
		const TSharedPtr<SWidget> Widget = Find(Page.ToSharedRef(), Tag, false);
		if (Test->TestTrue(TEXT("The production action is present"), Widget.IsValid())) StaticCastSharedPtr<SButton>(Widget)->SimulateClick();
	}
	void Resize(float Width) { Window->Resize(Window->GetClientSizeInScreen() + (FVector2D(Width, 480) - Root->GetCachedGeometry().GetLocalSize()) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()); }
	bool Size(float Width) { if (Root->GetCachedGeometry().GetLocalSize().Equals(FVector2D(Width, 480), 3)) return true; Resize(Width); return false; }
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Extent;
		if (!Test->TestTrue(TEXT("Real native renderer capture"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Extent) && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeRuntimeInstallRendering") / (FString(Name) + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Capture saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Extent.X, Extent.Y)));
	}
	void Cleanup()
	{
		using namespace NeoStackNativeChat;
		if (bCleaned) return; bCleaned = true;
		bRelease.store(true);
		FNativeRuntimeInstallService::Get().ResetForTest();
		if (Window) { Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); }
		Page.Reset(); Root.Reset(); Window.Reset();
		Jobs.Shutdown();
		if (const auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}

	FAutomationTestBase* Test;
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	TSharedPtr<SBorder> Root; TSharedPtr<SWidget> Page; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> SavedFocus;
	std::atomic<bool> bRelease{ false };
	double Started = FPlatformTime::Seconds(); uint64 After = GFrameCounter + 4; int32 Stage = 0; bool bCleaned = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimeInstallRendering, "NeoStack.NativeChat.RuntimeInstall.GateRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeRuntimeInstallRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FRuntimeGateRender(this));
	return true;
}
#endif
