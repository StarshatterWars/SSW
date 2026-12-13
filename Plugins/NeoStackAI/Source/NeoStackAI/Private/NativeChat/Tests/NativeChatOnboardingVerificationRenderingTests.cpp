// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatOnboardingVerificationTestSupport.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatFirstUse.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/SCompoundWidget.h"

namespace NeoStackNativeChat::OnboardingVerificationTests
{
struct FFirstAllocation
{
	bool bSeen = false; uint64 Frame = 0; FVector2D Size = FVector2D::ZeroVector;
};
class SActionAllocationProbe final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SActionAllocationProbe) {} SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_END_ARGS()
	void Construct(const FArguments& Args, TSharedRef<FFirstAllocation> InFirst) { First = InFirst; ChildSlot[Args._Content.Widget]; }
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool Enabled) const override
	{
		if (!First->bSeen && Geometry.GetLocalSize().X > 0 && Geometry.GetLocalSize().Y > 0)
		{ First->bSeen = true; First->Frame = GFrameCounter; First->Size = Geometry.GetLocalSize(); }
		return SCompoundWidget::OnPaint(Args, Geometry, Culling, Elements, Layer, Style, Enabled);
	}
private:
	TSharedPtr<FFirstAllocation> First;
};
// Measure the actual production-created action subtrees before a first paint.
// Detach them from the unshown full page so unrelated prose/progress wrapping
// cannot be mistaken for footer stability. No action or service call is invoked.
class FActionLayoutRendering final : public IAutomationLatentCommand
{
public:
	explicit FActionLayoutRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned onboarding action layout"))).ClientSize(FVector2D(800, 600));
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true); BuildCase();
	}
	~FActionLayoutRendering() override { Cleanup(); }
	bool Update() override
	{
		using namespace OnboardingTests;
		if (bFailed || FPlatformTime::Seconds() - Started > 15)
		{ Test->AddError(TEXT("Onboarding action first-allocation fixture could not settle.")); Cleanup(); return true; }
		if (!FooterFirst->bSeen || !HandoffFirst->bSeen || GFrameCounter < FMath::Max(FooterFirst->Frame, HandoffFirst->Frame) + 3) return false;
		Test->TestTrue(TEXT("Footer first and settled allocations agree without width discovery"), FooterFirst->Size.Equals(FooterProbe->GetCachedGeometry().GetLocalSize(), .1));
		Test->TestTrue(TEXT("Copy/Open first and settled allocations agree without width discovery"), HandoffFirst->Size.Equals(HandoffProbe->GetCachedGeometry().GetLocalSize(), .1));
		const auto Back = Button(FooterContent.ToSharedRef(), TEXT("NativeOnboarding.Back"));
		const auto Skip = Button(FooterContent.ToSharedRef(), TEXT("NativeOnboarding.Skip"));
		const auto Later = Button(FooterContent.ToSharedRef(), TEXT("NativeOnboarding.Later"));
		const auto Copy = Button(HandoffContent.ToSharedRef(), TEXT("NativeOnboarding.Verify"));
		const auto Open = Button(HandoffContent.ToSharedRef(), TEXT("NativeOnboarding.OpenCheck"));
		if (Test->TestTrue(TEXT("The production footer and Claude handoff retain every action"), Back && Skip && Later && Copy && Open))
		{
			Test->TestTrue(TEXT("Back, Skip and Later share one navigation row"),
				FMath::IsNearlyEqual(Back->GetCachedGeometry().GetAbsolutePosition().Y, Skip->GetCachedGeometry().GetAbsolutePosition().Y, .5)
				&& FMath::IsNearlyEqual(Back->GetCachedGeometry().GetAbsolutePosition().Y, Later->GetCachedGeometry().GetAbsolutePosition().Y, .5));
			Test->TestTrue(TEXT("Optional Open is on its own row beneath primary Copy"), Open->GetCachedGeometry().GetAbsolutePosition().Y
				>= Copy->GetCachedGeometry().LocalToAbsolute(FVector2D(0, Copy->GetCachedGeometry().GetLocalSize().Y)).Y + 7);
			for (const auto& Control : TArray<TSharedPtr<SButton>>{Back, Skip, Later, Copy, Open})
			{
				const auto& V = Viewport->GetCachedGeometry(); const auto& G = Control->GetCachedGeometry();
				const auto A = V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), B = V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
				Test->TestTrue(TEXT("Every original action fits the narrow body with its full current label"), A.X >= -.5 && B.X <= Width() + .5
					&& G.GetLocalSize().X + .5 >= Control->GetDesiredSize().X && G.GetLocalSize().Y >= 28);
			}
		}
		SaveEvidence();
		if (++Index < 2) { BuildCase(); return false; }
		Cleanup(); return true;
	}
