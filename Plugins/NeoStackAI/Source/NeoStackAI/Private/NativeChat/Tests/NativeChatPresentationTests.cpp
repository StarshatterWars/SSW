// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatMarkdown.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SBox.h"
#include "NativeChat/NativeChatPreview.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatPresentationTest, "NeoStack.NativeChat.Presentation.ActivityLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatPresentationTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
	FACPContentBlock Thought; Thought.Type = EACPContentBlockType::Thought; Thought.Text = TEXT("**Inspect the movement component**\nPrivate reasoning detail");
	Message.ContentBlocks.Add(Thought);
	for (int32 Index = 0; Index < 20; ++Index)
	{
		FACPContentBlock Tool; Tool.Type = EACPContentBlockType::ToolCall; Tool.ToolCallId = FString::FromInt(Index);
		Tool.ToolName = TEXT("Read"); Tool.ToolCallKind = TEXT("read"); Tool.ToolArguments = TEXT("{\"file_path\":\"Source/Movement.cpp\"}");
		Tool.ToolCallStatus = Index == 19 ? TEXT("in_progress") : TEXT("completed");
		Message.ContentBlocks.Add(Tool);
		FACPContentBlock Result; Result.Type = EACPContentBlockType::ToolResult; Result.ToolCallId = Tool.ToolCallId;
		Result.ToolCallStatus = Tool.ToolCallStatus; Result.ToolResultContent = Index == 19 ? TEXT("line one\ncurrent progress") : TEXT("File contents");
		Message.ContentBlocks.Add(Result);
	}
	Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
	TestEqual(TEXT("Live compact activity is one receipt row; its steps fold into the body"), Rows.Num(), 1);
	const auto& Receipt = *Rows[0]->Presentation;
	TestEqual(TEXT("The receipt is the activity row"), Receipt.Kind, ETranscriptRowKind::Activity);
	TestTrue(TEXT("The receipt runs while the turn runs"), Receipt.bRunning);
	TestEqual(TEXT("The live header names the newest running tool's verb"), Receipt.Title.ToString(), FString(TEXT("Reading")));
	TestEqual(TEXT("Consecutive same-verb steps merge into one body row after the thought"), Receipt.ActivityRows.Num(), 2);
	if (Receipt.ActivityRows.Num() == 2)
	{
		TestEqual(TEXT("The thought keeps its own row"), Receipt.ActivityRows[0].VerbKey, FString(TEXT("Thinking")));
		TestEqual(TEXT("Twenty reads of one file read as that file"), Receipt.ActivityRows[1].Detail.ToString(), FString(TEXT("Movement.cpp")));
	}
	TestEqual(TEXT("The latest output is shown under the body without opening the result"), Receipt.LiveLine.ToString(), FString(TEXT("current progress")));
	TestTrue(TEXT("No step tally chip"), Receipt.Label.IsEmpty());
	View.Toggle(Rows[0]->Id); View.Rebuild(Document, {Message.MessageId}, Rows);
	TestTrue(TEXT("An open receipt promotes every step to a list row"), Rows.Num() > 20);
	TestTrue(TEXT("An open receipt closes its body rows"), Rows[0]->Presentation->ActivityRows.IsEmpty());
	const auto* Latest = Rows.FindByPredicate([](const auto& Row) { return Row->Presentation->Kind == ETranscriptRowKind::Tool && Row->Id.PartIndex == 39; });
	if (!TestTrue(TEXT("The in-progress tool has its own row when open"), Latest != nullptr)) return false;
	TestEqual(TEXT("Real ACP progress remains running despite an intermediate result"), (*Latest)->Presentation->bRunning, true);
	TestEqual(TEXT("The open tool row previews its newest output"), (*Latest)->Presentation->Preview.ToString(), FString(TEXT("current progress")));
	const auto LatestId = (*Latest)->Id;
	View.Toggle(LatestId); View.Rebuild(Document, {Message.MessageId}, Rows);
	TestTrue(TEXT("Tool details become separate virtualizable rows"), Rows.ContainsByPredicate([&](const auto& Row) { return Row->Id.PartIndex == 39 && Row->Presentation->bDetail; }));
	const FString FullCopy = Document.CopyMessageText(Message.MessageId);
	Message.ContentBlocks.Last().ToolCallStatus = TEXT("failed"); Message.ContentBlocks.Last().bToolSuccess = false;
	Message.bIsStreaming = false;
	FACPContentBlock Answer; Answer.Text = TEXT("## Result\nThe read failed. **Retry** when ready.\n\n```cpp\nreturn false;\n```");
	Message.ContentBlocks.Add(Answer);
	Document.UpdateMessage(Message, 2); View.Rebuild(Document, {Message.MessageId}, Rows);
	TestEqual(TEXT("Completed work keeps its activity receipt"), Rows[0]->Presentation->Kind, ETranscriptRowKind::Activity);
	TestFalse(TEXT("Completed activity is not animated as running"), Rows[0]->Presentation->bRunning);
	TestTrue(TEXT("An explicitly opened child keeps its parent expanded after completion"), Rows[0]->Presentation->bExpanded);
	TestTrue(TEXT("Completion does not remove the tool being inspected"), Rows.ContainsByPredicate([&](const auto& Row) { return Row->Id == LatestId && Row->Presentation->bExpanded; }));
	View.Toggle(Rows[0]->Id); View.Rebuild(Document, {Message.MessageId}, Rows);
	TestFalse(TEXT("Explicitly collapsed work does not keep tool rows alive"), Rows.ContainsByPredicate([](const auto& Row) { return Row->Presentation->Kind == ETranscriptRowKind::Tool; }));
	View.Toggle(Rows[0]->Id); View.Rebuild(Document, {Message.MessageId}, Rows);
	const auto* Failed = Rows.FindByPredicate([&](const auto& Row) { return Row->Id == LatestId; });
	TestTrue(TEXT("Opening the receipt restores the selected tool's expanded state"), Failed && (*Failed)->Presentation->bExpanded);
	TestTrue(TEXT("Failed status survives finalization"), Failed && (*Failed)->Presentation->bFailed);
	TestTrue(TEXT("Folding retains original thought and the complete tool output"), Document.CopyMessageText(Message.MessageId).Contains(Thought.Text)
		&& Document.CopyMessageText(Message.MessageId).Contains(TEXT("line one\ncurrent progress")));
	TestTrue(TEXT("Code fences project a styled code block"), Rows.ContainsByPredicate([](const auto& Row) { return Row->Presentation->bCodeStart && Row->Presentation->Language == TEXT("cpp"); }));
	const auto Saved = Rows;
	TestFalse(TEXT("An unchanged revision does not rebuild row identities"), View.Rebuild(Document, {Message.MessageId}, Rows));
	TestTrue(TEXT("Cached rows retain identity"), Saved == Rows);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatInterleavedActivityTest, "NeoStack.NativeChat.Presentation.InterleavedActivity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatInterleavedActivityTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
	auto AddText = [&](const TCHAR* Text)
	{
		FACPContentBlock Block; Block.Type = EACPContentBlockType::Text; Block.Text = Text;
		Message.ContentBlocks.Add(MoveTemp(Block));
	};
	auto AddTool = [&](const TCHAR* Id)
	{
		FACPContentBlock Block; Block.Type = EACPContentBlockType::ToolCall; Block.ToolCallId = Id;
		Block.ToolName = TEXT("Read"); Block.ToolCallKind = TEXT("read"); Block.ToolCallStatus = TEXT("completed");
		Message.ContentBlocks.Add(MoveTemp(Block));
	};
	auto Rebuild = [&](uint64 Revision)
	{
		Document.UpdateMessage(Message, Revision); View.Rebuild(Document, {Message.MessageId}, Rows);
	};
	auto HasStandingText = [&]
	{
		return Rows.ContainsByPredicate([](const FTranscriptBlockPtr& Row)
		{
			return Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Text && !Row->Presentation->bDetail;
		});
	};

	auto ReceiptHasMessage = [&](const TCHAR* Text)
	{
		return !Rows.IsEmpty() && Rows[0]->Presentation && Rows[0]->Presentation->Kind == ETranscriptRowKind::Activity
			&& Rows[0]->Presentation->ActivityRows.ContainsByPredicate([&](const FTranscriptActivityRow& Live) { return Live.bMessage && Live.Title == Text; });
	};

	AddText(TEXT("Checking the project.")); AddTool(TEXT("read-a"));
	AddText(TEXT("I found the relevant setting.")); AddTool(TEXT("read-b")); Rebuild(1);
	TestFalse(TEXT("A tool arriving after an interim update removes the stale standing answer"), HasStandingText());
	TestTrue(TEXT("The latest interim update moves into the live activity receipt"), ReceiptHasMessage(TEXT("I found the relevant setting.")));
	TestEqual(TEXT("Older receipt rows are closed over with a count, never dropped"), Rows[0]->Presentation->SkippedActivityRows, 1);

	AddText(TEXT("The final streamed answer is current.")); Rebuild(2);
	TestTrue(TEXT("Text after the latest tool becomes the standing answer"), HasStandingText());
	TestEqual(TEXT("The current answer remains the final projected row"), Rows.Last()->GetText().ToString(), FString(TEXT("The final streamed answer is current.")));
	TestEqual(TEXT("The live header reads Writing while the answer streams"), Rows[0]->Presentation->Title.ToString(), FString(TEXT("Writing")));

	AddTool(TEXT("read-c")); Rebuild(3);
	TestFalse(TEXT("A subsequent tool demotes that answer instead of rendering above it"), HasStandingText());
	TestTrue(TEXT("The demoted answer remains available in chronological activity"), ReceiptHasMessage(TEXT("The final streamed answer is current.")));

	Message.bIsStreaming = false; Rebuild(4);
	TestTrue(TEXT("A settled receipt closes its body"), Rows[0]->Presentation->ActivityRows.IsEmpty());
	TestFalse(TEXT("A tool-only ending carries no answer footer"), Rows.ContainsByPredicate([](const FTranscriptBlockPtr& Row) { return Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Footer; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatMarkdownTest, "NeoStack.NativeChat.Presentation.Markdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatMarkdownTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	auto Owner = SNew(SBox);
	auto Layout = FSlateTextLayout::Create(&Owner.Get(), FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"));
	FNativeMarkdownMarshaller Marshaller(false);
	const FString Source = TEXT("## Heading\n**Bold** and *italic* with `code`\n- item\n[docs](https://example.com)\n<literal> & safe");
	Marshaller.SetText(Source, *Layout);
	FString Display; Layout->GetAsText(Display);
	TestTrue(TEXT("Heading markers are removed from rendered text"), Display.StartsWith(TEXT("Heading")));
	TestTrue(TEXT("Inline formatting renders readable text"), Display.Contains(TEXT("Bold and italic with code")));
	TestTrue(TEXT("Literal markup is not interpreted as Slate XML"), Display.Contains(TEXT("<literal> & safe")));
	FString Original; Marshaller.GetText(Original, *Layout);
	TestEqual(TEXT("The editor retains the original Markdown for copying and updates"), Original, Source);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatMarkdownBoundsTest, "NeoStack.NativeChat.Presentation.BoundedStreamingCode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatMarkdownBoundsTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
	FACPContentBlock Text; Text.Text = TEXT("Before code.\n\n```cpp\n");
	FString Code; for (int32 Index = 0; Index < 3000; ++Index) Code += TEXT("const int Value = 42;\n");
	Text.Text += Code; Message.ContentBlocks.Add(Text);
	Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
	const uint64 Before = View.GetParsedCharacters();
	Message.ContentBlocks[0].Text += TEXT("return Value;\n```\n\nAfter code.");
	Document.UpdateMessage(Message, 2); View.Rebuild(Document, {Message.MessageId}, Rows);
	TestTrue(TEXT("Streaming only reparses the bounded unfinished tail"), View.GetParsedCharacters() - Before < 8192);
	int32 CodeRows = 0;
	for (const auto& Row : Rows)
	{
		TestTrue(TEXT("No rich text row exceeds the layout budget"), Row->NumCharacters() <= TranscriptBlockCharacters);
		if (Row->Presentation->bCode) ++CodeRows;
		if (Row->Presentation->bCodeStart)
			TestEqual(TEXT("Copy spans every virtualized code section"), FTranscriptPresentation::CopyCode(Document, Row->Id), Code + TEXT("return Value;\n"));
	}
	TestTrue(TEXT("Long code stays split into virtualizable rows"), CodeRows > 20);
	return true;
}

namespace
{
TSharedPtr<SWidget> FindPresentationWidget(const TSharedRef<SWidget>& Widget, FName Tag)
{
	if (Widget->GetTag() == Tag) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindPresentationWidget(Children->GetChildAt(Index), Tag)) return Found;
	return nullptr;
}

class FNativeShowcaseCheck : public IAutomationLatentCommand
{
public:
	FNativeShowcaseCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InWidget)
		: Test(InTest), Window(InWindow), Widget(InWidget) {}
	virtual bool Update() override
	{
		using namespace NeoStackNativeChat;
		const double Now = FPlatformTime::Seconds();
		if (Now - Changed < 0.7) return false;
		if (Step == 0) { ScrollToStartForTest(Widget); ++Step; Changed = Now; return false; }
		const TCHAR* Names[] = {TEXT("collapsed"), TEXT("activity"), TEXT("thinking"), TEXT("tool")};
		TArray<FColor> Pixels; FIntVector Size;
		const bool Captured = FSlateApplication::Get().TakeScreenshot(Widget, Pixels, Size);
		Test->TestTrue(TEXT("Desktop-style transcript produces a real rendered frame"), Captured && !Pixels.IsEmpty());
		if (Captured && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (FString(TEXT("desktop-")) + Names[Step - 1] + TEXT(".png"));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save Desktop presentation screenshot"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
		Test->TestTrue(TEXT("Expanded chat still constructs a bounded set of visible rows"), VisibleRowsForTest(Widget) < 60);
		if (Step == 4) return Finish();
		const FName Tags[] = {TEXT("NativeChat.Activity"), TEXT("NativeChat.Thought"), TEXT("NativeChat.Tool")};
		const auto Button = FindPresentationWidget(Widget, Tags[Step - 1]);
		if (!Test->TestTrue(TEXT("Activity, thought and tool disclosure controls are reachable"), Button.IsValid())) return Finish();
		FSlateApplication::Get().SetKeyboardFocus(Button);
		const FModifierKeysState Modifiers;
		FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::SpaceBar, Modifiers, 0, false, 0, 0));
		FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::SpaceBar, Modifiers, 0, false, 0, 0));
		Changed = Now; ++Step; return false;
	}
private:
	bool Finish()
	{
		using namespace NeoStackNativeChat;
		ShutdownForTest(Widget);
		Window->SetContent(SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Window);
		return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedRef<SWidget> Widget;
	double Changed = FPlatformTime::Seconds();
	int32 Step = 0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatDesktopRenderTest, "NeoStack.NativeChat.DesktopPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatDesktopRenderTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	auto Widget = CreateShowcaseForTest();
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native Desktop presentation test"))).ClientSize(FVector2D(920, 780))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeShowcaseCheck(this, Window, Widget));
	return true;
}
#endif
