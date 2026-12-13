// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatToolDetail.h"
#include "NativeChat/NativeChatRows.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ImageUtils.h"
#include "ImageCore.h"

namespace
{
TSharedPtr<SWidget> DetailControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	const auto Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index) if (auto Found = DetailControl(Children->GetChildAt(Index), Tag)) return Found;
	return {};
}
class FToolDetailRenderingCheck : public IAutomationLatentCommand
{
public:
	FToolDetailRenderingCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InHost, TSharedRef<SWidget> InRow, TSharedRef<int32> InToggles)
		: Test(InTest), Host(InHost), Row(InRow), Toggles(InToggles) {}
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 20) { Test->AddError(TEXT("Recorded tool preview rendering timed out")); return Finish(); }
		if (Now - Changed < 0.35) return false;
		if (Phase == 0)
		{
			const auto Details = DetailControl(Row, TEXT("NativeChat.ToolDetail"));
			if (!Test->TestTrue(TEXT("Recorded details action exists and is enabled"), Details && Details->IsEnabled())) return Finish();
			StaticCastSharedPtr<SButton>(Details)->SimulateClick();
			Test->TestEqual(TEXT("Recorded inspection is independent of disclosure"), *Toggles, 0);
			const auto Windows = GetNativeToolDetailWindowsForTest();
			if (!Test->TestEqual(TEXT("Action opens exactly one owned native preview"), Windows.Num(), 1)) return Finish();
			Preview = Windows[0]; Phase = 1; Changed = Now; return false;
		}
		const auto Content = Preview->GetContent();
		const auto Text = DetailControl(Content, TEXT("NativeChat.ToolDetailText"));
		if (!Text) return false;
		if (Phase == 1)
		{
			Scale = FSlateApplication::Get().GetApplicationScale() * Preview->GetDPIScaleFactor();
			Preview->Resize(FVector2D(320, 480) * Scale); Phase = 2; Changed = Now; return false;
		}
		const FVector2D Target(Phase == 2 ? 320 : 680, 480);
		const FVector2D Actual = Content->GetCachedGeometry().GetLocalSize();
		if (!Actual.Equals(Target, 4) && !Adjusted)
		{
			Preview->Resize(Preview->GetSizeInScreen() + (Target - Actual) * Scale); Adjusted = true; Changed = Now; return false;
		}
		Test->TestTrue(TEXT("Recorded preview reaches the logical viewport"), Actual.Equals(Target, 4));
		const auto List = DetailControl(Content, TEXT("NativeChat.ToolDetailList"));
		Test->TestTrue(TEXT("Selectable text fits within the virtualized viewport"), List && Text->GetCachedGeometry().GetLocalSize().X <= List->GetCachedGeometry().GetLocalSize().X + 1);
		const auto Editable = StaticCastSharedPtr<SMultiLineEditableText>(Text);
		Editable->SelectAllText(); Test->TestTrue(TEXT("Recorded detail remains selectable"), Editable->AnyTextSelected());
		const FVector2D Position = Text->GetCachedGeometry().GetAbsolutePosition();
		const FPointerEvent Wheel(0, Position, Position, TSet<FKey>(), FKey(), -2, FModifierKeysState());
		Test->TestFalse(TEXT("Read-only detail forwards wheel to its list"), Text->OnMouseWheel(Text->GetCachedGeometry(), Wheel).IsEventHandled());
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Capture actual tool detail window"), FSlateApplication::Get().TakeScreenshot(Content, Pixels, Size)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (Phase == 2 ? TEXT("tool-detail-edit320.png") : TEXT("tool-detail-output680.png"));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save actual tool detail capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
		if (Phase == 2)
		{
			const auto Output = DetailControl(Content, TEXT("NativeChat.ToolDetail.Output"));
			if (!Test->TestTrue(TEXT("The exact recorded output has its own action"), Output.IsValid())) return Finish();
			StaticCastSharedPtr<SButton>(Output)->SimulateClick(); Preview->Resize(FVector2D(680, 480) * Scale);
			Phase = 3; Adjusted = false; Changed = Now; return false;
		}
		return Finish();
	}
private:
	bool Finish()
	{
		using namespace NeoStackNativeChat;
		ShutdownNativeToolDetails(); Test->TestTrue(TEXT("Shutdown releases the owned preview registry"), GetNativeToolDetailWindowsForTest().IsEmpty());
		if (Preview) Test->TestTrue(TEXT("Retained native window owns no module widget after shutdown"), Preview->GetContent() == SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Host); return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Host; TSharedRef<SWidget> Row; TSharedRef<int32> Toggles;
	TSharedPtr<SWindow> Preview;
	int32 Phase = 0; bool Adjusted = false; float Scale = 1;
	double Started = FPlatformTime::Seconds(), Changed = Started;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolDetailRenderingTest, "NeoStack.NativeChat.ToolDetails.Rendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeToolDetailRenderingTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Fixture does not close unrelated tool previews"), FSlateApplication::IsInitialized() && GetNativeToolDetailWindowsForTest().IsEmpty())) return false;
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
	FACPContentBlock Call; Call.Type = EACPContentBlockType::ToolCall; Call.ToolCallId = TEXT("recorded-edit-fixture"); Call.ToolName = TEXT("Edit"); Call.ToolCallKind = TEXT("edit");
	Call.ToolArguments = TEXT("{\"file_path\":\"C:/synthetic/RecordedOnly.cpp\",\"old_string\":\"void Update() {\\n    return PreviousValue;\\n}\",\"new_string\":\"void Update() {\\n    return CurrentValue;\\n}\"}");
	Message.ContentBlocks.Add(Call);
	FACPContentBlock Result; Result.Type = EACPContentBlockType::ToolResult; Result.ToolCallId = Call.ToolCallId; Result.ToolCallStatus = TEXT("failed"); Result.bToolSuccess = false;
	Result.ToolResultContent = TEXT("Edit was not applied: the recorded old string did not match.\nThis output is the historical tool result; the preview reads no local file.\n") + FString::ChrN(48 * 1024, TEXT('x')); Message.ContentBlocks.Add(Result);
	FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
	View.Toggle({Message.MessageId, -1, -1}); Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
	const auto Tool = Rows.FindByPredicate([](const auto& Row) { return Row->Presentation->Kind == ETranscriptRowKind::Tool; });
	if (!TestTrue(TEXT("Real projection supplies the details action"), Tool != nullptr)) return false;
	const auto Toggles = MakeShared<int32>(0);
	const auto Row = MakeActivityRow(*Tool, FOnClicked::CreateLambda([Toggles] { ++*Toggles; return FReply::Handled(); }));
	const auto Host = SNew(SWindow).Title(FText::FromString(TEXT("Recorded tool routing fixture"))).ClientSize(FVector2D(520, 100))
		[SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(8)[Row]];
	FSlateApplication::Get().AddWindow(Host);
	ADD_LATENT_AUTOMATION_COMMAND(FToolDetailRenderingCheck(this, Host, Row, Toggles));
	return true;
}
#endif
