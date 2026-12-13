// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatMarkdown.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SBox.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatMarkdownLiteralTest, "NeoStack.NativeChat.Presentation.MarkdownLiteralAndContinuation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatMarkdownLiteralTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const auto Owner = SNew(SBox);
	auto Check = [&](const TCHAR* Name, const FString& Source, const FString& Expected)
	{
		auto Layout = FSlateTextLayout::Create(&Owner.Get(), FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"));
		FNativeMarkdownMarshaller Marshaller(false);
		Marshaller.SetText(Source, *Layout);
		FString Display, Original; Layout->GetAsText(Display); Marshaller.GetText(Original, *Layout);
		TestEqual(Name, Display.Replace(TEXT("\r\n"), TEXT("\n")), Expected);
		TestEqual(TEXT("Copy/update source remains byte-for-byte Markdown"), Original, Source);
	};
	Check(TEXT("Backslashes before path letters and whitespace are literal"), TEXT("C:\\Users\\Alice\\Project and a\\ b"), TEXT("C:\\Users\\Alice\\Project and a\\ b"));
	Check(TEXT("Only Markdown punctuation is escaped"), TEXT("\\*literal\\* and \\[name\\] and \\`tick\\`"), TEXT("*literal* and [name] and `tick`"));
	Check(TEXT("Long code delimiters preserve embedded ticks and literal paths"), TEXT("Use `` `name` C:\\Users\\Alice `` now"), TEXT("Use `name` C:\\Users\\Alice now"));
	Check(TEXT("Unclosed code delimiter stays readable during streaming"), TEXT("Before ``partial ` code"), TEXT("Before ``partial ` code"));
	Check(TEXT("Underscores in identifiers are not emphasis"), TEXT("file_name_test and __bold__ and _italic_"), TEXT("file_name_test and bold and italic"));
	Check(TEXT("List continuations retain indentation and checklist state"), TEXT("- Parent\n  + child\n    continuation\n  - [x] complete\n  - [ ] pending"), TEXT("•  Parent\n  •  child\n    continuation\n  ☑  complete\n  ☐  pending"));
	Check(TEXT("A link with nested parentheses consumes its entire destination"), TEXT("[**reference**](https://example.com/a_(b)) after"), TEXT("reference after"));
	Check(TEXT("Unsafe and local destinations remain visible without an action"), TEXT("[local](file:///C:/Project/a.cpp) [bad](javascript:alert(1))"), TEXT("[local](file:///C:/Project/a.cpp) [bad](javascript:alert(1))"));
	Check(TEXT("Unclosed streamed links are not partially consumed"), TEXT("Read [reference](https://example.com/a_(b)"), TEXT("Read [reference](https://example.com/a_(b)"));
	Check(TEXT("Unsupported link titles retain their literal spelling"), TEXT("[reference](https://example.com \"title\")"), TEXT("[reference](https://example.com \"title\")"));

	auto Layout = FSlateTextLayout::Create(&Owner.Get(), FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"));
	FNativeMarkdownMarshaller Marshaller(false);
	Marshaller.SetText(TEXT("[docs](https://example.com/a_(b))"), *Layout);
	const auto& Lines = Layout->GetLineModels();
	TestEqual(TEXT("One real hyperlink run is generated"), Lines[0].Runs.Num(), 1);
	const FString* Href = Lines[0].Runs[0].GetRun()->GetRunInfo().MetaData.Find(TEXT("href"));
	TestTrue(TEXT("The click destination includes the balanced parentheses"), Href && *Href == TEXT("https://example.com/a_(b)"));
	auto ChecklistLayout = FSlateTextLayout::Create(&Owner.Get(), FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"));
	Marshaller.SetText(TEXT("- [ ] pending\n- [x] done"), *ChecklistLayout);
	int32 Markers = 0;
	for (const auto& Line : ChecklistLayout->GetLineModels()) for (const auto& Run : Line.Runs)
	{
		const auto& Info = Run.GetRun()->GetRunInfo();
		if (Info.Name != TEXT("checklist")) continue;
		TestEqual(TEXT("Read-only checkbox artwork retains recorded state"), Info.MetaData.FindRef(TEXT("checked")), Markers == 0 ? FString(TEXT("false")) : FString(TEXT("true")));
		TestEqual(TEXT("Paragraph shaping sees a supported widget placeholder"), (*Line.Text)[Run.GetRun()->GetTextRange().BeginIndex], TCHAR(0x00a0));
		const auto Clone = Run.GetRun()->Clone(); FString Copy, Selected;
		Clone->AppendTextTo(Copy); Clone->AppendTextTo(Selected, Clone->GetTextRange());
		TestEqual(TEXT("Cloned checkbox copies its recorded state instead of the placeholder"), Copy, Markers == 0 ? FString(TEXT("☐")) : FString(TEXT("☑")));
		TestEqual(TEXT("Partial selection preserves checkbox copy state"), Selected, Copy);
		++Markers;
	}
	TestEqual(TEXT("Both checklist states use glyph-independent Slate runs"), Markers, 2);
	return true;
}
#endif
