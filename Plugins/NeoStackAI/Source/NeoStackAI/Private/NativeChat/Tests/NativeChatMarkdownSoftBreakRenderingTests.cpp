// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMarkdown.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "ImageCore.h"

namespace MarkdownSoftBreakRenderingTestsPrivate
{
const FString Source = TEXT("[01] The first line has a soft break.\n[02] The second line continues the paragraph.\n[03] The last line keeps its bracket label.");
const FString Joined = TEXT("[01] The first line has a soft break. [02] The second line continues the paragraph. [03] The last line keeps its bracket label.");
const FString HardSource = TEXT("First line has two spaces.  \nSecond line has a backslash.\\\nThird line remains separate.");
const FString HardJoined = TEXT("First line has two spaces.\nSecond line has a backslash.\nThird line remains separate.");

TSharedRef<SMultiLineEditableText> MakeText(const FString& Text, bool Markdown)
{
	using namespace NeoStackNativeChat;
	TSharedPtr<ITextLayoutMarshaller> Marshaller;
	if (Markdown) Marshaller = MakeShared<FNativeMarkdownMarshaller>(false);
	return SNew(SMultiLineEditableText).Text(FText::FromString(Text))
		.Font(FNativeChatStyle::ReadingFont(10)).Marshaller(Marshaller).IsReadOnly(true).AllowContextMenu(false)
		.AutoWrapText(false).WrapTextAt(280).LineHeightPercentage(1.45f).ApplyLineHeightToBottomLine(false);
}

class FMarkdownSoftBreakRenderCheck final : public IAutomationLatentCommand
{
public:
	FMarkdownSoftBreakRenderCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InContent,
		TSharedRef<SMultiLineEditableText> InSoft, TSharedRef<SMultiLineEditableText> InReference,
		TSharedRef<SMultiLineEditableText> InHard, TSharedRef<SMultiLineEditableText> InHardReference)
		: Test(InTest), Window(InWindow), Content(InContent), Soft(InSoft), Reference(InReference), Hard(InHard), HardReference(InHardReference) {}
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 15) { Test->AddError(TEXT("Markdown wrapping fixture exceeded its bounded deadline")); return Finish(); }
		if (Now - Changed < 0.4) return false;
		const auto SoftSize = Soft->GetCachedGeometry().GetLocalSize();
		const auto ReferenceSize = Reference->GetCachedGeometry().GetLocalSize();
		const auto HardSize = Hard->GetCachedGeometry().GetLocalSize();
		const auto HardReferenceSize = HardReference->GetCachedGeometry().GetLocalSize();
		if (SoftSize.Y <= 0 || ReferenceSize.Y <= 0 || HardSize.Y <= 0 || HardReferenceSize.Y <= 0) return false;
		Test->TestTrue(TEXT("Soft-newline prose has the same rendered height as independent one-line source"), FMath::Abs(SoftSize.Y - ReferenceSize.Y) <= 1.0f);
		Test->TestTrue(TEXT("Explicit Markdown hard breaks have the same height as literal newlines"), FMath::Abs(HardSize.Y - HardReferenceSize.Y) <= 1.0f);
		for (const auto& Text : {Soft, Reference, Hard, HardReference})
			Test->TestTrue(TEXT("Every rendered text control fits the current viewport width"), Text->GetCachedGeometry().GetLocalSize().X <= Width + 1.0f);
		Test->TestEqual(TEXT("Soft control preserves its exact raw source after layout and resize"), Soft->GetText().ToString(), Step == 2 ? Source + TEXT("\n[04] Appended prose stays in this paragraph.") : Source);
		Test->TestEqual(TEXT("Hard control preserves its raw spaces and backslash"), Hard->GetText().ToString(), HardSource);
		if (Step == 0) NarrowHeight = SoftSize.Y;
		if (Step == 1)
		{
			Test->TestTrue(TEXT("Wider prose uses fewer rendered lines"), SoftSize.Y < NarrowHeight);
			Test->TestTrue(TEXT("Hard line breaks stay visible at wide width"), HardSize.Y > SoftSize.Y);
		}
		const TCHAR* Names[] = {TEXT("soft-break-320.png"), TEXT("soft-break-960.png"), TEXT("soft-break-appended-320.png")};
		TArray<FColor> Pixels; FIntVector Size;
		const bool Captured = FSlateApplication::Get().TakeScreenshot(Content, Pixels, Size);
		Test->TestTrue(TEXT("A real renderer captured the Markdown comparison"), Captured && !Pixels.IsEmpty());
		if (Captured && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Names[Step];
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save wrapping comparison capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
		if (Step == 2) return Finish();
		Width = Step == 0 ? 920.0f : 280.0f;
		Window->Resize(FVector2D(Width + 40.0f, 720));
		for (const auto& Text : {Soft, Reference, Hard, HardReference}) Text->SetWrapTextAt(Width);
		if (Step == 1)
		{
			Soft->SetText(FText::FromString(Source + TEXT("\n[04] Appended prose stays in this paragraph.")));
			Reference->SetText(FText::FromString(Joined + TEXT(" [04] Appended prose stays in this paragraph.")));
		}
		++Step; Changed = Now; return false;
	}
private:
	bool Finish()
	{
		Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window); return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedRef<SWidget> Content;
	TSharedRef<SMultiLineEditableText> Soft, Reference, Hard, HardReference;
	float Width = 280, NarrowHeight = 0;
	double Started = FPlatformTime::Seconds(), Changed = Started;
	int32 Step = 0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMarkdownSoftBreakRenderingTest,
	"NeoStack.NativeChat.Presentation.MarkdownSoftBreakRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeMarkdownSoftBreakRenderingTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace MarkdownSoftBreakRenderingTestsPrivate;
	if (!RequireNativeChatRendering(*this)) return false;
	const auto Soft = MakeText(Source, true), Reference = MakeText(Joined, false);
	const auto Hard = MakeText(HardSource, true), HardReference = MakeText(HardJoined, false);
	const auto Rows = SNew(SVerticalBox);
	auto Add = [&Rows](const TCHAR* Label, TSharedRef<SWidget> Widget)
	{
		Rows->AddSlot().AutoHeight().Padding(0, 8, 0, 4)[SNew(STextBlock).Text(FText::FromString(Label))];
		Rows->AddSlot().AutoHeight()[Widget];
	};
	Add(TEXT("Markdown soft breaks"), Soft); Add(TEXT("Equivalent single-line source"), Reference);
	Add(TEXT("Explicit Markdown hard breaks"), Hard); Add(TEXT("Equivalent literal line breaks"), HardReference);
	const auto Content = SNew(SBorder).Padding(20).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))[Rows];
	const auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native Markdown paragraph wrapping"))).ClientSize(FVector2D(320, 720))[Content];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FMarkdownSoftBreakRenderCheck(this, Window, Content, Soft, Reference, Hard, HardReference));
	return true;
}
#endif
