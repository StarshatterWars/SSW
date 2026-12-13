// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatRows.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/SWindow.h"

namespace
{
FString TableRow(int32 Columns, const FString& Value)
{
	FString Result = TEXT("|");
	for (int32 Index = 0; Index < Columns; ++Index) Result += Value + TEXT("|");
	return Result + TEXT("\n");
}
void CollectCells(const TSharedRef<SWidget>& Widget, TArray<TSharedPtr<SMultiLineEditableText>>& Cells)
{
	if (Widget->GetTag() == TEXT("NativeChat.TableCell")) Cells.Add(StaticCastSharedRef<SMultiLineEditableText>(Widget));
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index) CollectCells(Children->GetChildAt(Index), Cells);
}
struct FTableFixture
{
	NeoStackNativeChat::FTranscriptDocument Document;
	NeoStackNativeChat::FTranscriptPresentation Presentation;
	FACPChatMessage Message;
	TArray<NeoStackNativeChat::FTranscriptBlockPtr> Rows;
	uint64 Revision = 0;
	FTableFixture() { Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true; Message.ContentBlocks.AddDefaulted(); }
	NeoStackNativeChat::FTranscriptBlockPtr SetText(const FString& Source)
	{
		using namespace NeoStackNativeChat;
		Message.ContentBlocks[0].Text = Source;
		Document.UpdateMessage(Message, ++Revision);
		Presentation.Rebuild(Document, {Message.MessageId}, Rows);
		// The answer's first body row; the receipt row precedes it.
		const auto* Body = Rows.FindByPredicate([](const FTranscriptBlockPtr& Row) { return Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Text; });
		return Body ? *Body : nullptr;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTableBudgetTest, "NeoStack.NativeChat.Presentation.TableBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTableBudgetTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FMarkdownTableData Data;
	const FString Valid = TEXT("| Name | Value |\n| --- | --- |\n| A\\|B | `x|y` |\n");
	TestEqual(TEXT("Escaped and inline-code pipes stay inside their cells"), ParseMarkdownTable(Valid, Data), EMarkdownTableParseResult::RichTable);
	if (Data.Cells.Num() == 2 && Data.Cells[1].Num() == 2)
	{
		TestEqual(TEXT("Escapes remain lossless until Markdown display"), Data.Cells[1][0], FString(TEXT("A\\|B")));
		TestEqual(TEXT("Code content is not split into columns"), Data.Cells[1][1], FString(TEXT("`x|y`")));
	}
	else AddError(TEXT("Expected a two-column, two-row table."));
	FString AtLimit = TableRow(MaxRichTableColumns, TEXT("x")) + TableRow(MaxRichTableColumns, TEXT("---"));
	for (int32 Row = 1; Row < MaxRichTableCells / MaxRichTableColumns; ++Row) AtLimit += TableRow(MaxRichTableColumns, TEXT("x"));
	TestEqual(TEXT("The complete cell budget remains rich"), ParseMarkdownTable(AtLimit, Data), EMarkdownTableParseResult::RichTable);
	TestEqual(TEXT("Another row uses plain text rather than allocating more cells"), ParseMarkdownTable(AtLimit + TableRow(MaxRichTableColumns, TEXT("x")), Data), EMarkdownTableParseResult::PlainText);
	TestTrue(TEXT("An unsupported table leaves no partially accepted rich cells"), Data.Cells.IsEmpty());
	TestEqual(TEXT("Wide tables use the lossless fallback"), ParseMarkdownTable(TableRow(MaxRichTableColumns + 1, TEXT("x")) + TableRow(MaxRichTableColumns + 1, TEXT("---")), Data), EMarkdownTableParseResult::PlainText);
	const FString Dense = FString::ChrN(1024, TEXT('|')) + TEXT("\n|---|\n");
	TestEqual(TEXT("A small maliciously dense row cannot allocate thousands of widgets"), ParseMarkdownTable(Dense, Data), EMarkdownTableParseResult::PlainText);
	FTableFixture Fixture;
	const auto Row = Fixture.SetText(Dense);
	if (!TestTrue(TEXT("Oversized rich table has a readable row"), Row.IsValid())) return false;
	TestFalse(TEXT("The projection does not construct a rich grid"), Row->Presentation->bTable);
	TestFalse(TEXT("Fallback text is not reinterpreted as inline Markdown"), Row->Presentation->bMarkdown);
	TestEqual(TEXT("The display fallback contains the entire table"), FTranscriptPresentation::ContentText(*Row), Dense.TrimEnd());
	TestEqual(TEXT("Whole-message copy retains every source character"), Fixture.Document.CopyMessageText(Fixture.Message.MessageId), Dense);
	// Direct callers receive one selectable text widget instead of an unbounded grid.
	const auto TableSource = Fixture.Document.GetMessageBlocks(Fixture.Message.MessageId)[0];
	const auto Notifications = MakeShared<int32>(0);
	auto Widget = MakeMarkdownTable(TableSource, FSimpleDelegate(), 10, 9, true,
		FSimpleDelegate::CreateLambda([Notifications] { ++*Notifications; })); Widget->SlatePrepass(1.0f);
	TestEqual(TEXT("Fallback construction does not invalidate its generating list"), *Notifications, 0);
	TArray<TSharedPtr<SMultiLineEditableText>> Cells; CollectCells(Widget, Cells);
	TestTrue(TEXT("The defensive widget fallback allocates no rich cells"), Cells.IsEmpty());
	Fixture.SetText(Dense); RefreshMarkdownTableForTest(Widget);
	TestEqual(TEXT("Equivalent fallback source does not notify"), *Notifications, 0);
	Fixture.SetText(TEXT("First fallback line\nSecond fallback line\nThird fallback line"));
	TestTrue(TEXT("Real document mutation retains the widget's canonical source block"), Fixture.Document.GetMessageBlocks(Fixture.Message.MessageId)[0] == TableSource);
	RefreshMarkdownTableForTest(Widget); Widget->SlatePrepass(1.0f);
	TestEqual(TEXT("Changed fallback text notifies once"), *Notifications, 1);
	Fixture.SetText(Valid); RefreshMarkdownTableForTest(Widget);
	Cells.Reset(); CollectCells(Widget, Cells);
	TestEqual(TEXT("Returning from fallback builds the actual four rich cells"), Cells.Num(), 4);
	TestEqual(TEXT("Fallback removal and all new cells share one notification"), *Notifications, 2);
	RefreshMarkdownTableForTest(Widget);
	TestEqual(TEXT("No-op rich refresh does not notify"), *Notifications, 2);
	Fixture.SetText(TEXT("Returned to selectable fallback")); RefreshMarkdownTableForTest(Widget);
	Cells.Reset(); CollectCells(Widget, Cells);
	TestTrue(TEXT("Rich-to-fallback transition removes all rich cells"), Cells.IsEmpty());
	TestEqual(TEXT("Rich-to-fallback transition notifies once"), *Notifications, 3);
	RefreshMarkdownTableForTest(Widget); Cells.Reset(); CollectCells(Widget, Cells);
	TestTrue(TEXT("Repeated fallback refresh does not resurrect previous rich cells"), Cells.IsEmpty());
	TestEqual(TEXT("Repeated fallback refresh remains quiet"), *Notifications, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTableIdentityTest, "NeoStack.NativeChat.Presentation.StableTableCells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTableIdentityTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTableFixture Fixture;
	const auto Row = Fixture.SetText(TEXT("| Name | Value |\n| --- | --- |\n| First | Pending |\n"));
	const auto Notifications = MakeShared<int32>(0);
	auto Widget = MakeMarkdownTable(Row, FSimpleDelegate(), 10, 9, true,
		FSimpleDelegate::CreateLambda([Notifications] { ++*Notifications; }));
	Widget->SlatePrepass(1.0f);
	TestEqual(TEXT("Rich construction does not invalidate its generating list"), *Notifications, 0);
	TArray<TSharedPtr<SMultiLineEditableText>> Before; CollectCells(Widget, Before);
	if (!TestEqual(TEXT("Two rows construct four cells"), Before.Num(), 4)) return false;
	const auto UpdatedRow = Fixture.SetText(TEXT("| Name | Value |\n| --- | --- |\n| First | Complete |\n| Second | Pending |\n"));
	TestTrue(TEXT("Streaming retains the projected table row"), UpdatedRow == Row);
	RefreshMarkdownTableForTest(Widget);
	TestEqual(TEXT("Text updates and added cells coalesce into one notification"), *Notifications, 1);
	Widget->SlatePrepass(1.0f);
	TArray<TSharedPtr<SMultiLineEditableText>> After; CollectCells(Widget, After);
	if (!TestEqual(TEXT("Appending a row adds only two cells"), After.Num(), 6)) return false;
	for (int32 Index = 0; Index < Before.Num(); ++Index) TestTrue(TEXT("Existing cell widget survives a streaming revision"), Before[Index] == After[Index]);
	TestEqual(TEXT("Changed cell updates in place"), After[3]->GetText().ToString(), FString(TEXT("Complete")));
	const FString LongValue = TEXT("This long value wraps to several lines before the first rendered frame and does not depend on cached paint geometry.");
	Fixture.SetText(TEXT("| Name | Value |\n| --- | --- |\n| First | ") + LongValue + TEXT(" |\n"));
	RefreshMarkdownTableForTest(Widget); Widget->SlatePrepass(1.0f);
	TestEqual(TEXT("Text, wrap widths, and removed cells share one notification"), *Notifications, 2);
	TArray<TSharedPtr<SMultiLineEditableText>> Wrapped; CollectCells(Widget, Wrapped);
	TestEqual(TEXT("Removed rows release their cell widgets"), Wrapped.Num(), 4);
	if (Wrapped.Num() == 4)
	{
		TestTrue(TEXT("The first prepass already honors the explicit wrap width"), Wrapped[3]->GetDesiredSize().X <= 280.0f);
		TestTrue(TEXT("Long cell text is already multiline before its first paint"), Wrapped[3]->GetDesiredSize().Y > Wrapped[0]->GetDesiredSize().Y * 2);
	}
	RefreshMarkdownTableForTest(Widget);
	TestEqual(TEXT("Stable cell refresh does not request another layout"), *Notifications, 2);
	return true;
}

namespace
{
class FTableSelectionCheck : public IAutomationLatentCommand
{
public:
	FTableSelectionCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InWidget, TSharedRef<FTableFixture> InFixture, TSharedRef<int32> InNotifications)
		: Test(InTest), Window(InWindow), Widget(InWidget), Fixture(InFixture), Notifications(InNotifications) {}
	virtual bool Update() override
	{
		using namespace NeoStackNativeChat;
		if (FPlatformTime::Seconds() - Started < 0.4) return false;
		TArray<TSharedPtr<SMultiLineEditableText>> Cells; CollectCells(Widget, Cells);
		if (Test->TestEqual(TEXT("Selection fixture has four cells"), Cells.Num(), 4))
		{
			FSlateApplication::Get().SetKeyboardFocus(Cells[2]); Cells[2]->SelectAllText();
			Test->TestTrue(TEXT("A real table cell owns keyboard focus"), Cells[2]->HasKeyboardFocus());
			// Same-width text is the only change, and its widget is selected. This
			// must remain a wholly deferred no-op until that selection is released.
			Fixture->SetText(TEXT("| Name | Value |\n| --- | --- |\n| Later | Pending |\n"));
			RefreshMarkdownTableForTest(Widget); RefreshMarkdownTableForTest(Widget);
			Test->TestEqual(TEXT("Wholly deferred selected-cell update does not notify"), *Notifications, 0);
			Test->TestEqual(TEXT("Deferred-only source leaves displayed cell text intact"), Cells[2]->GetText().ToString(), FString(TEXT("First")));
			Cells[2]->ClearSelection(); RefreshMarkdownTableForTest(Widget);
			Test->TestEqual(TEXT("Actual deferred SetText publishes after selection release"), Cells[2]->GetText().ToString(), FString(TEXT("Later")));
			Test->TestEqual(TEXT("Deferred SetText invalidates exactly once without a new source revision"), *Notifications, 1);
			Cells[2]->SelectAllText();
			Fixture->SetText(TEXT("| Name | Value |\n| --- | --- |\n| Updated | Complete |\n| Second | Pending |\n"));
			RefreshMarkdownTableForTest(Widget);
			Test->TestEqual(TEXT("Other displayed progress and new rows notify once during selection"), *Notifications, 2);
			TArray<TSharedPtr<SMultiLineEditableText>> Updated; CollectCells(Widget, Updated);
			Test->TestTrue(TEXT("Streaming keeps the selected cell and its selection"), Updated.IsValidIndex(2) && Updated[2] == Cells[2] && Cells[2]->AnyTextSelected());
			Test->TestEqual(TEXT("Selected source waits for the reader"), Cells[2]->GetText().ToString(), FString(TEXT("Later")));
			Test->TestEqual(TEXT("Other tool progress still updates while one cell is selected"), Cells[3]->GetText().ToString(), FString(TEXT("Complete")));
			Test->TestEqual(TEXT("New rows are not blocked by a text selection"), Updated.Num(), 6);
			Cells[2]->ClearSelection(); RefreshMarkdownTableForTest(Widget);
			Test->TestEqual(TEXT("Deferred text catches up without replacing its widget"), Cells[2]->GetText().ToString(), FString(TEXT("Updated")));
			Test->TestEqual(TEXT("Second deferred release notifies exactly once"), *Notifications, 3);
			RefreshMarkdownTableForTest(Widget);
			Test->TestEqual(TEXT("Completed table remains quiet on repeated refresh"), *Notifications, 3);
		}
		Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window);
		return true;
	}
private:
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedRef<SWidget> Widget;
	TSharedRef<FTableFixture> Fixture;
	TSharedRef<int32> Notifications;
	double Started = FPlatformTime::Seconds();
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTableSelectionTest, "NeoStack.NativeChat.TableStreamingSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTableSelectionTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	auto Fixture = MakeShared<FTableFixture>();
	const auto Notifications = MakeShared<int32>(0);
	auto Widget = MakeMarkdownTable(Fixture->SetText(TEXT("| Name | Value |\n| --- | --- |\n| First | Pending |\n")), FSimpleDelegate(), 10, 9, true,
		FSimpleDelegate::CreateLambda([Notifications] { ++*Notifications; }));
	TestEqual(TEXT("Selection fixture construction sends no layout notification"), *Notifications, 0);
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native table streaming test"))).ClientSize(FVector2D(600, 300))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FTableSelectionCheck(this, Window, Widget, Fixture, Notifications));
	return true;
}
#endif
