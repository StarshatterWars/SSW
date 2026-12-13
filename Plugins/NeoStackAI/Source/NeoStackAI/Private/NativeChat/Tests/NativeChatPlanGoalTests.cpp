// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPlanGoal.h"
#include "NativeChat/NativeChatStyle.h"
#include "Misc/AutomationTest.h"
#include "ACPSessionManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ImageCore.h"
#include "ImageUtils.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePlanGoalViewTest, "NeoStack.NativeChat.PlanGoal.BoundedPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePlanGoalViewTest::RunTest(const FString&)
{
	using FState = FRuntimeHostSessionBridge::FPlanGoalState;
	FState State;
	TestFalse(TEXT("An empty snapshot takes no space"), FormatNativePlanGoal(State, TEXT("codex"), true).bVisible);
	State.Plan.Entries.AddDefaulted(3); State.TotalPlanEntries = 3;
	State.Plan.Entries[0].Content = TEXT("Inspect the project"); State.Plan.Entries[0].Status = EACPPlanEntryStatus::Completed;
	State.Plan.Entries[1].Content = TEXT("Implement the change"); State.Plan.Entries[2].Content = TEXT("Validate the result");
	const auto Pending = FormatNativePlanGoal(State, TEXT("codex"), true);
	TestTrue(TEXT("Pending-only plan says steps pending"), Pending.Summary.ToString().Contains(TEXT("Steps pending")));
	TestFalse(TEXT("No active step does not mean all tasks are complete"), Pending.Summary.ToString().Contains(TEXT("Complete")));
	State.Plan.Entries[1].Status = EACPPlanEntryStatus::InProgress; State.Plan.Entries[1].ActiveForm = TEXT("Implementing the change");
	TestTrue(TEXT("Collapsed label uses the active form"), FormatNativePlanGoal(State, TEXT("codex"), true).Summary.ToString().Contains(TEXT("Implementing the change")));
	for (auto& Entry : State.Plan.Entries) Entry.Status = EACPPlanEntryStatus::Completed;
	TestTrue(TEXT("Complete requires every shown entry complete"), FormatNativePlanGoal(State, TEXT("codex"), true).Summary.ToString().Contains(TEXT("Complete")));
	State.bPlanTruncated = true;
	TestFalse(TEXT("A truncated subset cannot claim the full plan complete"), FormatNativePlanGoal(State, TEXT("codex"), true).Summary.ToString().Contains(TEXT("Complete")));
	State.bHasGoal = true; State.Objective = TEXT("Ship the native view"); State.Status = TEXT("active");
	State.ControlMethod = TEXT("_codex/session/goal_control"); State.TimeUsedSeconds = 12; State.TokenBudget = 10000;
	const auto Active = FormatNativePlanGoal(State, TEXT("codex"), true);
	TestTrue(TEXT("Supported active Codex goal offers pause and clear"), Active.bCanPause && Active.bCanClear);
	TestTrue(TEXT("Time is labeled as reported active time, not a guessed live timer"), Active.GoalDetail.ToString().Contains(TEXT("Agent-reported active time: 12 s")));
	State.bGoalFromHistory = true;
	const auto Historical = FormatNativePlanGoal(State, TEXT("codex"), true);
	TestTrue(TEXT("Historical active state is labeled last reported"), Historical.Summary.ToString().StartsWith(TEXT("Last reported goal")));
	TestFalse(TEXT("A replayed goal never offers controls even after connection readiness"), Historical.bCanPause || Historical.bCanClear);
	State.bGoalFromHistory = false;
	TestFalse(TEXT("Disconnected snapshot cannot offer a live action"), FormatNativePlanGoal(State, TEXT("codex"), false).bCanClear);
	TestFalse(TEXT("Provider method mismatch cannot offer an action"), FormatNativePlanGoal(State, TEXT("claude-code"), true).bCanClear);
	State.ControlMethod = TEXT("_session/goal");
	const auto Claude = FormatNativePlanGoal(State, TEXT("claude-code"), true);
	TestTrue(TEXT("Claude supports clear only"), Claude.bCanClear && !Claude.bCanPause);
	State.ControlMethod = TEXT("_claude/goal/command");
	TestFalse(TEXT("Legacy prompt-backed goal command is display only"), FormatNativePlanGoal(State, TEXT("claude-code"), true).bCanClear);
	State.Plan.Entries.SetNum(300);
	for (auto& Entry : State.Plan.Entries) Entry.Content = FString::ChrN(4000, TEXT('x'));
	State.Objective = FString::ChrN(20000, TEXT('y'));
	const auto Huge = FormatNativePlanGoal(State, TEXT("unknown"), true);
	TestEqual(TEXT("Presentation still bounds directly injected item count"), Huge.Entries.Num(), FState::MaxPlanEntries);
	TestEqual(TEXT("Each plan description remains bounded"), Huge.Entries[0].Content.Len(), FState::MaxPlanText);
	TestTrue(TEXT("Goal detail is bounded with room for explanatory labels"), Huge.GoalDetail.ToString().Len() < FState::MaxGoalText + 512);
	TestTrue(TEXT("Oversized plan is labeled shortened"), Huge.bTruncated);
	State.ControlState = FRuntimeHostSessionBridge::EGoalControlState::WaitingForAgent;
	TestTrue(TEXT("Pending state stays ahead of text that narrow layouts may ellipsize"), FormatNativePlanGoal(State, TEXT("codex"), true).Summary.ToString().StartsWith(TEXT("Waiting for goal confirmation")));
	State.ControlState = FRuntimeHostSessionBridge::EGoalControlState::Failed;
	TestTrue(TEXT("Failed action is not hidden after a long objective"), FormatNativePlanGoal(State, TEXT("codex"), true).Summary.ToString().StartsWith(TEXT("Goal action not confirmed")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePlanGoalIdentityTest, "NeoStack.NativeChat.PlanGoal.SessionIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePlanGoalIdentityTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	auto Widget = BuildNativePlanGoal(); SetNativePlanGoalSession(Widget, TEXT("native-plan-fixture-a"));
	FRuntimeHostSessionBridge::FPlanGoalState State;
	State.bHasGoal = true; State.Objective = TEXT("Fixture objective"); State.Status = TEXT("active"); State.ControlMethod = TEXT("_session/goal");
	TestFalse(TEXT("Wrong chat cannot update selected plan"), ApplyNativePlanGoalForTest(Widget, TEXT("native-plan-fixture-b"), State, TEXT("claude-code")));
	TestTrue(TEXT("Current chat publishes bounded data"), ApplyNativePlanGoalForTest(Widget, TEXT("native-plan-fixture-a"), State, TEXT("claude-code")));
	TestFalse(TEXT("Identical push is a layout no-op"), ApplyNativePlanGoalForTest(Widget, TEXT("native-plan-fixture-a"), State, TEXT("claude-code")));
	SetNativePlanGoalSession(Widget, TEXT("native-plan-fixture-a"));
	TestTrue(TEXT("Same-id composer refresh preserves current view"), NativePlanGoalViewForTest(Widget).bVisible);
	FACPSessionManager::Get().OnSessionClosed.Broadcast(TEXT("native-plan-fixture-a"));
	FRuntimeHostSessionBridge::Get().OnPlanGoalChanged.Broadcast(TEXT("native-plan-fixture-a"));
	TestFalse(TEXT("Actual close and late cache event leave no stale goal"), NativePlanGoalViewForTest(Widget).bVisible);
	TestFalse(TEXT("Closed identity rejects late injected data"), ApplyNativePlanGoalForTest(Widget, TEXT("native-plan-fixture-a"), State, TEXT("claude-code")));
	SetNativePlanGoalSession(Widget, TEXT("native-plan-fixture-b"));
	TestFalse(TEXT("Unknown new chat starts empty"), NativePlanGoalViewForTest(Widget).bVisible);
	ShutdownNativePlanGoal(Widget);
	TestFalse(TEXT("Closed panel cannot accept events or restart wake"), ApplyNativePlanGoalForTest(Widget, TEXT("native-plan-fixture-b"), State, TEXT("claude-code")));
	return true;
}

namespace
{
class FNativePlanGoalRenderCheck : public IAutomationLatentCommand
{
public:
	FNativePlanGoalRenderCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InRoot,
		TSharedRef<SWidget> InPlan, TSharedRef<SEditableTextBox> InComposer)
		: Test(InTest), Window(InWindow), Root(InRoot), Plan(InPlan), Composer(InComposer)
	{
		Scale = Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale();
		Window->Resize(FVector2D(320, 420) * Scale);
	}
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Changed < 0.4) return false;
		const FVector2D Size = Root->GetCachedGeometry().GetLocalSize(), Target(320, 420);
		if (!Size.Equals(Target, 4) && FPlatformTime::Seconds() - Changed < 2)
		{
			if (!bAdjusted && Size.X > 0 && Size.Y > 0) { Window->Resize(Window->GetClientSizeInScreen() + (Target - Size) * Scale); bAdjusted = true; }
			return false;
		}
		const auto& Bounds = Root->GetCachedGeometry();
		const auto& Geometry = Plan->GetCachedGeometry();
		Test->TestTrue(TEXT("Plan fixture renders in logical 320px panel"), Size.Equals(Target, 4));
		Test->TestTrue(TEXT("Expanded details plus header stay bounded"), Geometry.GetLocalSize().Y > 100 && Geometry.GetLocalSize().Y <= 252);
		Test->TestTrue(TEXT("Expanded plan fits available width"), Geometry.GetLocalSize().X <= Size.X && Geometry.GetLocalSize().X > 0);
		const auto& ComposerGeometry = Composer->GetCachedGeometry();
		const auto End = Bounds.AbsoluteToLocal(ComposerGeometry.GetAbsolutePosition() + ComposerGeometry.GetAbsoluteSize());
		Test->TestTrue(TEXT("Composer remains visible beneath expanded content"), End.Y <= Size.Y + 1 && ComposerGeometry.GetLocalSize().Y > 20);
		Test->TestEqual(TEXT("Plan updates preserve a typed draft"), Composer->GetText().ToString(), FString(TEXT("Keep my draft")));
		TArray<FColor> Pixels; FIntVector PixelSize;
		if (Test->TestTrue(TEXT("Capture expanded native plan and goal"), FSlateApplication::Get().TakeScreenshot(Root, Pixels, PixelSize)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat/plan-goal320.png");
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save plan/goal test screenshot"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), PixelSize.X, PixelSize.Y)));
		}
		ShutdownNativePlanGoal(Plan); Window->SetContent(SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Window); return true;
	}
private:
	FAutomationTestBase* Test; TSharedRef<SWindow> Window; TSharedRef<SWidget> Root, Plan;
	TSharedRef<SEditableTextBox> Composer;
	float Scale = 1; bool bAdjusted = false; double Changed = FPlatformTime::Seconds();
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePlanGoalRenderingTest, "NeoStack.NativeChat.PlanGoal.NarrowRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativePlanGoalRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	auto Plan = BuildNativePlanGoal(); SetNativePlanGoalSession(Plan, TEXT("native-plan-render-fixture"));
	FRuntimeHostSessionBridge::FPlanGoalState State;
	State.bHasGoal = true; State.Objective = TEXT("Make the native chat fast and comfortable. Keep the composer usable while progress updates arrive.");
	State.Status = TEXT("active"); State.ControlMethod = TEXT("_codex/session/goal_control"); State.TokenBudget = 20000; State.TimeUsedSeconds = 76;
	State.ControlState = FRuntimeHostSessionBridge::EGoalControlState::WaitingForAgent;
	State.ControlMessage = TEXT("Request queued; waiting for the agent to confirm.");
	for (int32 I = 0; I < 128; ++I)
	{
		auto& Entry = State.Plan.Entries.AddDefaulted_GetRef();
		Entry.Content = FString::Printf(TEXT("Step %d: Inspect source, apply the change, and validate the result."), I + 1);
		Entry.Status = I == 0 ? EACPPlanEntryStatus::Completed : I == 1 ? EACPPlanEntryStatus::InProgress : EACPPlanEntryStatus::Pending;
	}
	State.TotalPlanEntries = 128;
	ApplyNativePlanGoalForTest(Plan, TEXT("native-plan-render-fixture"), State, TEXT("codex")); ExpandNativePlanGoalForTest(Plan, true);
	TSharedPtr<SEditableTextBox> Composer;
	auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(8)
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight(1)[SNew(STextBlock).Font(FNativeChatStyle::Get().LabelFont).Text(FText::FromString(TEXT("Conversation remains usable")))]
			+ SVerticalBox::Slot().AutoHeight()[Plan]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[SAssignNew(Composer, SEditableTextBox).MinDesiredWidth(0).Font(FNativeChatStyle::Get().LabelFont).Text(FText::FromString(TEXT("Keep my draft")))]];
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native plan and goal test"))).ClientSize(FVector2D(320, 420)).MinWidth(240).MinHeight(240)[Root];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativePlanGoalRenderCheck(this, Window, Root, Plan, Composer.ToSharedRef()));
	return true;
}
}
#endif
