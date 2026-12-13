// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChatStudioTestFixture.h"
#include "NativeChat/NativeChatStudio.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/DragAndDrop.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "ImageCore.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> StudioFileWidget(const TSharedRef<SWidget>& Root, FName WidgetTag)
{
	if (!Root->GetVisibility().IsVisible()) return nullptr;
	if (Root->GetTag() == WidgetTag) return Root;
	const auto Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index) if (auto Found = StudioFileWidget(Children->GetChildAt(Index), WidgetTag)) return Found;
	return nullptr;
}
void PressStudioFileButton(const TSharedRef<SWidget>& Widget)
{
	FSlateApplication::Get().SetKeyboardFocus(Widget);
	FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
	FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0));
}
class FNativeStudioFileRenderCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeStudioFileRenderCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / (TEXT("studio-render-input-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png")));
		TArray<FColor> Pixels; Pixels.SetNumUninitialized(96 * 96); uint32 Seed = 17;
		for (auto& Pixel : Pixels) { Seed = Seed * 1664525u + 1013904223u; Pixel = FColor(uint8(Seed), uint8(Seed >> 8), uint8(Seed >> 16), 255); }
		bFileCreated = Test->TestTrue(TEXT("Save valid isolated PNG larger than text-entry budget after encoding"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), 96, 96)));
		Service = MakeShared<StudioTest::FService>(); State = MakeShared<FNativeStudioState>(Service.ToSharedRef());
		Page = BuildNativeChatStudioForTest(State.ToSharedRef());
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Studio local file test"))).ClientSize(FVector2D(660,640))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); SetNativeChatStudioActive(Page.ToSharedRef(), true);
		Service->Complete(TEXT("models"), StudioTest::FileCatalog()); Service->Complete(TEXT("jobs"), TEXT("{\"jobs\":[]}"));
	}
	~FNativeStudioFileRenderCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Reported != Step) { Reported = Step; Test->AddInfo(FString::Printf(TEXT("Studio file rendering step %d"), Step)); }
		if (!bFileCreated || Now - Started > 20) { Capture(TEXT("studio-file-failure.png")); Test->AddError(FString::Printf(TEXT("Studio file ingress did not complete at step %d."), Step)); Cleanup(); return true; }
		if (Now - Changed < 0.2) return false;
		if (Step == 0)
		{
			const auto Combo = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.Model")); if (!Combo) return false;
			StaticCastSharedPtr<SComboBox<TSharedPtr<FNativeStudioModel>>>(Combo)->SetSelectedItem(State->GetModels()[0]); Next(Now); return false;
		}
		if (Step == 1)
		{
			const auto Drop = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.FileDrop.image_url"));
			const auto Generate = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.Generate")); if (!Drop || !Generate) return false;
			const auto Files = FExternalDragOperation::NewFiles({Path}); const FDragDropEvent Event(FPointerEvent(), Files);
			Drop->OnDragEnter(Drop->GetCachedGeometry(), Event);
			Test->TestTrue(TEXT("Actual file drop reaches local preparation"), Drop->OnDrop(Drop->GetCachedGeometry(), Event).IsEventHandled());
			Test->TestTrue(TEXT("Actual drop keeps file preparation pending before the next game-thread ticker"), State->IsReadingLocalFile());
			// IsEnabled reads Slate's cached attribute, not the bound getter. Run
			// the normal attribute pass without allowing the worker's GT poll yet.
			Generate->MarkPrepassAsDirty(); Generate->SlatePrepass();
			Test->TestTrue(TEXT("Generate is disabled until reading finishes"), State->IsReadingLocalFile() && !Generate->IsEnabled());
			Next(Now); return false;
		}
		if (Step == 2)
		{
			const auto File = State->LocalFile(TEXT("image_url")); if (!File) return false;
			const auto Url = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.Field.image_url"));
			const auto Summary = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.FileSummary.image_url")); if (!Url || !Summary) return false;
			Test->TestTrue(TEXT("File contents stay out of editable text"), StaticCastSharedPtr<SEditableTextBox>(Url)->GetText().IsEmpty());
			const FString Metadata = StaticCastSharedPtr<STextBlock>(Summary)->GetText().ToString();
			Test->TestTrue(TEXT("Visible summary identifies filename format and size"), Metadata.Contains(FPaths::GetCleanFilename(Path)) && Metadata.Contains(TEXT("image/png")) && Metadata.Contains(TEXT("MiB")));
			Capture(TEXT("studio-file-660.png")); Scale = FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor();
			Window->Resize(FVector2D(320,640) * Scale); Next(Now); return false;
		}
		if (Step == 3)
		{
			const FVector2D Actual = Page->GetCachedGeometry().GetLocalSize();
			if (!Actual.Equals(FVector2D(320,640),4) && !bAdjusted)
			{ Window->Resize(FVector2D(Window->GetSizeInScreen()) + (FVector2D(320,640) - Actual) * Scale); bAdjusted = true; Changed = Now; return false; }
			Test->TestTrue(TEXT("File form fits narrow Studio panel"), Actual.Equals(FVector2D(320,640),4));
			Capture(TEXT("studio-file-320.png"));
			const auto Generate = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.Generate")); if (!Generate) return false;
			PressStudioFileButton(Generate.ToSharedRef()); Next(Now); return false;
		}
		if (Step == 4)
		{
			if (!Service->PreparedCount) return false;
			Test->TestEqual(TEXT("Actual Generate dispatches one prepared request"), Service->PreparedCount, 1);
			Test->TestEqual(TEXT("Large file avoids old small-object submission path"), Service->SubmitCount, 0);
			const auto Utf8 = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Service->PreparedBytes.GetData()), Service->PreparedBytes.Num());
			TSharedPtr<FJsonObject> Json;
			if (Test->TestTrue(TEXT("Captured real prepared bytes are valid JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Utf8.Length(),Utf8.Get())),Json)))
			{
				const FString Uri = Json->GetObjectField(TEXT("input"))->GetStringField(TEXT("image_url"));
				Test->TestTrue(TEXT("Local image exceeding old16Ki text cap reaches the correct data URI field"), Uri.StartsWith(TEXT("data:image/png;base64,")) && Uri.Len() > 16384 && Service->PreparedBytes.Num() <= NativeStudioMaxPostBytes);
			}
			Service->Complete(TEXT("submit-prepared"), FString(), false, TEXT("Synthetic upload quota failure.")); Next(Now); return false;
		}
		if (Step == 5)
		{
			const auto SelectedFile = State->LocalFile(TEXT("image_url"));
			Test->TestTrue(TEXT("Failed upload preserves selected file"), State->LocalFile(TEXT("image_url")).IsValid());
			Test->TestTrue(TEXT("Failed upload preserves exact recovery error"), State->GetError().ToString().Contains(TEXT("Synthetic upload quota failure.")));
			const auto Remove = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.RemoveFile.image_url"));
			const auto Drop = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.FileDrop.image_url")); if (!Remove || !Drop) return false;
			PressStudioFileButton(Remove.ToSharedRef());
			Test->TestFalse(TEXT("Actual Remove action releases attachment"), State->LocalFile(TEXT("image_url")).IsValid());
			const auto Files = FExternalDragOperation::NewFiles({Path}); const FDragDropEvent Event(FPointerEvent(),Files);
			Drop->OnDragEnter(Drop->GetCachedGeometry(),Event); State->SetValue(TEXT("image_url"),TEXT("https://example.test/current.png"));
			Drop->OnDrop(Drop->GetCachedGeometry(),Event);
			Test->TestFalse(TEXT("Old drag generation cannot overwrite typed URL"), State->IsReadingLocalFile() || State->LocalFile(TEXT("image_url")).IsValid());
			Test->TestEqual(TEXT("Stale drag retains current URL"), State->Value(State->SelectedModel()->Fields[0]), FString(TEXT("https://example.test/current.png")));
			CheckRetainedControls(SelectedFile);
			Cleanup(); return true;
		}
		return false;
	}
private:
	void CheckRetainedControls(const TSharedPtr<const FNativeStudioLocalFile, ESPMode::ThreadSafe>& File)
	{
		const auto OldForm = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.FileDrop.image_url"));
		const auto OldUrl = StaticCastSharedPtr<SEditableTextBox>(StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.Field.image_url")));
		const auto OldRemove = StaticCastSharedPtr<SButton>(StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.RemoveFile.image_url")));
		const auto Combo = StaticCastSharedPtr<SComboBox<TSharedPtr<FNativeStudioModel>>>(StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.Model")));
		if (!Test->TestTrue(TEXT("Retain actual file form, controls and model picker"), OldForm && OldUrl && OldRemove && Combo && File)) return;
		Combo->SetSelectedItem(State->GetModels()[1]); Combo->SetSelectedItem(State->GetModels()[0]);
		Test->TestTrue(TEXT("Attach file in rebuilt model form"), State->SetLocalFile(State->CaptureFileTarget(TEXT("image_url")), File));
		// Detached retained forms no longer receive the live tree's prepass.
		// Evaluate their actual bound state before inspecting the cached value.
		OldForm->MarkPrepassAsDirty(); OldForm->SlatePrepass();
		Test->TestFalse(TEXT("Old URL control stays disabled after model A to B to A"), OldUrl->IsEnabled());
		const uint64 ModelDraft = State->GetDraftRevision();
		OldUrl->SetText(FText::FromString(TEXT("https://example.test/stale-model.png"))); OldRemove->SimulateClick();
		Test->TestEqual(TEXT("Retained model controls cannot change draft revision"), State->GetDraftRevision(), ModelDraft);
		Test->TestTrue(TEXT("Retained model controls cannot replace or remove current file"), State->LocalFile(TEXT("image_url")) == File && State->Value(State->SelectedModel()->Fields[0]).IsEmpty());
		const auto AccountUrl = StaticCastSharedPtr<SEditableTextBox>(StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.Field.image_url")));
		const auto AccountRemove = StaticCastSharedPtr<SButton>(StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.RemoveFile.image_url")));
		const auto AccountForm = StudioFileWidget(Page.ToSharedRef(), TEXT("NativeStudio.FileDrop.image_url"));
		if (!Test->TestTrue(TEXT("Retain current account form and controls"), AccountForm && AccountUrl && AccountRemove)) return;
		State->SetAccountScope(TEXT("synthetic-second-account"));
		Service->Complete(TEXT("models"), StudioTest::FileCatalog()); Service->Complete(TEXT("jobs"), TEXT("{\"jobs\":[]}"));
		Test->TestTrue(TEXT("Attach file for same model in new account"), State->SetLocalFile(State->CaptureFileTarget(TEXT("image_url")), File));
		AccountForm->MarkPrepassAsDirty(); AccountForm->SlatePrepass();
		const uint64 AccountDraft = State->GetDraftRevision();
		AccountUrl->SetText(FText::FromString(TEXT("https://example.test/stale-account.png"))); AccountRemove->SimulateClick();
		Test->TestFalse(TEXT("Old account URL control stays disabled"), AccountUrl->IsEnabled());
		Test->TestEqual(TEXT("Retained account controls cannot change draft revision"), State->GetDraftRevision(), AccountDraft);
		Test->TestTrue(TEXT("Retained account controls cannot alter the new account file"), State->LocalFile(TEXT("image_url")) == File && State->Value(State->SelectedModel()->Fields[0]).IsEmpty());
		// Exercise the same guards after actual page shutdown while controls survive.
		ShutdownNativeChatStudio(Page.ToSharedRef()); AccountUrl->SetText(FText::FromString(TEXT("https://example.test/stopped.png"))); AccountRemove->SimulateClick();
		Test->TestFalse(TEXT("Shutdown controls cannot restore a local attachment"), State->LocalFile(TEXT("image_url")).IsValid());
		Test->TestEqual(TEXT("Selection, account changes and retained controls submit no new jobs"), Service->PreparedCount + Service->SubmitCount, 1);
	}
	void Next(double Now) { ++Step; Changed = Now; }
	void Capture(const TCHAR* Name)
	{
		if (!Page) return; TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Capture native Studio file controls"), FSlateApplication::Get().TakeScreenshot(Page.ToSharedRef(),Pixels,Size)) || Pixels.IsEmpty()) return;
		const FString Out = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name; IFileManager::Get().MakeDirectory(*FPaths::GetPath(Out),true);
		Test->TestTrue(TEXT("Save file ingress capture"), FImageUtils::SaveImageByExtension(*Out,FImageView(Pixels.GetData(),Size.X,Size.Y)));
	}
	void Cleanup()
	{
		if (bClosed) return; bClosed = true;
		if (Page) ShutdownNativeChatStudio(Page.ToSharedRef());
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Window.Reset(); }
		Page.Reset(); State.Reset(); Service.Reset();
		if (bFileCreated) IFileManager::Get().Delete(*Path,false,true);
		if (const auto Focus = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	FString Path;
	TSharedPtr<StudioTest::FService> Service; TSharedPtr<FNativeStudioState> State;
	TSharedPtr<SWidget> Page; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> PreviousFocus;
	double Started = FPlatformTime::Seconds(), Changed = Started;
	float Scale = 1; int32 Step = 0, Reported = INDEX_NONE; bool bClosed = false, bFileCreated = false, bAdjusted = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStudioFileRenderingTest, "NeoStack.NativeChat.Studio.FileIngressRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeStudioFileRenderingTest::RunTest(const FString&)
{
	if (!RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Slate initialized"),FSlateApplication::IsInitialized()) || !TestTrue(TEXT("Native worker service running"),GetBackgroundJobs().IsRunning())) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FNativeStudioFileRenderCheck(this)); return true;
}
}
#endif
