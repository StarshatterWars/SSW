// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/Tests/NativeChatToolActionsTestSource.h"
#include "NativeChat/NativeChatRows.h"
#include "NativeChat/NativeChatToolDetail.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat
{
namespace
{
class FToolTerminalRenderCheck final : public IAutomationLatentCommand
{
public:
	explicit FToolTerminalRenderCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget(); Source = MakeShared<ToolActionTest::FSource>();
		Source->Start(TEXT("call-a"), TEXT("terminal-a")); Source->Start(TEXT("call-b"), TEXT("terminal-b"));
		ActionA = BuildNativeToolActionsForTest(Source.ToSharedRef(), Source->Session, Source->Message, TEXT("call-a"), [this] { return Current; });
		ActionB = BuildNativeToolActionsForTest(Source.ToSharedRef(), Source->Session, Source->Message, TEXT("call-b"), [this] { return Current; });
		Button = StaticCastSharedPtr<SButton>(ToolActionTest::Find(ActionA.ToSharedRef(), TEXT("NativeChat.ToolTerminal.Stop")));
		auto MakeRow = [&](int32 Part, TSharedPtr<SWidget> Actions)
		{
			auto Row = MakeShared<FTranscriptBlock>(); Row->Id.MessageId = Source->Message; Row->Id.PartIndex = Part;
			Row->Presentation = MakeShared<FTranscriptRowPresentation>(); Row->Presentation->Kind = ETranscriptRowKind::Tool;
			Row->Presentation->Title = FText::FromString(TEXT("Run")); Row->Presentation->Label = FText::FromString(Part == 0 ? TEXT("First tool") : TEXT("Sibling tool"));
			Row->Presentation->Started = FDateTime::Now();
			if (Part == 0) Row->Presentation->ToolInput = MakeShared<FNativeToolDetailRecord>();
			return MakeActivityRow(Row, FOnClicked::CreateLambda([] { return FReply::Handled(); }), 9, {}, Part == 0, Actions, FOnClicked::CreateLambda([this] { ++DetailOpens; return FReply::Handled(); }));
		};
		Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[MakeRow(0, ActionA)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)[MakeRow(1, ActionB)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)[SAssignNew(Draft, SEditableTextBox)]];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned tool terminal stop fixture"))).ClientSize(FVector2D(320,240))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); Started = Changed = FPlatformTime::Seconds();
	}
	~FToolTerminalRenderCheck() override { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 25) { Test->AddError(FString::Printf(TEXT("Tool stop rendering timed out at step %d"), Step)); Capture(TEXT("tool-stop-failure.png")); return Finish(); }
		if (Now - Changed < .25) return false;
		if (Step == 0)
		{
			if (!SizeReady(FVector2D(320,240))) return false;
			if (!Test->TestTrue(TEXT("Actual production tool Stop button is rendered"), Button && Button->IsEnabled() && Button->GetCachedGeometry().GetLocalSize().X > 0)) return Finish();
			FSlateApplication::Get().SetKeyboardFocus(Draft, EFocusCause::SetDirectly);
			for (TCHAR C : FString(TEXT("Preserved draft"))) FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(C, FModifierKeysState(), 0, false));
			const auto Details = StaticCastSharedPtr<SButton>(ToolActionTest::Find(Root.ToSharedRef(), TEXT("NativeChat.ToolDetail")));
			Test->TestTrue(TEXT("Recorded details retain the enabled owned action"), Details && Details->IsEnabled());
			if (Details) Details->SimulateClick();
			Test->TestEqual(TEXT("Details invokes only its supplied owner"), DetailOpens, 1);
			CheckBounds(); Capture(TEXT("tool-stop320.png"));
			Resize(FVector2D(1024,240)); Adjusted = false; Step = 8; Changed = Now; return false;
		}
		if (Step == 8)
		{
			if (!SizeReady(FVector2D(1024,240))) return false;
			CheckBounds(); Capture(TEXT("tool-stop-running1024.png"));
			Resize(FVector2D(320,240)); Adjusted = false; Step = 9; Changed = Now; return false;
		}
		if (Step == 9)
		{
			if (!SizeReady(FVector2D(320,240))) return false;
			Source->bAdmit = false; Button->SimulateClick();
			Test->TestTrue(TEXT("Rejected Stop remains enabled and sends no request"), Button->IsEnabled() && Source->Requests.IsEmpty());
			Step = 10; Changed = Now; return false;
		}
		if (Step == 10)
		{
			CheckBounds(); Capture(TEXT("tool-stop-rejected320.png")); Resize(FVector2D(1024,240)); Adjusted = false; Step = 11; Changed = Now; return false;
		}
		if (Step == 11)
		{
			if (!SizeReady(FVector2D(1024,240))) return false;
			CheckBounds(); Capture(TEXT("tool-stop-rejected1024.png")); Source->bAdmit = true;
			Resize(FVector2D(320,240)); Adjusted = false; Step = 12; Changed = Now; return false;
		}
		if (Step == 12)
		{
			if (!SizeReady(FVector2D(320,240))) return false;
			Reads = Source->Reads; Step = 1; Changed = Now; return false;
		}
		if (Step == 1)
		{
			Test->TestEqual(TEXT("Idle layout and paint never poll terminal ownership"), Source->Reads, Reads);
			FSlateApplication::Get().SetKeyboardFocus(Button, EFocusCause::SetDirectly);
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 32, 32));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 32, 32));
			Test->TestTrue(TEXT("Normal keyboard activation dispatches exact first tool only"), Source->Requests.Num() == 1 && Source->Requests[0].Value == TEXT("terminal-a"));
			FRuntimeToolTerminalSnapshot Other; Source->Read(Source->Session, Source->Message, TEXT("call-b"), Other);
			Test->TestTrue(TEXT("Sibling tool remains running and independently enabled"), Other.State == ERuntimeToolTerminalState::Running);
			Test->TestFalse(TEXT("Requested Stop immediately disables without a prepass"), Button->IsEnabled());
			FSlateApplication::Get().SetKeyboardFocus(Draft, EFocusCause::SetDirectly); Reads = Source->Reads; Next(Now); return false;
		}
		if (Step == 2)
		{
			Test->TestEqual(TEXT("Requested state has no polling timer or cache reads"), Source->Reads, Reads);
			Test->TestTrue(TEXT("Terminal state updates preserve the unsent draft and its focus"), Draft->GetText().ToString() == TEXT("Preserved draft") && Draft->HasKeyboardFocus());
			Test->TestFalse(TEXT("Event-owned wake retires after settled layout"), ActionA->HasActiveTimers() || ActionB->HasActiveTimers());
			CheckBounds(); Capture(TEXT("tool-stop-requested320.png"));
			Resize(FVector2D(1024,240)); Adjusted = false; Step = 20; Changed = Now; return false;
		}
		if (Step == 20)
		{
			if (!SizeReady(FVector2D(1024,240))) return false;
			CheckBounds(); Capture(TEXT("tool-stop-requested1024.png"));
			Source->Apply(ToolActionTest::Terminal(TEXT("call-a"), TEXT("terminal-a"), true, TEXT("terminal_exit")));
			Button->SimulateClick(); Test->TestEqual(TEXT("Retained exited button cannot send a second request"), Source->Requests.Num(), 1);
			Test->TestTrue(TEXT("Runtime exit immediately removes only its action"), ActionA->GetVisibility() == EVisibility::Collapsed && ActionB->GetVisibility().IsVisible());
			Step = 3; Changed = Now; return false;
		}
		if (Step == 3)
		{
			if (!SizeReady(FVector2D(1024,240))) return false;
			CheckBounds(); Capture(TEXT("tool-stop1024.png"));
			Resize(FVector2D(320,240)); Adjusted = false; Step = 4; Changed = Now; return false;
		}
		if (Step == 4)
		{
			if (!SizeReady(FVector2D(320,240))) return false;
			CheckBounds(); Capture(TEXT("tool-stop-exited320.png")); Current = false;
			const auto OtherButton = StaticCastSharedPtr<SButton>(ToolActionTest::Find(ActionB.ToSharedRef(), TEXT("NativeChat.ToolTerminal.Stop")));
			OtherButton->SimulateClick(); Test->TestEqual(TEXT("Closed/switched view's retained tool is inert"), Source->Requests.Num(), 1);
			return Finish();
		}
		return false;
	}
