// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatSelection.h"
#include "NativeChat/NativeChatDocument.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Misc/AutomationTest.h"

namespace NeoStackNativeChat
{
namespace
{
// Three paragraphs of one message plus a draft box, driven with real pointer
// events through Slate so capture, focus and hit-testing all take part.
class FSelectionRenderCheck final : public IAutomationLatentCommand
{
public:
	explicit FSelectionRenderCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Group = MakeShared<FNativeTextSelectionGroup>();
		const FGuid Message = FGuid::NewGuid();
		auto Column = SNew(SVerticalBox);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			auto Row = MakeShared<FTranscriptBlock>(); Row->Id.MessageId = Message; Row->Id.PartIndex = Index;
			Row->Presentation = MakeShared<FTranscriptRowPresentation>();
			Rows.Add(Row);
			Texts.Add(MakeText(Index));
			Texts.Last()->JoinSelectionGroup(Group, Row);
			Holders.Add(SNew(SBox)[Texts.Last().ToSharedRef()]);
			Column->AddSlot().AutoHeight().Padding(0, 0, 0, 10)[Holders.Last().ToSharedRef()];
		}
		Column->AddSlot().AutoHeight()[SAssignNew(Draft, SEditableTextBox)];
		Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)[Column];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Cross-widget selection fixture"))).ClientSize(FVector2D(420, 220))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); Started = Changed = FPlatformTime::Seconds();
	}
	~FSelectionRenderCheck() override { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 25) { Test->AddError(FString::Printf(TEXT("Selection rendering timed out at step %d"), Step)); return Finish(); }
		if (Now - Changed < .25) return false;
		if (Step == 0)
		{
			if (!Ready()) return false;
			const FVector2D From = Start(0), To = End(2);
			Drag(From, To);
			Test->TestTrue(TEXT("The anchor paragraph is selected"), Texts[0]->AnyTextSelected());
			Test->TestEqual(TEXT("A paragraph inside the drag is selected whole"), Texts[1]->GetSelectedText().ToString(), Paragraph(1));
			Test->TestTrue(TEXT("The target paragraph is selected"), Texts[2]->AnyTextSelected());
			Test->TestTrue(TEXT("The selection spans widgets"), Group->SpansWidgets());
			Test->TestEqual(TEXT("Copy joins paragraphs with blank lines"), Group->SelectedText(), Expected());
			// Slate's ClearSelection leaves the painted highlight behind; every
			// path that drops a member's share must also take its paint away.
			Test->TestTrue(TEXT("Selected paragraphs paint a highlight"), Highlights(0) > 0 && Highlights(1) > 0 && Highlights(2) > 0);
			Drag(To, From);
			Test->TestEqual(TEXT("Dragging upwards reads the same text"), Group->SelectedText(), Expected());
			Drag(Start(1), End(1));
			Test->TestFalse(TEXT("A drag inside one paragraph leaves the others alone"), Texts[0]->AnyTextSelected() || Texts[2]->AnyTextSelected() || Group->SpansWidgets());
			Test->TestEqual(TEXT("A single-paragraph selection still reads through the group"), Group->SelectedText(), Paragraph(1));
			Test->TestEqual(TEXT("Paragraphs outside a new drag paint nothing"), Highlights(0) + Highlights(2), 0);
			Drag({ From, To, End(0) });
			Test->TestFalse(TEXT("Retreating a drag releases the paragraphs it left"), Texts[1]->AnyTextSelected() || Texts[2]->AnyTextSelected());
			Test->TestEqual(TEXT("Paragraphs a drag retreated from paint nothing"), Highlights(1) + Highlights(2), 0);
			Test->TestTrue(TEXT("The anchor keeps its selection after a retreat"), Texts[0]->AnyTextSelected());
			Drag(From, To);
			Step = 1; Changed = Now; return false;
		}
		if (Step == 1)
		{
			// The transcript rebuilds row widgets as they scroll; a rebuilt row
			// takes its share of the selection back from the group.
			Texts[1].Reset();
			const auto Replacement = MakeText(1);
			Holders[1]->SetContent(Replacement);
			Replacement->JoinSelectionGroup(Group, Rows[1]);
			Test->TestEqual(TEXT("A rebuilt row restores its selection"), Replacement->GetSelectedText().ToString(), Paragraph(1));
			Texts[1] = Replacement;
			Test->TestEqual(TEXT("Copy after a rebuild is unchanged"), Group->SelectedText(), Expected());
			FSlateApplication::Get().SetKeyboardFocus(Draft, EFocusCause::SetDirectly);
			Test->TestFalse(TEXT("Focusing the draft clears every paragraph"), Texts[0]->AnyTextSelected() || Texts[1]->AnyTextSelected() || Texts[2]->AnyTextSelected());
			Test->TestTrue(TEXT("A cleared group copies nothing"), Group->SelectedText().IsEmpty());
			Test->TestEqual(TEXT("Focusing the draft takes every highlight away"), Highlights(0) + Highlights(1) + Highlights(2), 0);
			// The rebuilt paragraph needs a paint before a drag can reach it.
			Step = 2; Changed = Now; return false;
		}
		if (Step == 2)
		{
			// The context menu takes focus while it is open. The engine keeps its
			// selection through that so Copy has something to copy; so must the group.
			Drag(Start(0), End(2));
			Test->TestEqual(TEXT("A drag after the rebuild selects all three paragraphs"), Group->SelectedText(), Expected());
			Click(Start(1) + FVector2D(6, 4), EKeys::RightMouseButton);
			Test->TestTrue(TEXT("A right click inside the selection opens a menu"), FSlateApplication::Get().AnyMenusVisible());
			Test->TestEqual(TEXT("The selection survives the context menu opening"), Group->SelectedText(), Expected());
			Test->TestTrue(TEXT("Every paragraph still paints while the menu is open"), Highlights(0) > 0 && Highlights(1) > 0 && Highlights(2) > 0);
			FSlateApplication::Get().DismissAllMenus();
			Step = 3; Changed = Now; return false;
		}
		if (Step == 3)
		{
			Test->TestFalse(TEXT("The menu is gone"), FSlateApplication::Get().AnyMenusVisible());
			Test->TestEqual(TEXT("Closing the menu keeps the selection"), Group->SelectedText(), Expected());
			FSlateApplication::Get().SetKeyboardFocus(Draft, EFocusCause::SetDirectly);
			Test->TestTrue(TEXT("Focus leaving after the menu clears the group"), Group->SelectedText().IsEmpty());
			Test->TestEqual(TEXT("No highlight remains after the menu round trip"), Highlights(0) + Highlights(1) + Highlights(2), 0);
			return Finish();
		}
		return false;
	}
