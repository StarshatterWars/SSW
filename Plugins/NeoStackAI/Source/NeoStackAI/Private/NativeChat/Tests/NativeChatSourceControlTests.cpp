// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatSourceControl.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SBox.h"
namespace NeoStackNativeChat
{
namespace
{
class FSourceControlFixture final : public INativeSourceControlBackend
{
public:
	FNativeSourceControlSnapshot State;
	int32 Reads = 0, Reviews = 0, Lists = 0, Stops = 0;
	bool bAccept = false;
	FNativeSourceControlSnapshot Read() override
	{
		++Reads;
		return State;
	}
	bool Changelists(FText& Error) override
	{
		++Lists;
		Error = bAccept ? FText() : FText::FromString(TEXT("Changelists unavailable"));
		return bAccept;
	}
	bool Review(FText& Error) override
	{
		++Reviews;
		Error = bAccept ? FText() : FText::FromString(TEXT("Review cancelled or unavailable"));
		return bAccept;
	}
	void Stop() override
	{
		++Stops;
		Changed.Clear();
	}
};
} // namespace
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSourceControlStatusTest, "NeoStack.NativeChat.SourceControl.ReportedStatus",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeSourceControlStatusTest::RunTest(const FString&)
{
	FNativeSourceControlSnapshot State;
	TestTrue(TEXT("Disabled is explicit"), DescribeNativeSourceControl(State).ToString().Contains(TEXT("not enabled")));
	State.bEnabled = true;
	State.Provider = TEXT("Git");
	State.Branch = TEXT("feature/native");
	TestTrue(TEXT("Disconnected identifies cached branch"),
			 DescribeNativeSourceControl(State).ToString().Contains(TEXT("Cached branch")));
	State.bConnected = true;
	TestTrue(TEXT("Unknown never becomes zero"), DescribeNativeSourceControl(State).ToString().Contains(TEXT("not reported")));
	State.HasChanges = false;
	TestTrue(TEXT("Known false is attributed to provider"),
			 DescribeNativeSourceControl(State).ToString().Contains(TEXT("Provider reports no changes")));
	State.HasChanges = true;
	TestTrue(TEXT("Known true is represented without inventing count"),
			 DescribeNativeSourceControl(State).ToString().Contains(TEXT("reports changes")));
	State.ChangesCount = 7;
	TestTrue(TEXT("Legacy exact count remains exact"), DescribeNativeSourceControl(State).ToString().Contains(TEXT("changes: 7")));
	State.bConnected = false;
	TestFalse(TEXT("Disconnected does not assert cached clean/dirty status"),
			  DescribeNativeSourceControl(State).ToString().Contains(TEXT("changes: 7")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSourceControlOwnershipTest,
								 "NeoStack.NativeChat.SourceControl.OwnershipAndActions",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeSourceControlOwnershipTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized()))
	{
		return false;
	}
	auto Backend = MakeShared<FSourceControlFixture>();
	auto Widget = BuildNativeSourceControlIndicator(false, Backend);
	TestEqual(TEXT("One initial cached read"), Backend->Reads, 1);
	TestEqual(TEXT("Construct performs no review action"), Backend->Reviews, 0);
	TestEqual(TEXT("Construct performs no changelist action"), Backend->Lists, 0);
	TestTrue(TEXT("Owned state subscription exists"), Backend->Changed.IsBound());
	TestFalse(TEXT("Rejected review not reported as success"), NativeSourceControlActionForTest(Widget, true));
	TestTrue(TEXT("Cancellation/rejection remains inspectable"),
			 NativeSourceControlDetailForTest(Widget).Contains(TEXT("cancelled")));
	Backend->bAccept = true;
	TestTrue(TEXT("Changelist action routes explicitly"), NativeSourceControlActionForTest(Widget, false));
	TestEqual(TEXT("Exactly one list request"), Backend->Lists, 1);
	TestTrue(TEXT("Review admission routes explicitly"), NativeSourceControlActionForTest(Widget, true));
	TestTrue(TEXT("Admission does not claim completed submission"),
			 NativeSourceControlDetailForTest(Widget).Contains(
				 TEXT("Submission and cancellation are handled in that window")));
	for (int32 I = 0; I < 20; ++I)
	{
		Backend->Changed.Broadcast();
	}
	TestEqual(TEXT("Events defer/coalesce reads"), Backend->Reads, 1);
	ShutdownNativeSourceControlIndicator(Widget);
	TestFalse(TEXT("Shutdown unbinds event ownership"), Backend->Changed.IsBound());
	Backend->Changed.Broadcast();
	TestFalse(TEXT("Retained stopped widget cannot invoke action"), NativeSourceControlActionForTest(Widget, true));
	TestEqual(TEXT("Shutdown stops backend exactly once"), Backend->Stops, 1);
	ShutdownNativeSourceControlIndicator(Widget);
	TestEqual(TEXT("Shutdown idempotent"), Backend->Stops, 1);
	return true;
}
class FSourceControlRenderCheck final : public IAutomationLatentCommand
{
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedRef<SWidget> Widget;
	TSharedPtr<FSourceControlFixture> Backend;
	int32 Frames = 0;
	bool bCompact = false;
	double Started = FPlatformTime::Seconds(), EventTime = 0;
	TWeakPtr<SWidget> PreviousFocus;
	bool Finish()
	{
		ShutdownNativeSourceControlIndicator(Widget);
		Window->SetContent(SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Window);
		if (auto Focus = PreviousFocus.Pin())
		{
			FSlateApplication::Get().SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
		}
		return true;
	}

public:
	FSourceControlRenderCheck(FAutomationTestBase* T, TSharedRef<SWindow> W, TSharedRef<SWidget> V,
							  TSharedPtr<FSourceControlFixture> B, TWeakPtr<SWidget> Focus)
		: Test(T), Window(W), Widget(V), Backend(B), PreviousFocus(Focus)
	{
	}
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 10.0)
		{
			Test->AddError(TEXT("Source-control rendered fixture timed out"));
			return Finish();
		}
		const float Scale = Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale();
		if (++Frames < 5)
		{
			Window->Resize(Window->GetClientSizeInScreen() +
						   (FVector2D(320, 160) - Window->GetContent()->GetTickSpaceGeometry().GetLocalSize()) * Scale);
			return false;
		}
		Test->TestTrue(TEXT("Fixture is logical320 wide"),
					   FMath::IsNearlyEqual(Window->GetContent()->GetTickSpaceGeometry().GetLocalSize().X, 320.0, 4.0));
		Test->TestTrue(TEXT("Compact status control fits header"),
					   Widget->GetTickSpaceGeometry().GetLocalSize().X <= 112.0);
		if (!bCompact)
		{
			bCompact = true;
			Backend->State.Provider = TEXT("Replacement");
			Backend->State.Branch = TEXT("new-branch");
			Backend->State.bEnabled = true;
			for (int32 I = 0; I < 20; ++I)
			{
				Backend->Changed.Broadcast();
			}
			EventTime = FPlatformTime::Seconds();
			Frames = 0;
			return false;
		}
		if (FPlatformTime::Seconds() - EventTime < 0.25 || NativeSourceControlWakeForTest(Widget))
		{
			return false;
		}
		Test->TestFalse(TEXT("Event-owned wake becomes idle"), NativeSourceControlWakeForTest(Widget));
		Test->TestTrue(TEXT("Provider replacement state is displayed"),
					   NativeSourceControlDetailForTest(Widget).Contains(TEXT("new-branch")));
		Test->TestEqual(TEXT("Burst reads coalesce to one refresh"), Backend->Reads, 2);
		return Finish();
	}
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSourceControlRenderingTest, "NeoStack.NativeChat.SourceControl.NarrowRendering",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSourceControlRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	auto PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	auto Backend = MakeShared<FSourceControlFixture>();
	Backend->State.bEnabled = true;
	Backend->State.Branch = TEXT("a-long-branch-name-that-cannot-expand-the-native-header");
	auto Widget = BuildNativeSourceControlIndicator(true, Backend);
	auto Content = SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top)[Widget];
	auto Window = SNew(SWindow)
					  .Title(FText::FromString(TEXT("Source control narrow fixture")))
					  .ClientSize(FVector2D(320, 160))
					  .MinWidth(240)
					  .MinHeight(100)[Content];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FSourceControlRenderCheck(this, Window, Widget, Backend, PreviousFocus));
	return true;
}
} // namespace NeoStackNativeChat
#endif