private:
	void Resize(FVector2D Target)
	{ Window->Resize(Window->GetClientSizeInScreen() + (Target - Root->GetCachedGeometry().GetLocalSize()) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()); }
	bool SizeReady(FVector2D Target)
	{
		const auto Actual = Root->GetCachedGeometry().GetLocalSize(); if (Actual.Equals(Target, 4)) return true;
		if (!Adjusted && Actual.X > 0) { Resize(Target); Adjusted = true; } return false;
	}
	void CheckBounds()
	{
		const auto& Bounds = Root->GetCachedGeometry();
		const auto Details = ToolActionTest::Find(Root.ToSharedRef(), TEXT("NativeChat.ToolDetail"));
		if (Test->TestTrue(TEXT("Details pill is present"), Details.IsValid()))
		{
			const auto& G = Details->GetCachedGeometry();
			const auto A = Bounds.AbsoluteToLocal(G.GetAbsolutePosition()), B = Bounds.AbsoluteToLocal(G.GetAbsolutePosition()+G.GetAbsoluteSize());
			Test->TestTrue(TEXT("Details uses compact actionable height and fits pane"), G.GetLocalSize().Y >= 28 && A.X >= 0 && B.X <= Bounds.GetLocalSize().X+1);
			CheckLabel(Details.ToSharedRef(), TEXT("NativeChat.Design.ActionLabel"));
		}
		for (const auto& Action : {ActionA, ActionB})
		{
			if (!Action->GetVisibility().IsVisible()) continue;
			CheckLabel(Action.ToSharedRef(), TEXT("NativeChat.ToolTerminal.StopLabel"));
			const auto& Geometry = Action->GetCachedGeometry();
			const auto Start = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition());
			const auto End = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize());
			Test->TestTrue(TEXT("Tool action remains within narrow/wide pane bounds"), Start.X >= 0 && End.X <= Bounds.GetLocalSize().X + 1 && End.Y <= Bounds.GetLocalSize().Y + 1);
		}
	}
	void CheckLabel(TSharedRef<SWidget> Action, FName Tag)
	{
		const auto Label = StaticCastSharedPtr<STextBlock>(ToolActionTest::Find(Action, Tag));
		if (!Test->TestTrue(TEXT("Rendered action label exists"), Label.IsValid())) return;
		const auto& G = Label->GetCachedGeometry(); const auto& A = Action->GetCachedGeometry();
		const FVector2D Ink = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Label->GetText(), Label->GetFont());
		const auto Origin = A.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
		Test->TestTrue(TEXT("Full action text fits its actual label allocation without ellipsis"), Ink.X <= G.GetLocalSize().X + .5f);
		Test->TestTrue(TEXT("Full action text stays inside its actual control"), Origin.X >= 0 && Origin.X + Ink.X <= A.GetLocalSize().X + .5f);
	}
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Capture real tool row pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name; IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save tool Stop capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
	}
	void Next(double Now) { ++Step; Changed = Now; }
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (Cleaned) return; Cleaned = true; Current = false;
		if (ActionA) ShutdownNativeToolActions(ActionA.ToSharedRef()); if (ActionB) ShutdownNativeToolActions(ActionB.ToSharedRef());
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
	}
	FAutomationTestBase* Test;
	TSharedPtr<ToolActionTest::FSource> Source;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Root, ActionA, ActionB;
	TSharedPtr<SButton> Button;
	TSharedPtr<SEditableTextBox> Draft;
	TWeakPtr<SWidget> PreviousFocus;
	bool Current = true, Cleaned = false, Adjusted = false;
	int32 Step = 0, Reads = 0, DetailOpens = 0;
	double Started = 0, Changed = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolTerminalRenderingTest, "NeoStack.NativeChat.ToolTerminal.InteractionRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeToolTerminalRenderingTest::RunTest(const FString&)
{
	if (!RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FToolTerminalRenderCheck(this)); return true;
}
}
#endif