private:
	static FString Paragraph(int32 Index)
	{
		static const TCHAR* Lines[] = { TEXT("First paragraph one"), TEXT("Second paragraph two"), TEXT("Third paragraph three") };
		return Lines[Index];
	}
	static FString Expected() { return Paragraph(0) + TEXT("\n\n") + Paragraph(1) + TEXT("\n\n") + Paragraph(2); }
	TSharedRef<SNativeSelectableText> MakeText(int32 Index)
	{
		return SNew(SNativeSelectableText).Text(FText::FromString(Paragraph(Index))).IsReadOnly(true).AutoWrapText(true)
			.Font(FNativeChatStyle::ReadingFont(10));
	}
	bool Ready() const
	{
		for (const auto& Text : Texts) if (Text->GetCachedGeometry().GetLocalSize().X <= 0) return false;
		return Draft->GetCachedGeometry().GetLocalSize().X > 0;
	}
	int32 Highlights(int32 Index) const { return Texts[Index]->SelectionHighlightCount(); }
	FVector2D Start(int32 Index) const { return FVector2D(Texts[Index]->GetCachedGeometry().GetAbsolutePosition()) + FVector2D(1, 2); }
	FVector2D End(int32 Index) const
	{
		const FGeometry& Geometry = Texts[Index]->GetCachedGeometry();
		return FVector2D(Geometry.GetAbsolutePosition()) + FVector2D(Geometry.GetAbsoluteSize()) - FVector2D(1, 2);
	}
	static void Drag(const FVector2D& From, const FVector2D& To) { Drag({ From, To }); }
	// Press at the first point, move through the rest, release at the last.
	static void Drag(std::initializer_list<FVector2D> Points)
	{
		TSet<FKey> Pressed; Pressed.Add(EKeys::LeftMouseButton);
		auto& App = FSlateApplication::Get();
		FVector2D Previous = *Points.begin();
		App.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(0, Previous, Previous, Pressed, EKeys::LeftMouseButton, 0, FModifierKeysState()));
		for (const FVector2D& Point : Points)
		{
			if (Point == Previous) continue;
			const FVector2D Middle = (Previous + Point) * 0.5;
			App.ProcessMouseMoveEvent(FPointerEvent(0, Middle, Previous, Middle - Previous, Pressed, FModifierKeysState()));
			App.ProcessMouseMoveEvent(FPointerEvent(0, Point, Middle, Point - Middle, Pressed, FModifierKeysState()));
			Previous = Point;
		}
		App.ProcessMouseButtonUpEvent(FPointerEvent(0, Previous, Previous, TSet<FKey>(), EKeys::LeftMouseButton, 0, FModifierKeysState()));
	}
	static void Click(const FVector2D& At, const FKey& Button)
	{
		TSet<FKey> Pressed; Pressed.Add(Button);
		auto& App = FSlateApplication::Get();
		App.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(0, At, At, Pressed, Button, 0, FModifierKeysState()));
		App.ProcessMouseButtonUpEvent(FPointerEvent(0, At, At, TSet<FKey>(), Button, 0, FModifierKeysState()));
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (Cleaned) return; Cleaned = true;
		FSlateApplication::Get().DismissAllMenus();
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FNativeTextSelectionGroup> Group;
	TArray<TSharedPtr<FTranscriptBlock>> Rows;
	TArray<TSharedPtr<SNativeSelectableText>> Texts;
	TArray<TSharedPtr<SBox>> Holders;
	TSharedPtr<SEditableTextBox> Draft;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Root;
	TWeakPtr<SWidget> PreviousFocus;
	bool Cleaned = false;
	int32 Step = 0;
	double Started = 0, Changed = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSelectionRenderingTest, "NeoStack.NativeChat.Selection.CrossWidgetDragRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSelectionRenderingTest::RunTest(const FString&)
{
	if (!RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FSelectionRenderCheck(this));
	return true;
}
}
#endif
