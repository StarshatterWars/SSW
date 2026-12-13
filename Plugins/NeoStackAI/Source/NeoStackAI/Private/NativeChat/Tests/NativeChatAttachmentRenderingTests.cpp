// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "ACPAttachmentManager.h"
#include "ACPClipboardImageReader.h"
#include "ACPSessionManager.h"
#include "Attachments/AttachmentPreparationWorker.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatComposerInteractions.h"
#include "NativeChat/NativeChatAttachmentIngress.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Input/DragAndDrop.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "UObject/StrongObjectPtr.h"
#include "Curves/CurveFloat.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"

class FNativeAttachmentRenderingFixture
{
public:
	FACPSessionManager Manager;
	FString Id = TEXT("native-attachment-render-") + FGuid::NewGuid().ToString();
	FACPChatMessage Earlier, Tail;
	FNativeAttachmentRenderingFixture()
	{
		Earlier.Role = EACPMessageRole::Assistant;
		FACPContentBlock Text; Text.Text = TEXT("Earlier answer remains readable during attachment preparation.");
		Earlier.ContentBlocks.Add(Text);
		Tail.Role = EACPMessageRole::Assistant;
		Text.Text = FString::ChrN(3000, TEXT('x')); Tail.ContentBlocks.Add(Text);
		FACPActiveSession Session; Session.Metadata.SessionId = Id; Session.bIsConnected = true;
		Session.Messages = {Earlier, Tail}; Manager.ActiveSessions.Add(Id, MoveTemp(Session));
		Manager.InitializeSnapshotSession(Id); Manager.QueueMessageChange(Id, 0); Manager.QueueMessageChange(Id, 1); Manager.FlushMessageChanges();
	}
	void ForgetSession() { Manager.ActiveSessions.Remove(Id); }
};
namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindAttachmentWidget(const TSharedRef<SWidget>& Widget, const FString& Type, FName Tag = NAME_None)
{
	if ((!Type.IsEmpty() && Widget->GetTypeAsString() == Type) || (!Tag.IsNone() && Widget->GetTag() == Tag)) return Widget;
	auto* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindAttachmentWidget(Children->GetChildAt(Index), Type, Tag)) return Found;
	return nullptr;
}
FACPClipboardImageCapture ClipboardPixel()
{
	FACPClipboardImageCapture Capture; Capture.bImagePresent = true; Capture.Format = EACPClipboardImageFormat::Dib;
	Capture.Bytes.SetNumZeroed(44);
	// BITMAPINFOHEADER, one opaque24-bit pixel with a padded four-byte row.
	Capture.Bytes[0] = 40; Capture.Bytes[4] = 1; Capture.Bytes[8] = 1;
	Capture.Bytes[12] = 1; Capture.Bytes[14] = 24;
	Capture.Bytes[40] = 30; Capture.Bytes[41] = 20; Capture.Bytes[42] = 10;
	return Capture;
}
FKeyEvent PasteKey(bool Repeat = false, bool Shift = false)
{
	return FKeyEvent(EKeys::V, FModifierKeysState(Shift, false, true, false, false, false, false, false, false), 0, Repeat, 0, 0);
}
struct FAttachmentRenderGate
{
	TAtomic<bool> Entered{false}, Release{false};
};
class FAttachmentRenderingCheck final : public IAutomationLatentCommand
{
public:
	FAttachmentRenderingCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Fixture = MakeShared<FNativeAttachmentRenderingFixture, ESPMode::ThreadSafe>();
		const TSharedRef<FACPSessionManager, ESPMode::ThreadSafe> Manager(Fixture.ToSharedRef(), &Fixture->Manager);
		Page = CreateLiveSnapshotForTest(Manager, Fixture->Id);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Attachment responsiveness test")))
			.ClientSize(FVector2D(920, 700))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FAttachmentRenderingCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 20) { Test->AddError(TEXT("Attachment rendering timed out")); Cleanup(); return true; }
		if (Now - Changed < 0.2) return false;
		auto& Attachments = FACPAttachmentManager::Get();
		if (Step == 0)
		{
			if (LiveSnapshotTextForTest(Page.ToSharedRef(), Fixture->Earlier.MessageId).IsEmpty()) return false;
			ScrollToStartForTest(Page.ToSharedRef()); ++Step; Changed = Now; return false;
		}
		if (Step == 1)
		{
			auto Text = FindAttachmentWidget(Page.ToSharedRef(), TEXT("SNativeMessageText"));
			auto Input = FindAttachmentWidget(Page.ToSharedRef(), TEXT("SNativeComposerText"));
			Send = FindAttachmentWidget(Page.ToSharedRef(), FString(), TEXT("NativeChat.Send"));
			if (!Text || !Input || !Send) return false;
			Earlier = StaticCastSharedPtr<SMultiLineEditableText>(Text); Composer = StaticCastSharedPtr<SMultiLineEditableText>(Input);
			Composer->SetText(FText::FromString(TEXT("Attachment draft")));
			// SetText notifies synchronously, but SWidget::IsEnabled reads a
			// cached Slate attribute refreshed by the next frame's prepass.
			++Step; Changed = Now; return false;
		}
		if (Step == 2)
		{
			Test->TestTrue(TEXT("Connected isolated chat can send its draft"), Send->IsEnabled());
			FSlateApplication::Get().SetKeyboardFocus(Earlier); Earlier->SelectAllText();
			SelectedText = Earlier->GetSelectedText().ToString(); Offset = ScrollOffsetForTest(Page.ToSharedRef());
			Position = Earlier->GetCachedGeometry().GetAbsolutePosition();
			Gate = MakeShared<FAttachmentRenderGate, ESPMode::ThreadSafe>();
			Test->TestTrue(TEXT("Real manager admits gated background preparation"), Attachments.QueuePreparationForTest(Fixture->Id, 32, [Gate = Gate]()
			{
				return [Gate](const FAttachmentPreparationCancellation& Cancellation)
				{
					Gate->Entered.Store(true);
					const double Deadline = FPlatformTime::Seconds() + 10;
					while (!Gate->Release.Load() && !Cancellation.IsCancelled() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::SleepNoStats(0.002f);
					FAttachmentPreparationResult Result;
					if (!Cancellation.IsCancelled())
					{
						Result.Attachment = MakeShared<FACPContextAttachment>(); Result.Attachment->Type = EACPAttachmentType::FileAsset;
						Result.Attachment->FileAttachment.DisplayName = TEXT("Prepared fixture.txt");
					}
					return Result;
				};
			}));
			++Step; Changed = Now; return false;
		}
		if (Step == 3)
		{
			if (!Gate->Entered.Load()) return false;
			Test->TestTrue(TEXT("Preparation is still pending"), Attachments.HasPendingAttachments(Fixture->Id));
			Test->TestFalse(TEXT("Send cannot omit pending attachments"), Send->IsEnabled());
			Test->TestTrue(TEXT("Composer stays editable"), Composer->IsEnabled() && !Composer->IsTextReadOnly());
			Test->TestTrue(TEXT("Earlier selected answer retains focus"), Earlier->HasKeyboardFocus() && Earlier->AnyTextSelected());
			Test->TestEqual(TEXT("Selected text is exact"), Earlier->GetSelectedText().ToString(), SelectedText);
			Test->TestTrue(TEXT("Preparing indicator preserves reading position"), Earlier->GetCachedGeometry().GetAbsolutePosition().Equals(Position, 0.5));
			Test->TestTrue(TEXT("Preparation does not scroll the transcript"), FMath::IsNearlyEqual(Offset, ScrollOffsetForTest(Page.ToSharedRef()), 0.5));
			NativeComposerKeyForTest(Page.ToSharedRef(), FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0));
			Test->TestEqual(TEXT("Enter during preparation keeps the draft"), Composer->GetText().ToString(), FString(TEXT("Attachment draft")));
			FSlateApplication::Get().SetKeyboardFocus(Composer); Composer->GoTo(ETextLocation::EndOfDocument);
			FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(TEXT('!'), FModifierKeysState(), 0, false));
			Test->TestEqual(TEXT("Actual character routing works during preparation"), Composer->GetText().ToString(), FString(TEXT("Attachment draft!")));
			Gate->Release.Store(true); ++Step; Changed = Now; return false;
		}
		if (Step == 4)
		{
			if (Attachments.HasPendingAttachments(Fixture->Id)) return false;
			Test->TestEqual(TEXT("Completion publishes one attachment"), Attachments.GetAttachmentCount(Fixture->Id), 1);
			Test->TestTrue(TEXT("Completion restores send readiness"), Send->IsEnabled());
			Test->TestEqual(TEXT("Completion preserves draft"), Composer->GetText().ToString(), FString(TEXT("Attachment draft!")));
			Attachments.ClearAllAttachments(Fixture->Id);
			SetNativeClipboardCaptureForTest(Page.ToSharedRef(), [this] { ++Captures; return FACPClipboardImageCapture(); });
			Test->TestFalse(TEXT("Text-only clipboard yields to Slate paste"), NativeComposerKeyForTest(Page.ToSharedRef(), PasteKey()).IsEventHandled());
			Test->TestFalse(TEXT("Modified paste remains owned by Slate"), NativeComposerKeyForTest(Page.ToSharedRef(), PasteKey(false, true)).IsEventHandled());
			Test->TestTrue(TEXT("Begin native IME composition"), SetComposerCompositionForTest(Page.ToSharedRef(), true));
			Test->TestFalse(TEXT("Image paste yields during IME"), NativeComposerKeyForTest(Page.ToSharedRef(), PasteKey()).IsEventHandled());
			SetComposerCompositionForTest(Page.ToSharedRef(), false);
			Test->TestEqual(TEXT("Modified/IME keys never acquire clipboard"), Captures, 1);
			SetNativeClipboardCaptureForTest(Page.ToSharedRef(), [this] { ++Captures; return ClipboardPixel(); });
			FSlateApplication::Get().ProcessKeyDownEvent(PasteKey());
			FSlateApplication::Get().ProcessKeyDownEvent(PasteKey(true));
			FSlateApplication::Get().ProcessKeyUpEvent(PasteKey());
			Test->TestEqual(TEXT("Held image paste captures once"), Captures, 2);
			Test->TestEqual(TEXT("Image paste does not replace selected draft"), Composer->GetText().ToString(), FString(TEXT("Attachment draft!")));
			++Step; Changed = Now; return false;
		}
		if (Attachments.HasPendingAttachments(Fixture->Id)) return false;
		Test->TestEqual(TEXT("Native paste prepares one actual image"), Attachments.GetAttachmentCount(Fixture->Id), 1);
		if (Attachments.GetAttachmentCount(Fixture->Id) == 1)
		{
			const auto& Attachment = Attachments.GetAttachments(Fixture->Id)[0];
			Test->TestEqual(TEXT("Clipboard is an image attachment"), Attachment.Type, EACPAttachmentType::ImageAsset);
			Test->TestTrue(TEXT("Clipboard pixels encoded on worker"), !Attachment.ImageAttachment.ImageBase64.IsEmpty());
		}
		Attachments.ClearAllAttachments(Fixture->Id);
		const FString Other = Fixture->Id + TEXT("-other");
		SetNativeClipboardCaptureForTest(Page.ToSharedRef(), [this, Other]
		{
			ConfigureNativeCompletionsForTest(Page.ToSharedRef(), Other, {}); return ClipboardPixel();
		});
		NativeComposerKeyForTest(Page.ToSharedRef(), PasteKey());
		Test->TestFalse(TEXT("Capture cannot attach to a changed chat"), Attachments.HasPendingAttachments(Other));
		Test->TestEqual(TEXT("Changed chat gets no attachment"), Attachments.GetAttachmentCount(Other), 0);
		Test->TestFalse(TEXT("Capture cannot revive old chat preparation"), Attachments.HasPendingAttachments(Fixture->Id));
		Test->TestEqual(TEXT("Session change preserves draft"), Composer->GetText().ToString(), FString(TEXT("Attachment draft!")));
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		if (Gate) Gate->Release.Store(true);
		if (!Window) return;
		FACPAttachmentManager::Get().ClearAllAttachments(Fixture->Id);
		SetNativeClipboardCaptureForTest(Page.ToSharedRef(), {}); ShutdownForTest(Page.ToSharedRef());
		FSlateApplication::Get().ClearKeyboardFocus(); Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow();
		Window.Reset(); Page.Reset(); Earlier.Reset(); Composer.Reset(); Send.Reset();
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FNativeAttachmentRenderingFixture, ESPMode::ThreadSafe> Fixture;
	TSharedPtr<FAttachmentRenderGate, ESPMode::ThreadSafe> Gate;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Page, Send;
	TSharedPtr<SMultiLineEditableText> Earlier, Composer;
	TWeakPtr<SWidget> PreviousFocus;
	FString SelectedText;
	FVector2D Position;
	double Offset = 0, Started = FPlatformTime::Seconds(), Changed = Started;
	int32 Step = 0, Captures = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAttachmentRenderingTest, "NeoStack.NativeChat.Attachments.PreparationRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAttachmentRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FAttachmentRenderingCheck(this)); return true;
}

class FNativeFileDropRenderingCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeFileDropRenderingCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Fixture = MakeShared<FNativeAttachmentRenderingFixture, ESPMode::ThreadSafe>();
		const TSharedRef<FACPSessionManager, ESPMode::ThreadSafe> Manager(Fixture.ToSharedRef(), &Fixture->Manager);
		Page = CreateLiveSnapshotForTest(Manager, Fixture->Id);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native file drop test")))
			.ClientSize(FVector2D(760, 620))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
		Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (Fixture->Id + TEXT(".txt")));
		bFileReady = FFileHelper::SaveStringToFile(TEXT("Native file-drop fixture content."), *Path);
		Test->TestTrue(TEXT("Owned file-drop fixture is written"), bFileReady);
	}
	~FNativeFileDropRenderingCheck() { Cleanup(); }
	bool Update() override
	{
		if (!bFileReady || FPlatformTime::Seconds() - Started > 15)
		{
			Test->AddError(TEXT("Native file drop fixture could not complete.")); Cleanup(); return true;
		}
		if (FPlatformTime::Seconds() - Changed < 0.2) return false;
		auto& Attachments = FACPAttachmentManager::Get();
		if (Step == 0)
		{
			if (LiveSnapshotTextForTest(Page.ToSharedRef(), Fixture->Earlier.MessageId).IsEmpty()) return false;
			const auto DropWidget = FindAttachmentWidget(Page.ToSharedRef(), FString(), TEXT("NativeChat.FileDrop"));
			const auto Input = FindAttachmentWidget(Page.ToSharedRef(), TEXT("SNativeComposerText"));
			if (!Test->TestTrue(TEXT("Actual preview contains file-drop target and composer"), DropWidget && Input)) { Cleanup(); return true; }
			Drop = StaticCastSharedPtr<SNativeAttachmentDropTarget>(DropWidget);
			Composer = StaticCastSharedPtr<SMultiLineEditableText>(Input);
			Composer->SetText(FText::FromString(TEXT("Keep the file-drop draft")));
			FSlateApplication::Get().SetKeyboardFocus(Composer);
			GlobalSession = FACPSessionManager::Get().GetCurrentSessionId();
			GlobalAttachments = Attachments.GetAttachmentCount(GlobalSession);
			Test->TestNotEqual(TEXT("Selected fixture differs from global current chat"), Fixture->Id, GlobalSession);
			const FDragDropEvent Text(FPointerEvent(), FExternalDragOperation::NewText(TEXT("ordinary text")));
			Drop->OnDragEnter(Drop->GetCachedGeometry(), Text);
			Test->TestFalse(TEXT("Actual preview yields external text drops"), Drop->OnDrop(Drop->GetCachedGeometry(), Text).IsEventHandled());
			Files = FExternalDragOperation::NewFiles({Path});
			const FDragDropEvent Event(FPointerEvent(), Files.ToSharedRef());
			Drop->OnDragEnter(Drop->GetCachedGeometry(), Event);
			ConfigureNativeCompletionsForTest(Page.ToSharedRef(), Fixture->Id, {});
			Drop->OnDrop(Drop->GetCachedGeometry(), Event);
			Test->TestFalse(TEXT("Same-ID view replacement rejects previously entered drag"), Attachments.HasPendingAttachments(Fixture->Id));
			Test->TestEqual(TEXT("Rejected old drag adds no attachment"), Attachments.GetAttachmentCount(Fixture->Id), 0);
			Drop->OnDragEnter(Drop->GetCachedGeometry(), Event);
			Test->TestTrue(TEXT("Current native file hover is accepted"), Drop->OnDragOver(Drop->GetCachedGeometry(), Event).IsEventHandled());
			Test->TestTrue(TEXT("Current native file drop is handled"), Drop->OnDrop(Drop->GetCachedGeometry(), Event).IsEventHandled());
			Test->TestTrue(TEXT("Drop enters real preparation for selected chat"), Attachments.HasPendingAttachments(Fixture->Id));
			Test->TestEqual(TEXT("Drop retains draft before completion"), Composer->GetText().ToString(), FString(TEXT("Keep the file-drop draft")));
			++Step; Changed = FPlatformTime::Seconds(); return false;
		}
		if (Attachments.HasPendingAttachments(Fixture->Id)) return false;
		if (Test->TestEqual(TEXT("Exactly one dropped file is prepared"), Attachments.GetAttachmentCount(Fixture->Id), 1))
		{
			const auto& Attachment = Attachments.GetAttachments(Fixture->Id)[0];
			Test->TestEqual(TEXT("File path survives real disk preparation"), Attachment.FileAttachment.Path, Path);
			Test->TestEqual(TEXT("File contents reach attachment context"), Attachment.FileAttachment.ExtractedText, FString(TEXT("Native file-drop fixture content.")));
		}
		Test->TestEqual(TEXT("Global current chat is untouched"), Attachments.GetAttachmentCount(GlobalSession), GlobalAttachments);
		Test->TestEqual(TEXT("Completion keeps the draft exact"), Composer->GetText().ToString(), FString(TEXT("Keep the file-drop draft")));
		const FDragDropEvent Event(FPointerEvent(), Files.ToSharedRef());
		Drop->OnDragEnter(Drop->GetCachedGeometry(), Event);
		Fixture->ForgetSession();
		Test->TestFalse(TEXT("A closed selected session cannot accept the old hover"), Drop->OnDragOver(Drop->GetCachedGeometry(), Event).IsEventHandled());
		Drop->OnDrop(Drop->GetCachedGeometry(), Event);
		Test->TestFalse(TEXT("Closed session does not receive new preparation"), Attachments.HasPendingAttachments(Fixture->Id));
		Test->TestEqual(TEXT("Closed-session drop cannot duplicate the completed file"), Attachments.GetAttachmentCount(Fixture->Id), 1);
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		if (!Window) return;
		FACPAttachmentManager::Get().ClearAllAttachments(Fixture->Id);
		ShutdownForTest(Page.ToSharedRef()); Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow();
		Window.Reset(); Drop.Reset(); Composer.Reset(); Page.Reset(); Files.Reset();
		// Unique fixture-owned file only; no recursive deletion or user paths.
		if (bFileReady) IFileManager::Get().Delete(*Path);
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FNativeAttachmentRenderingFixture, ESPMode::ThreadSafe> Fixture;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Page;
	TSharedPtr<SNativeAttachmentDropTarget> Drop;
	TSharedPtr<SMultiLineEditableText> Composer;
	TSharedPtr<FExternalDragOperation> Files;
	TWeakPtr<SWidget> PreviousFocus;
	FString Path, GlobalSession;
	int32 Step = 0, GlobalAttachments = 0;
	bool bFileReady = false;
	double Started = FPlatformTime::Seconds(), Changed = Started;
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFileDropRenderingTest, "NeoStack.NativeChat.Attachments.FileDropRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeFileDropRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FNativeFileDropRenderingCheck(this)); return true;
}

