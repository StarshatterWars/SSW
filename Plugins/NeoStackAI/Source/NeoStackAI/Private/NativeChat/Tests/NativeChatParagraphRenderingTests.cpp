// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "ACPSessionManager.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SMultiLineEditableText.h"

namespace
{
const FString IncrementalSuffix = TEXT(" The streamed ending stays owned.");
const FString SelectedSuffix = TEXT(" The selected ending stays owned.");
TSharedPtr<SWidget> FindParagraphTranscript(const TSharedRef<SWidget>& Root, int32& Budget)
{
    if (--Budget < 0 || Root->GetVisibility() == EVisibility::Collapsed) return {};
    if (Root->GetTag() == TEXT("NativeChat.Transcript")) return Root;
    const auto Children = Root->GetChildren();
    for (int32 I = 0; I < Children->Num(); ++I)
        if (auto Found = FindParagraphTranscript(Children->GetChildAt(I), Budget)) return Found;
    return {};
}
class FParagraphRendering final : public IAutomationLatentCommand
{
public:
    explicit FParagraphRendering(FAutomationTestBase* InTest) : Test(InTest)
    {
        using namespace NeoStackNativeChat;
        SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
        Manager = FACPSessionManager::CreateWithoutStorageForTest();
        Message.MessageId = FGuid::NewGuid(); Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
        FString Source; while (Source.Len() < 3200) Source += TEXT("The editor keeps this ordinary sentence in one continuous paragraph. ");
        FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.Text = Source.Left(3100); Part.bIsStreaming = true;
        Message.ContentBlocks.Add(MoveTemp(Part));
        const FString Session = TEXT("paragraph-render-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        if (!Test->TestTrue(TEXT("Owned paragraph fixture has no provider or stored-session IO"), Manager->SeedSessionForTest(Session, {Message}))) return;
        Preview = CreateLiveSnapshotForTest(Manager.ToSharedRef(), Session);
        Scaler = SNew(SDPIScaler).DPIScale(1)[Preview.ToSharedRef()];
        Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned paragraph continuity"))).ClientSize(FVector2D(320, 720))[Scaler.ToSharedRef()];
        FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
        int32 Budget = 8000; Transcript = FindParagraphTranscript(Preview.ToSharedRef(), Budget);
    }
    ~FParagraphRendering() { Cleanup(); }
    bool Update() override
    {
        using namespace NeoStackNativeChat;
        if (!Window || !Transcript) return Finish();
        if (FPlatformTime::Seconds() - Started > 30)
        { Test->AddError(FString::Printf(TEXT("Paragraph rendering deadline at stage %d, width case %d, page keys %d."), Stage, WidthCase, PageKeys)); Capture(TEXT("paragraph-failure.png")); return Finish(); }
        if (Stage == 0)
        {
            if (LiveSnapshotTextForTest(Preview.ToSharedRef(), Message.MessageId) != Message.ContentBlocks[0].Text) return false;
            Before = PresentationStatsForTest(Preview.ToSharedRef());
            if (!Key(EKeys::Home)) return Finish(); Stage = 1; return false;
        }
        if (Stage == 1)
        {
            const double ExpectedWidth = WidthCase == 1 ? 640 : 320;
            if (!FMath::IsNearlyEqual(double(Preview->GetCachedGeometry().GetLocalSize().X), ExpectedWidth, 2.0)) return false;
            const auto Rows = ReadParagraphGeometryForTest(Preview.ToSharedRef());
            const auto Viewport = Transcript->GetCachedGeometry().GetLayoutBoundingRect();
            for (int32 I = 1; I < Rows.Num(); ++I)
            {
                const auto& Previous = Rows[I-1]; const auto& Next = Rows[I];
                if (Previous.MessageId != Message.MessageId || Next.MessageId != Message.MessageId || !Previous.bAfter || !Next.bBefore || Previous.SourceOffset != 0 || Next.SourceOffset <= 0 || Next.SourceOffset > TranscriptBlockCharacters) continue;
                if (Previous.LastLineY < Viewport.Top + 2 || Next.FirstLineY + Next.LastLineAdvance > Viewport.Bottom - 2) continue;
                const double Across = Next.FirstLineY - Previous.LastLineY;
                if (!Test->TestTrue(TEXT("Actual adjacent segment line origins preserve exactly one line advance"), Previous.LastLineAdvance > 0 && FMath::Abs(Across - Previous.LastLineAdvance) <= 1.5))
                { Test->AddError(FString::Printf(TEXT("Boundary actual advance %.3f, ordinary line advance %.3f, previousY %.3f, nextY %.3f."), Across, Previous.LastLineAdvance, Previous.LastLineY, Next.FirstLineY)); Capture(TEXT("paragraph-spacing-failure.png")); return Finish(); }
                Test->TestTrue(TEXT("Both boundary lines are inside the actual transcript viewport"), Previous.LastLineY >= Viewport.Top && Next.FirstLineY + Next.LastLineAdvance <= Viewport.Bottom);
                Test->TestTrue(TEXT("Keyboard paging remains focused on the transcript"), Transcript->HasKeyboardFocus());
                Capture(WidthCase == 0 ? TEXT("paragraph-320.png") : WidthCase == 1 ? TEXT("paragraph-640.png") : TEXT("paragraph-320-dpi125.png"));
                Test->TestEqual(TEXT("Resize and paging never rebuild the paragraph projection"), PresentationStatsForTest(Preview.ToSharedRef()).Rebuilds, Before.Rebuilds);
                if (WidthCase < 2)
                {
                    ++WidthCase; PageKeys = 0; Scaler->SetDPIScale(WidthCase == 2 ? 1.25f : 1.f);
                    Window->Resize((WidthCase == 1 ? FVector2D(640, 720) : FVector2D(400, 900)) * Window->GetDPIScaleFactor());
                    Stage = 2; return false;
                }
                Selected = StaticCastSharedPtr<SMultiLineEditableText>(Next.Text.Pin());
                if (!Test->TestTrue(TEXT("Tail remains the actual selectable text widget"), Selected.IsValid())) return Finish();
                TailSourceOffset = Next.SourceOffset;
                // Selection of the appended message deliberately refuses the
                // incremental path. First prove the unselected bounded append;
                // then separately exercise that real selection fallback.
                if (!Test->TestFalse(TEXT("Incremental case has no selected tail text"), Selected->AnyTextSelected())) return Finish();
                if (!Test->TestTrue(TEXT("Unselected tail accepts the actual revisioned document append"), AppendProjectedMessageForTest(Preview.ToSharedRef(), Selected.ToSharedRef(), IncrementalSuffix))) return Finish();
                Stage = 3; return false;
            }
            // Normal keyboard paging with real measured row heights; no desired
            // geometry substitution or target offset injection.
            if (++PageKeys > 16) { Test->AddError(TEXT("Actual paging never exposed the known paragraph boundary.")); Capture(TEXT("paragraph-boundary-failure.png")); return Finish(); }
            if (!Key(EKeys::PageDown)) return Finish(); return false;
        }
        if (Stage == 2)
        {
            const double Width = WidthCase == 1 ? 640 : 320;
            if (!FMath::IsNearlyEqual(double(Preview->GetCachedGeometry().GetLocalSize().X), Width, 2.0)) return false;
            if (!Key(EKeys::Home)) return Finish(); Stage = 1; return false;
        }
        if (Stage == 3)
        {
            Test->TestEqual(TEXT("Unselected append does not rebuild the completed prefix"), PresentationStatsForTest(Preview.ToSharedRef()).Rebuilds, Before.Rebuilds);
            Test->TestEqual(TEXT("Unselected append is actually projected incrementally"), PresentationStatsForTest(Preview.ToSharedRef()).AcceptedAppends, Before.AcceptedAppends + 1);
            Test->TestEqual(TEXT("Incremental append retains exact canonical source"), LiveSnapshotTextForTest(Preview.ToSharedRef(), Message.MessageId), Message.ContentBlocks[0].Text + IncrementalSuffix);
            const auto Rows = ReadParagraphGeometryForTest(Preview.ToSharedRef());
            const auto* Tail = Rows.FindByPredicate([this](const FNativeParagraphGeometryForTest& Row)
                { return Row.MessageId == Message.MessageId && Row.SourceOffset == TailSourceOffset; });
            if (!Test->TestTrue(TEXT("Incremental publication keeps the same actual tail widget"), Tail && Tail->Text.Pin() == Selected)) return Finish();
            FSlateApplication::Get().SetKeyboardFocus(Selected); Selected->SelectText(FTextLocation(0, 0), FTextLocation(0, 12));
            Selection = Selected->GetSelectedText().ToString(); SelectedDisplay = Selected->GetText().ToString();
            Offset = ScrollOffsetForTest(Preview.ToSharedRef()); SelectedPosition = Selected->GetCachedGeometry().GetAbsolutePosition();
            if (!Test->TestTrue(TEXT("Fallback case owns a real nonempty selection"), Selected->HasKeyboardFocus() && !Selection.IsEmpty())) return Finish();
            BeforeSelectedAppend = PresentationStatsForTest(Preview.ToSharedRef());
            if (!Test->TestTrue(TEXT("Selected tail still admits the actual revisioned document append"), AppendProjectedMessageForTest(Preview.ToSharedRef(), Selected.ToSharedRef(), SelectedSuffix))) return Finish();
            Stage = 4; return false;
        }
        Test->TestTrue(TEXT("Append preserves the same text widget and keyboard owner"), Selected && Selected->HasKeyboardFocus());
        Test->TestEqual(TEXT("Append does not change the selected source"), Selected->GetSelectedText().ToString(), Selection);
        Test->TestEqual(TEXT("Selection fallback does not replace displayed selected text"), Selected->GetText().ToString(), SelectedDisplay);
        Test->TestTrue(TEXT("Selected reading position is stable across append"), FMath::Abs(ScrollOffsetForTest(Preview.ToSharedRef()) - Offset) < 0.01);
        Test->TestTrue(TEXT("Selection fallback retains actual text origin"), Selected->GetCachedGeometry().GetAbsolutePosition().Equals(SelectedPosition, 0.5f));
        Test->TestEqual(TEXT("Copy retains exact original plus both appended suffixes"), LiveSnapshotTextForTest(Preview.ToSharedRef(), Message.MessageId), Message.ContentBlocks[0].Text + IncrementalSuffix + SelectedSuffix);
        Test->TestEqual(TEXT("Selected-message append takes one selection-preserving rebuild"), PresentationStatsForTest(Preview.ToSharedRef()).Rebuilds, BeforeSelectedAppend.Rebuilds + 1);
        Test->TestEqual(TEXT("Selected-message append never claims the unsafe incremental path"), PresentationStatsForTest(Preview.ToSharedRef()).AcceptedAppends, BeforeSelectedAppend.AcceptedAppends);
        return Finish();
    }
private:
    bool Key(FKey KeyValue)
    {
        FSlateApplication::Get().SetKeyboardFocus(Transcript);
        if (!Test->TestTrue(TEXT("Transcript accepts actual keyboard focus"), Transcript->HasKeyboardFocus())) return false;
        const FKeyEvent Event(KeyValue, FModifierKeysState(), 0, false, 0, 0);
        const bool Handled = FSlateApplication::Get().ProcessKeyDownEvent(Event); FSlateApplication::Get().ProcessKeyUpEvent(Event);
        return Test->TestTrue(TEXT("Actual transcript paging key is handled"), Handled);
    }
    void Capture(const TCHAR* Name)
    {
        TArray<FColor> Pixels; FIntVector Size;
        if (!Test->TestTrue(TEXT("Real paragraph screenshot contains pixels"), FSlateApplication::Get().TakeScreenshot(Preview.ToSharedRef(), Pixels, Size) && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
        const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
        Test->TestTrue(TEXT("Paragraph evidence saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
    }
    bool Finish() { Cleanup(); return true; }
    void Cleanup()
    {
        using namespace NeoStackNativeChat;
        if (bCleaned) return; bCleaned = true;
        if (Preview) ShutdownForTest(Preview.ToSharedRef());
        FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
        Selected.Reset(); Transcript.Reset();
        if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
        if (Scaler) Scaler->SetContent(SNullWidget::NullWidget);
        Preview.Reset(); Scaler.Reset(); Window.Reset(); Manager.Reset();
        if (const auto Focus = SavedFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
    }
    FAutomationTestBase* Test;
    TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
    FACPChatMessage Message; NeoStackNativeChat::FTranscriptPresentationStats Before, BeforeSelectedAppend;
    TSharedPtr<SWidget> Preview, Transcript;
    TSharedPtr<SMultiLineEditableText> Selected;
    TSharedPtr<SDPIScaler> Scaler; TSharedPtr<SWindow> Window;
    TWeakPtr<SWidget> SavedFocus; FString Selection, SelectedDisplay;
    FVector2D SelectedPosition = FVector2D::ZeroVector;
    int32 Stage = 0, WidthCase = 0, PageKeys = 0, TailSourceOffset = INDEX_NONE; bool bCleaned = false;
    double Started = FPlatformTime::Seconds(), Offset = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeParagraphRenderingTest, "NeoStack.NativeChat.Paragraph.Rendering",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeParagraphRenderingTest::RunTest(const FString&)
{
    using namespace NeoStackNativeChat;
    if (!RequireNativeChatRendering(*this) || !TestTrue(TEXT("Owned transcript workers are available"), GetBackgroundJobs().IsRunning())) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FParagraphRendering(this)); return true;
}
#endif