private:
	float Width() const { return Index == 0 ? 272.f : 592.f; } // 320/640 page, 16-unit sides and 16-unit scrollbar allowance.
	void BuildCase()
	{
		using namespace OnboardingTests;
		RetireCase(); Case = MakeUnique<FCase>(false, ENativeOnboardingRoute::ClaudeCodeDesktop);
		FNativeOnboardingActions A; A.VerificationForTest = Case->IO(); A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>();
		Owner = BuildNativeOnboarding(Case->Journey, MoveTemp(A));
		const auto Footer = StaticCastSharedPtr<SBox>(Find(Owner.ToSharedRef(), TEXT("NativeOnboarding.Footer")));
		const auto Handoff = StaticCastSharedPtr<SBox>(Find(Owner.ToSharedRef(), TEXT("NativeOnboarding.Handoffs")));
		if (!Footer || !Handoff) { bFailed = true; return; }
		FooterContent = Footer->GetChildren()->GetChildAt(0); HandoffContent = Handoff->GetChildren()->GetChildAt(0);
		Footer->SetContent(SNullWidget::NullWidget); Handoff->SetContent(SNullWidget::NullWidget);
		FooterFirst = MakeShared<FFirstAllocation>(); HandoffFirst = MakeShared<FFirstAllocation>();
		Viewport = SNew(SBox).WidthOverride(Width())
			[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(FooterProbe, SActionAllocationProbe, FooterFirst.ToSharedRef())[FooterContent.ToSharedRef()]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,24,0,0)[SAssignNew(HandoffProbe, SActionAllocationProbe, HandoffFirst.ToSharedRef())[HandoffContent.ToSharedRef()]]];
		Window->SetContent(SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(16).HAlign(HAlign_Left).VAlign(VAlign_Top)[Viewport.ToSharedRef()]);
	}
	void SaveEvidence()
	{
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeOnboardingVerification") / FString::Printf(TEXT("actions-body%.0f"), Width());
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		const FString Receipt = FString::Printf(TEXT("bodyWidth=%.0f\nfooterFirstFrame=%llu\nfooterFirstHeight=%.3f\nfooterSettledHeight=%.3f\nhandoffFirstFrame=%llu\nhandoffFirstHeight=%.3f\nhandoffSettledHeight=%.3f\nscreenshotIsSettled=true\n"),
			Width(), FooterFirst->Frame, FooterFirst->Size.Y, FooterProbe->GetCachedGeometry().GetLocalSize().Y,
			HandoffFirst->Frame, HandoffFirst->Size.Y, HandoffProbe->GetCachedGeometry().GetLocalSize().Y);
		Test->TestTrue(TEXT("Actual first-paint allocation receipt saved"), FFileHelper::SaveStringToFile(Receipt, *(Path + TEXT(".txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Action layout has actual renderer pixels"), FSlateApplication::Get().TakeScreenshot(Viewport.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty()))
			Test->TestTrue(TEXT("Settled action layout capture saved"), FImageUtils::SaveImageByExtension(*(Path + TEXT(".png")), FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void RetireCase()
	{
		if (Owner) ShutdownNativeOnboarding(Owner.ToSharedRef());
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Viewport.Reset(); FooterProbe.Reset(); HandoffProbe.Reset(); FooterContent.Reset(); HandoffContent.Reset(); Owner.Reset(); Case.Reset();
	}
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true; RetireCase();
		if (FSlateApplication::IsInitialized())
		{ if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); if (const auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus); }
		Window.Reset();
	}
	FAutomationTestBase* Test; TUniquePtr<FCase> Case; TSharedPtr<SWidget> Owner, FooterContent, HandoffContent;
	TSharedPtr<SWindow> Window; TSharedPtr<SBox> Viewport; TSharedPtr<SActionAllocationProbe> FooterProbe, HandoffProbe;
	TSharedPtr<FFirstAllocation> FooterFirst, HandoffFirst; TWeakPtr<SWidget> SavedFocus;
	double Started = FPlatformTime::Seconds(); int32 Index = 0; bool bCleaned = false, bFailed = false;
};
class FRendering final : public IAutomationLatentCommand
{
public:
	explicit FRendering(FAutomationTestBase* InTest) : Test(InTest), Case(false)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		FNativeOnboardingActions Actions; Actions.IsCurrent = Case.CurrentAttribute(); Actions.VerificationForTest = Case.IO();
		Actions.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>();
		Actions.ReturnLater = FSimpleDelegate::CreateLambda([this] { ++Returns; });
		Actions.Reveal = [this](const TSharedRef<SWidget>& W) { if (Scroll) Scroll->ScrollDescendantIntoView(W, false); };
		Front = BuildNativeOnboarding(Case.Journey, MoveTemp(Actions));
		Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(16)
			[SAssignNew(Scroll, SScrollBox) + SScrollBox::Slot()[Front.ToSharedRef()]];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned guided verification"))).ClientSize(FVector2D(640, 760))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	~FRendering() override { Cleanup(); }
	bool Update() override
	{
		using namespace OnboardingTests;
		using namespace NeoStackGuidedCheck;
		if (FPlatformTime::Seconds() - Started > 25)
		{ Test->AddError(FString::Printf(TEXT("Guided verification timed out at stage %d: %s"), Stage, *Case.Journey->View().Status.ToString())); Capture(TEXT("failure")); return Finish(); }
		if (GFrameCounter < After) return false;
		switch (Stage)
		{
		case 0:
			if (!SizeReady(FVector2D(640, 760))) return false;
			Test->TestTrue(TEXT("Initial actual view is unverified with a visible copy action and no unsupported app opener"),
				!Case.Journey->View().bProjectVerified && Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Verify"))
				&& !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.OpenCheck")));
			Capture(TEXT("ready-640")); Resize(FVector2D(320, 760)); break;
		case 1:
			if (!SizeReady(FVector2D(320, 760))) return false;
			Request = Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Verify"));
			if (!bCopyFailureShown)
			{
				Case.bCopySucceeds = false; if (!Click(Request)) return false;
				bCopyFailureShown = true; After = GFrameCounter + 3; return false;
			}
			Test->TestTrue(TEXT("Actual clipboard failure names the failed local action before any client check"),
				Case.Journey->View().Failure == ENativeOnboardingFailure::Copy && !Case.Request.IsValid()
				&& StaticCastSharedPtr<STextBlock>(Find(Front.ToSharedRef(), "NativeOnboarding.Status"))->GetText().ToString() == TEXT("Copy failed"));
			Capture(TEXT("copy-failed-320")); Case.bCopySucceeds = true;
			if (!Click(Request)) return false;
			Test->TestTrue(TEXT("Keyboard Copy leaves the actual view waiting, without manufactured verification"), Case.Copies == 2
				&& Case.Journey->View().Check == ENativeOnboardingCheck::Waiting && !Case.Journey->View().bProjectVerified);
			break;
		case 2:
			CheckContained(Request); Capture(TEXT("waiting-320"));
			Test->TestTrue(TEXT("Waiting retains an enabled original request control"), Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Verify")) == Request && Request->IsEnabled());
			{
				const int32 PriorCopies = Case.Copies; const FGuid PendingChallenge = Case.Challenge;
				if (!Click(Request)) return false;
				Test->TestTrue(TEXT("Real Enter copies the waiting request again without replacing its challenge"), Case.Copies == PriorCopies + 1
					&& Case.Challenge == PendingChallenge && Case.Journey->View().Check == ENativeOnboardingCheck::Waiting);
			}
			Test->TestTrue(TEXT("Reservation uses the issued request and retires the in-flight handoff affordance"), Case.Reserve()
				&& Case.Journey->View().Check == ENativeOnboardingCheck::Running
				&& !Request->IsEnabled() && !Request->GetVisibility().IsVisible());
			break;
		case 3:
			Test->TestTrue(TEXT("Running view shows status without stale send instructions"), !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Prompt"))
				&& !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.HostInstruction")) && !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Consent")));
			Capture(TEXT("running-320"));
			Test->TestTrue(TEXT("Actual shared service typed completion passes the visible check"), Case.Complete().IsValid()
				&& Case.Journey->View().Check == ENativeOnboardingCheck::Passed && Case.Journey->View().bProjectVerified);
			break;
		case 4:
			Capture(TEXT("passed-320"));
			Test->TestFalse(TEXT("Passed state retires the old copy affordance immediately"), Request->GetVisibility().IsVisible());
			{
				const auto Continue = Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Continue"));
				Test->TestTrue(TEXT("Passed state exposes an enabled primary Continue"), Continue && Continue->IsEnabled());
				if (!Click(Continue)) return false;
			}
			Test->TestTrue(TEXT("Visible Continue preserves only the exact verified binding for First task"), Case.Journey->View().Step == ENativeOnboardingStep::FirstTask && Case.Journey->View().bProjectVerified);
			{ const int32 Prior = Case.Copies; Request->SimulateClick(); Test->TestEqual(TEXT("Retained old-step action cannot copy another challenge"), Case.Copies, Prior); }
			Resize(FVector2D(640, 760)); break;
		case 5:
			if (!SizeReady(FVector2D(640, 760))) return false;
			if (!Click(Button(Front.ToSharedRef(), TEXT("NativeOnboarding.FirstTask")))) return false;
			Test->TestTrue(TEXT("Actual first-task action uses the separate bounded operation and original connection"),
				Case.Operation == EOperation::InspectOpenLevel && Case.Reserve() && Case.Complete().IsValid() && Case.Journey->View().bFirstTaskSucceeded);
			Scroll->ScrollToStart(); break;
		case 6:
			Capture(TEXT("first-task-passed-640"));
			Done = Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Done"));
			Test->TestTrue(TEXT("Actual successful task exposes an enabled Done with no stale instructions"), Done && Done->IsEnabled()
				&& !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Prompt")) && !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.HostInstruction")));
			if (!Click(Done)) return false;
			Test->TestTrue(TEXT("Real Enter on Done leaves setup once and retires live proof"), Returns == 1 && Case.Journey->View().bPaused && !Case.Journey->View().bProjectVerified);
			Case.Journey->Resume(); break;
		case 7:
			Test->TestTrue(TEXT("Returning resumes First task without claiming a permanent successful check"), Case.Journey->View().Step == ENativeOnboardingStep::FirstTask && !Case.Journey->View().bFirstTaskSucceeded);
			Done->SimulateClick(); Test->TestEqual(TEXT("Retained Done cannot leave a newer visit"), Returns, 1);
			if (!Click(Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Back")))) return false;
			Test->TestFalse(TEXT("Back keeps the retired verification unavailable before a new check"), Case.Journey->View().bProjectVerified);
			Resize(FVector2D(320, 760)); break;
		case 8:
			if (!SizeReady(FVector2D(320, 760))) return false;
			if (!Click(Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Verify")))) return false;
			Expired = Case.Challenge; FGuidedStateTestAccess::ExpireAt(Case.Service, FPlatformTime::Seconds() + 121.0); break;
		case 9:
			Test->TestTrue(TEXT("Service expiry is visible and retryable"), Case.Journey->View().Check == ENativeOnboardingCheck::Expired && !Case.Journey->View().bPending);
			Capture(TEXT("expired-320"));
			Request = Button(Front.ToSharedRef(), TEXT("NativeOnboarding.Verify"));
			if (!Click(Request)) return false;
			Test->TestTrue(TEXT("Keyboard Retry replaces the expired request"), Case.Challenge.IsValid() && Case.Challenge != Expired && Case.Journey->View().Check == ENativeOnboardingCheck::Waiting);
			Case.Service->Shutdown(); break;
		case 10:
			Test->TestTrue(TEXT("Server retirement becomes a visible failed check without a success claim"), Case.Journey->View().Check == ENativeOnboardingCheck::Failed && !Case.Journey->View().bProjectVerified);
			Capture(TEXT("unavailable-320"));
			{
				const int32 Copies = Case.Copies, Opens = Case.Opens;
				ShutdownNativeOnboarding(Front.ToSharedRef()); Request->SimulateClick();
				Test->TestTrue(TEXT("A retained closed view action cannot hand off or issue more work"), Case.Copies == Copies && Case.Opens == Opens && !Front->IsEnabled());
			}
			return Finish();
		}
		++Stage; After = GFrameCounter + 3; return false;
	}
private:
	bool Click(const TSharedPtr<SButton>& W)
	{
		if (!W || !W->IsEnabled()) return false;
		if (!Contained(W)) { Scroll->ScrollDescendantIntoView(W.ToSharedRef(), false); return false; }
		FSlateApplication::Get().SetKeyboardFocus(W);
		const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Enter), Up = FSlateApplication::Get().ProcessKeyUpEvent(Enter);
		Test->TestTrue(TEXT("Visible focused native button handles Enter down and up"), Down && Up);
		return Down && Up;
	}
	bool Contained(const TSharedPtr<SWidget>& W) const
	{
		if (!W || !W->GetVisibility().IsVisible()) return false;
		const auto& V = Scroll->GetCachedGeometry(); const auto& G = W->GetCachedGeometry();
		const auto A = V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), B = V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		return G.GetLocalSize().X > 0 && G.GetLocalSize().Y >= 28 && A.X >= -1 && A.Y >= -1 && B.X <= V.GetLocalSize().X + 1 && B.Y <= V.GetLocalSize().Y + 1;
	}
	void CheckContained(const TSharedPtr<SWidget>& W) { Test->TestTrue(TEXT("Narrow handoff control remains inside its visible viewport"), Contained(W)); }
	void Resize(FVector2D Target)
	{ Window->Resize(Window->GetClientSizeInScreen() + (Target - Root->GetCachedGeometry().GetLocalSize()) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()); bAdjusted = true; }
	bool SizeReady(FVector2D Target)
	{ if (Root->GetCachedGeometry().GetLocalSize().Equals(Target, 3)) { bAdjusted = false; return true; } if (!bAdjusted) Resize(Target); return false; }
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Verification capture contains actual renderer pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeOnboardingVerification") / (FString(Name) + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Verification capture saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (Front) ShutdownNativeOnboarding(Front.ToSharedRef());
		Case.Service->Shutdown();
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Request.Reset(); Done.Reset(); Front.Reset(); Scroll.Reset(); Root.Reset();
		if (FSlateApplication::IsInitialized())
		{ if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); if (const auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus); }
		Window.Reset();
	}
	FAutomationTestBase* Test; FCase Case;
	TSharedPtr<SWidget> Front; TSharedPtr<SBorder> Root; TSharedPtr<SScrollBox> Scroll; TSharedPtr<SWindow> Window;
	TSharedPtr<SButton> Request, Done; TWeakPtr<SWidget> SavedFocus; FGuid Expired; int32 Returns = 0;
	double Started = FPlatformTime::Seconds(); uint64 After = GFrameCounter + 3; int32 Stage = 0;
	bool bCleaned = false, bAdjusted = false, bCopyFailureShown = false;
};
class FManualRendering final : public IAutomationLatentCommand
{
public:
	explicit FManualRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned manual connection check"))).ClientSize(FVector2D(640, 800));
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true); BuildCase();
	}
	~FManualRendering() override { Cleanup(); }
	bool Update() override
	{
		using namespace OnboardingTests;
		if (FPlatformTime::Seconds() - Started > 30)
		{ Test->AddError(FString::Printf(TEXT("Manual check rendering timed out in case %d stage %d"), Index, Stage)); Capture(TEXT("failure")); Cleanup(); return true; }
		if (GFrameCounter < After) return false;
		const auto V = Case->Journey->View();
		switch (Stage)
		{
		case 0:
			if (!SizeReady()) return false;
			Request = Button(Front.ToSharedRef(), TEXT("NativeOnboarding.ManualCheck"));
			{
				const auto Status = StaticCastSharedPtr<STextBlock>(Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Status")));
				Test->TestTrue(TEXT("Unsupported guided capability is explained before any effect"), Status
					&& Status->GetText().ToString() == TEXT("Manual verification") && Case->Copies == 0 && Case->ServiceAccesses == 0);
			}
			Test->TestTrue(TEXT("Manual route shows useful actions upfront, without a doomed guided or first-task request"), Request
				&& Button(Front.ToSharedRef(), TEXT("NativeOnboarding.ContinueInApp")) && !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.Verify"))
				&& !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.OpenCheck")) && !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.RestartCheck"))
				&& !Find(Front.ToSharedRef(), TEXT("NativeOnboarding.FirstTask")) && V.Check == ENativeOnboardingCheck::Idle);
			if (!bCapturedReady) { Capture(TEXT("ready")); bCapturedReady = true; }
			if (!Click(Request)) return false; break;
		case 1:
			Test->TestTrue(TEXT("Keyboard Copy updates the actual page in place without any service or proof"), Case->Copies == 1 && Case->ServiceAccesses == 0 && Case->Opens == 0
				&& V.ManualCopy == ENativeOnboardingManualCopy::Copied && !V.bPending && !V.bProjectVerified && !V.bFirstTaskSucceeded
				&& V.Check == ENativeOnboardingCheck::Idle && Button(Front.ToSharedRef(), TEXT("NativeOnboarding.ManualCheck")) == Request);
			Test->TestTrue(TEXT("Manual button remains contained at actual narrow/wide width"), Contained(Request));
			Capture(TEXT("copied")); Case->bCopySucceeds = false;
			if (!Click(Request)) return false; break;
		case 2:
			Test->TestTrue(TEXT("Failed clipboard result keeps useful manual copy available without waiting or expiry"), Case->Copies == 2
				&& V.ManualCopy == ENativeOnboardingManualCopy::Failed && V.Check == ENativeOnboardingCheck::Idle && !V.bPending && Request->IsEnabled());
			Capture(TEXT("copy-failed"));
			if (!Click(Button(Front.ToSharedRef(), TEXT("NativeOnboarding.ContinueInApp")))) return false; break;
		case 3:
			Test->TestTrue(TEXT("Continue in app leaves the flow without a fabricated success or first-task loop"), V.bPaused && Returns == 1
				&& V.Step == ENativeOnboardingStep::Verify && !V.bProjectVerified && !V.bFirstTaskSucceeded && Case->ServiceAccesses == 0 && Case->Opens == 0);
			{ const int32 Prior = Case->Copies; Request->SimulateClick(); Test->TestEqual(TEXT("Retained old manual action cannot copy after leaving its visit"), Case->Copies, Prior); }
			if (++Index < 2) { BuildCase(); return false; }
			Cleanup(); return true;
		}
		++Stage; After = GFrameCounter + 3; return false;
	}