// Keep the real engine drag metadata/routing while suppressing thumbnails. The
// fixture object already exists: UE's own Init eagerly resolves dragged assets.
class FNativeRenderedAssetDrag final : public FAssetDragDropOp
{
public:
	static TSharedRef<FNativeRenderedAssetDrag> New(const FAssetData& Asset)
	{
		auto Drag = MakeShared<FNativeRenderedAssetDrag>();
		Drag->Init({Asset}, {}, static_cast<UActorFactory*>(nullptr)); Drag->Construct(); return Drag;
	}
protected:
	void InitThumbnail() override {}
};

class FNativeAssetDropRenderingCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeAssetDropRenderingCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Fixture = MakeShared<FNativeAttachmentRenderingFixture, ESPMode::ThreadSafe>();
		const TSharedRef<FACPSessionManager, ESPMode::ThreadSafe> Manager(Fixture.ToSharedRef(), &Fixture->Manager);
		Page = CreateLiveSnapshotForTest(Manager, Fixture->Id);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native asset reference test")))
			.ClientSize(FVector2D(760, 620))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FNativeAssetDropRenderingCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 15)
		{ Test->AddError(TEXT("Native asset reference rendering timed out.")); Cleanup(); return true; }
		if (LiveSnapshotTextForTest(Page.ToSharedRef(), Fixture->Earlier.MessageId).IsEmpty()) return false;
		const auto DropWidget = FindAttachmentWidget(Page.ToSharedRef(), FString(), TEXT("NativeChat.FileDrop"));
		const auto Input = FindAttachmentWidget(Page.ToSharedRef(), TEXT("SNativeComposerText"));
		if (!Test->TestTrue(TEXT("Preview exposes actual asset drop target and composer"), DropWidget && Input)) { Cleanup(); return true; }
		auto Drop = StaticCastSharedPtr<SNativeAttachmentDropTarget>(DropWidget);
		auto Composer = StaticCastSharedPtr<SMultiLineEditableText>(Input);
		auto& Attachments = FACPAttachmentManager::Get();
		const FString GlobalSession = FACPSessionManager::Get().GetCurrentSessionId();
		const int32 GlobalCount = Attachments.GetAttachmentCount(GlobalSession);
		const FString Draft = TEXT("Keep my original draft\nwith a second line");
		Composer->SetText(FText::FromString(Draft)); Composer->GoTo(FTextLocation(0, 0));
		SeedNativePromptRecallForTest(Page.ToSharedRef(), {TEXT("Earlier text-only prompt")});
		Test->TestTrue(TEXT("Up enters recall before asset drop"), NativeComposerKeyForTest(Page.ToSharedRef(),
			FKeyEvent(EKeys::Up, FModifierKeysState(), 0, false, 0, 0)).IsEventHandled());
		Test->TestTrue(TEXT("Original draft is parked"), NativePromptRecallParkedForTest(Page.ToSharedRef()));
		TStrongObjectPtr<UCurveFloat> Asset(NewObject<UCurveFloat>(GetTransientPackage(), NAME_None, RF_Transient));
		const FAssetData Data(Asset.Get());
		auto Operation = FNativeRenderedAssetDrag::New(Data);
		const FDragDropEvent Event(FPointerEvent(), Operation);
		Drop->OnDragEnter(Drop->GetCachedGeometry(), Event);
		Test->TestTrue(TEXT("Actual asset drop is handled"), Drop->OnDrop(Drop->GetCachedGeometry(), Event).IsEventHandled());
		Test->TestEqual(TEXT("Drop restores original text instead of attaching to a recalled prompt"), Composer->GetText().ToString(), Draft);
		Test->TestTrue(TEXT("Drop restores original caret"), Composer->GetCursorLocation() == FTextLocation(0, 0));
		Test->TestFalse(TEXT("Drop exits recall"), NativePromptRecallParkedForTest(Page.ToSharedRef()));
		Test->TestFalse(TEXT("Reference admission starts no serializer job"), Attachments.HasPendingAttachments(Fixture->Id));
		if (Test->TestEqual(TEXT("One explicit reference goes to selected fixture"), Attachments.GetAttachmentCount(Fixture->Id), 1))
		{
			const auto& Added = Attachments.GetAttachments(Fixture->Id)[0];
			Test->TestEqual(TEXT("Reference stores exact object path"), Added.GenericObjectAttachment.AssetPath, Data.GetObjectPathString());
			Test->TestTrue(TEXT("Context exposes path to the agent"), Added.GenericObjectAttachment.SerializedContext.Contains(Data.GetObjectPathString()));
		}
		Test->TestEqual(TEXT("Global current chat remains untouched"), Attachments.GetAttachmentCount(GlobalSession), GlobalCount);
		Test->TestFalse(TEXT("Attached references leave Up owned by text navigation"), NativeComposerKeyForTest(Page.ToSharedRef(),
			FKeyEvent(EKeys::Up, FModifierKeysState(), 0, false, 0, 0)).IsEventHandled());
		const auto Chip = FindAttachmentWidget(Page.ToSharedRef(), FString(), TEXT("NativeChat.Attachment.Label"));
		Test->TestTrue(TEXT("Synchronous publication creates a native attachment chip"), Chip.IsValid());
		if (Chip) Test->TestEqual(TEXT("Native chip shows the referenced asset's name"),
			StaticCastSharedPtr<STextBlock>(Chip)->GetText().ToString(), Data.AssetName.ToString());
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		if (!Window) return;
		FACPAttachmentManager::Get().ClearAllAttachments(Fixture->Id); ShutdownForTest(Page.ToSharedRef());
		Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Window.Reset(); Page.Reset();
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FNativeAttachmentRenderingFixture, ESPMode::ThreadSafe> Fixture;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Page;
	TWeakPtr<SWidget> PreviousFocus;
	double Started = FPlatformTime::Seconds();
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAssetDropRenderingTest, "NeoStack.NativeChat.Attachments.AssetDropRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAssetDropRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FNativeAssetDropRenderingCheck(this)); return true;
}
}
#endif