private:
	float Width() const { return Index == 0 ? 320.f : 640.f; }
	void BuildCase()
	{
		RetireCase(); Returns = 0; Stage = 0; bAdjusted = bCapturedReady = false;
		Case = MakeUnique<FManualCase>(Index == 0 ? ENativeOnboardingRoute::ClaudeDesktopChat : ENativeOnboardingRoute::AntigravityCLI, false);
		FNativeOnboardingActions A; A.IsCurrent = Case->CurrentAttribute(); A.VerificationForTest = Case->IO();
		A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>(); A.ReturnLater = FSimpleDelegate::CreateLambda([this] { ++Returns; });
		Front = BuildNativeOnboarding(Case->Journey, MoveTemp(A));
		Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(16)
			[SAssignNew(Scroll, SScrollBox) + SScrollBox::Slot()[Front.ToSharedRef()]];
		Window->SetContent(Root.ToSharedRef()); After = GFrameCounter + 3;
	}
	bool SizeReady()
	{
		const FVector2D Target(Width(), 800);
		if (Root->GetCachedGeometry().GetLocalSize().Equals(Target, 3)) { bAdjusted = false; return true; }
		if (!bAdjusted)
		{
			Window->Resize(Window->GetClientSizeInScreen() + (Target - Root->GetCachedGeometry().GetLocalSize())
				* Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()); bAdjusted = true;
		}
		return false;
	}
	bool Contained(const TSharedPtr<SWidget>& W) const
	{
		if (!W || !W->GetVisibility().IsVisible()) return false;
		const auto& V = Scroll->GetCachedGeometry(); const auto& G = W->GetCachedGeometry();
		const auto A = V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), B = V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		return G.GetLocalSize().X > 0 && G.GetLocalSize().Y >= 28 && A.X >= -1 && A.Y >= -1 && B.X <= V.GetLocalSize().X + 1 && B.Y <= V.GetLocalSize().Y + 1;
	}
	bool Click(const TSharedPtr<SButton>& W)
	{
		if (!W || !W->IsEnabled()) return false;
		if (!Contained(W)) { Scroll->ScrollDescendantIntoView(W.ToSharedRef(), false); return false; }
		FSlateApplication::Get().SetKeyboardFocus(W);
		const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Enter), Up = FSlateApplication::Get().ProcessKeyUpEvent(Enter);
		Test->TestTrue(TEXT("Actual manual handoff action handles focused Enter down/up"), Down && Up); return Down && Up;
	}
	void Capture(const TCHAR* State)
	{
		if (!Root) return;
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Manual check capture contains actual renderer pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeOnboardingVerification") / FString::Printf(TEXT("manual-%s-%.0f.png"), State, Width());
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Manual check capture saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void RetireCase()
	{
		if (Front) ShutdownNativeOnboarding(Front.ToSharedRef());
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Request.Reset(); Front.Reset(); Scroll.Reset(); Root.Reset(); Case.Reset();
	}
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true; RetireCase();
		if (FSlateApplication::IsInitialized())
		{ if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); if (const auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus); }
		Window.Reset();
	}
	FAutomationTestBase* Test; TUniquePtr<FManualCase> Case;
	TSharedPtr<SWidget> Front; TSharedPtr<SBorder> Root; TSharedPtr<SScrollBox> Scroll; TSharedPtr<SWindow> Window; TSharedPtr<SButton> Request;
	TWeakPtr<SWidget> SavedFocus; double Started = FPlatformTime::Seconds(); uint64 After = GFrameCounter + 3;
	int32 Index = 0, Stage = 0, Returns = 0; bool bCleaned = false, bAdjusted = false, bCapturedReady = false;
};
// The same real FirstUse host that owns the production Done callback. Service
// facts are synthetic and owned; keyboard actions and rendering are real.
class FCompletedVisitRendering final : public IAutomationLatentCommand
{
public:
	explicit FCompletedVisitRendering(FAutomationTestBase* InTest) : Test(InTest), Case(false, ENativeOnboardingRoute::ClaudeCodeCLI)
	{
		using namespace OnboardingTests;
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		FNativeOnboardingActions A; A.VerificationForTest = Case.IO(); A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>();
		Front = BuildNativeChatFirstUse(Case.CurrentAttribute(), 592.f,
			[](TAttribute<bool>) -> TSharedRef<SWidget> { return SNullWidget::NullWidget; }, {}, Case.Journey, MoveTemp(A));
		Scroll = StaticCastSharedPtr<SScrollBox>(Find(Front.ToSharedRef(), "NativeChat.FirstUse.Scroll"));
		Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(16)[Front.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned completed setup visit"))).ClientSize(FVector2D(640,760))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	~FCompletedVisitRendering() override { Cleanup(); }
	bool Update() override
	{
		using namespace OnboardingTests;
		using namespace NeoStackGuidedCheck;
		if (FPlatformTime::Seconds() - Started > 25)
		{ Test->AddError(FString::Printf(TEXT("Completed whole first-use fixture timed out at %d"), Stage)); Cleanup(); return true; }
		if (GFrameCounter < After) return false;
		switch (Stage)
		{
		case 0: if (!Click("NativeChat.FirstUse.Resume")) return false; break;
		case 1: if (!Click("NativeOnboarding.Verify")) return false; break;
		case 2: Test->TestTrue(TEXT("Whole host receives exact owned verify completion"), Case.Reserve() && Case.Complete().IsValid() && Case.Journey->View().bProjectVerified); break;
		case 3: if (!Click("NativeOnboarding.Continue")) return false; break;
		case 4: if (!Click("NativeOnboarding.FirstTask")) return false; break;
		case 5: Test->TestTrue(TEXT("Whole host receives the separate owned read-only first task"), Case.Operation == EOperation::InspectOpenLevel && Case.Reserve() && Case.Complete().IsValid() && Case.Journey->View().bFirstTaskSucceeded); break;
		case 6: if (!Click("NativeOnboarding.Done")) return false; break;
		case 7:
			CheckCompleted(); Capture(TEXT("completed-640"));
			Window->Resize(Window->GetClientSizeInScreen() + (FVector2D(320,760) - Root->GetCachedGeometry().GetLocalSize()) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()); break;
		case 8:
			if (!Root->GetCachedGeometry().GetLocalSize().Equals(FVector2D(320,760),3)) return false;
			CheckCompleted(); Capture(TEXT("completed-320"));
			if (!Click("NativeChat.FirstUse.NativeRoute")) return false; break;
		case 9:
			Test->TestTrue(TEXT("Quiet Chat here instead opens the actual agent chooser, without starting a chat"), Find(Front.ToSharedRef(), "NativeChat.FirstUse.Native").IsValid());
			if (!Click("NativeChat.FirstUse.Back")) return false; break;
		case 10: CheckCompleted(); Cleanup(); return true;
		}
		++Stage; After = GFrameCounter + 3; return false;
	}
private:
	bool Contained(const TSharedPtr<SWidget>& W) const
	{
		if (!W || !Scroll || !W->GetVisibility().IsVisible()) return false;
		const auto& V = Scroll->GetCachedGeometry(); const auto& G = W->GetCachedGeometry();
		const auto A = V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), B = V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		return G.GetLocalSize().X > 0 && G.GetLocalSize().Y >= 28 && A.X >= -1 && A.Y >= -1 && B.X <= V.GetLocalSize().X + 1 && B.Y <= V.GetLocalSize().Y + 1;
	}
	bool Click(FName ControlTag)
	{
		using namespace OnboardingTests;
		const auto B = Button(Front.ToSharedRef(), ControlTag);
		if (!B || !B->IsEnabled()) return false;
		if (!Contained(B)) { if (Scroll) Scroll->ScrollDescendantIntoView(B, false); return false; }
		FSlateApplication::Get().SetKeyboardFocus(B);
		const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Enter), Up = FSlateApplication::Get().ProcessKeyUpEvent(Enter);
		Test->TestTrue(TEXT("Whole first-use current action accepts real Enter down/up"), Down && Up); return Down && Up;
	}
	void CheckCompleted()
	{
		using namespace OnboardingTests;
		Test->TestTrue(TEXT("Done produces the completed page rather than a skipped/resumable headline"), Find(Front.ToSharedRef(), "NativeChat.FirstUse.Completed") && !Find(Front.ToSharedRef(), "NativeChat.FirstUse.Resume"));
		const auto Heading = StaticCastSharedPtr<STextBlock>(Find(Front.ToSharedRef(), "NativeChat.Design.Heading.Title"));
		Test->TestTrue(TEXT("Visible completed page directs the user to the exact chosen app"), Heading
			&& Heading->GetText().ToString() == TEXT("Continue in ") + DescribeNativeOnboardingRoute(Case.Journey->Target().Route).Name.ToString()
			&& !Find(Front.ToSharedRef(), "NativeOnboarding.OpenCheck"));
		Test->TestTrue(TEXT("Completed page retains no current connection or task proof"), Case.Journey->View().bPaused && !Case.Journey->View().bProjectVerified && !Case.Journey->View().bFirstTaskSucceeded);
		for (const FName Tag : {FName("NativeChat.FirstUse.NativeRoute"),FName("NativeChat.FirstUse.Help")})
			Test->TestTrue(TEXT("Whole completed-page actions fit their current viewport"), Contained(Button(Front.ToSharedRef(), Tag)));
	}
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Whole completed-page capture contains rendered pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeOnboardingVerification") / (FString(Name) + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Whole completed-page capture saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (Front) ShutdownNativeChatFirstUse(Front.ToSharedRef()); Case.Service->Shutdown();
		if (Window) Window->SetContent(SNullWidget::NullWidget); Front.Reset(); Scroll.Reset(); Root.Reset();
		if (FSlateApplication::IsInitialized())
		{ if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); if (const auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus); }
		Window.Reset();
	}
	FAutomationTestBase* Test; FCase Case; TSharedPtr<SWidget> Front;
	TSharedPtr<SBorder> Root; TSharedPtr<SScrollBox> Scroll; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> SavedFocus;
	double Started = FPlatformTime::Seconds(); uint64 After = GFrameCounter + 3; int32 Stage = 0; bool bCleaned = false;
};
class FRenderingSequence final : public IAutomationLatentCommand
{
public:
	explicit FRenderingSequence(FAutomationTestBase* InTest) : Test(InTest) {}
	bool Update() override
	{
		if (!Current)
		{
			if (Stage == 0) Current = MakeUnique<FActionLayoutRendering>(Test);
			else if (Stage == 1) Current = MakeUnique<FRendering>(Test);
			else if (Stage == 2) Current = MakeUnique<FManualRendering>(Test);
			else Current = MakeUnique<FCompletedVisitRendering>(Test);
		}
		if (!Current->Update()) return false;
		Current.Reset(); return ++Stage == 4;
	}
private:
	FAutomationTestBase* Test; TUniquePtr<IAutomationLatentCommand> Current; int32 Stage = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingVerificationRendering, "NeoStack.NativeChat.Onboarding.VerificationRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeOnboardingVerificationRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::OnboardingVerificationTests::FRenderingSequence(this)); return true;
}
#endif
