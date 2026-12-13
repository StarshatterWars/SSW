// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatFilePreview.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatJson.h"
#include "NativeChat/NativeChatPreviewWindow.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/Paths.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Internationalization/BreakIterator.h"
#include "Internationalization/IBreakIterator.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatFilePreview"

namespace NeoStackNativeChat
{
namespace
{
bool ValidPath(const FString& Path)
{
 if (Path.IsEmpty() || Path.Len() > 4096) return false;
 for (const TCHAR C : Path) if (C < 32 || C == TEXT('"') || C == TEXT('|') || C == TEXT('*') || C == TEXT('?')) return false;
#if PLATFORM_WINDOWS
 // UNC/device/pipe targets can block or have non-file semantics. A local drive
 // absolute path is the only eligible Windows target; alternate streams are not.
 if (Path.Len() < 3 || !FChar::IsAlpha(Path[0]) || Path[1] != TEXT(':') || (Path[2] != TEXT('/') && Path[2] != TEXT('\\'))) return false;
 if (Path.Mid(2).Contains(TEXT(":"))) return false;
 if (Path.EndsWith(TEXT(".")) || Path.EndsWith(TEXT(" "))) return false;
 const FString Name = FPaths::GetBaseFilename(Path).ToUpper();
 if (Name == TEXT("CON") || Name == TEXT("PRN") || Name == TEXT("AUX") || Name == TEXT("NUL")
  || (Name.Len() == 4 && (Name.StartsWith(TEXT("COM")) || Name.StartsWith(TEXT("LPT"))) && Name[3] >= TEXT('1') && Name[3] <= TEXT('9'))) return false;
 return true;
#else
 return Path.StartsWith(TEXT("/")) && !Path.StartsWith(TEXT("//")) && !Path.StartsWith(TEXT("/dev/")) && !Path.StartsWith(TEXT("/proc/")) && !Path.StartsWith(TEXT("/sys/"));
#endif
}
// Validate scalars before conversion; a truncated final UTF-8 scalar is omitted.
bool TextBytes(const TArray<uint8>& Bytes, bool Truncated, int32& Length)
{
 int32 Index = (Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf) ? 3 : 0;
 while (Index < Bytes.Num())
 {
  const uint8 Lead = Bytes[Index]; int32 Count = 1; uint32 Scalar = Lead;
  if (Lead < 128) { if (Lead < 32 && Lead != '\n' && Lead != '\r' && Lead != '\t') return false; }
  else if (Lead >= 0xc2 && Lead <= 0xdf) { Count = 2; Scalar = Lead & 31; }
  else if (Lead >= 0xe0 && Lead <= 0xef) { Count = 3; Scalar = Lead & 15; }
  else if (Lead >= 0xf0 && Lead <= 0xf4) { Count = 4; Scalar = Lead & 7; }
  else return false;
  if (Index + Count > Bytes.Num()) { Length = Index; return Truncated; }
  for (int32 Offset = 1; Offset < Count; ++Offset)
  { if ((Bytes[Index + Offset] & 0xc0) != 0x80) return false; Scalar = (Scalar << 6) | (Bytes[Index + Offset] & 63); }
  if ((Count == 2 && Scalar < 128) || (Count == 3 && Scalar < 2048) || (Count == 4 && Scalar < 65536)
   || Scalar > 0x10ffff || (Scalar >= 0xd800 && Scalar <= 0xdfff)) return false;
  Index += Count;
 }
 Length = Bytes.Num(); return true;
}
class SNativeFilePreview;
class SNativeFilePreviewText : public SMultiLineEditableText
{
public:
 virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override { return FReply::Unhandled(); }
};
TArray<TWeakPtr<SWindow>> Windows;
TArray<TWeakPtr<SNativeFilePreview>> Panels;
class SNativeFilePreview : public SCompoundWidget
{
public:
 SLATE_BEGIN_ARGS(SNativeFilePreview) : _FromTool(true) {} SLATE_ARGUMENT(FString, Path) SLATE_ARGUMENT(bool, FromTool) SLATE_END_ARGS()
 void Construct(const FArguments& Args)
 {
  Path = Args._Path;
  FromTool = Args._FromTool;
  const TWeakPtr<SNativeFilePreview> WeakPanel = SharedThis(this);
  const auto& Style = FNativeChatStyle::Get();
  ChildSlot[SNew(SBorder).Padding(FromTool ? 10 : 6).BorderImage(&Style.Panel)
   [SNew(SVerticalBox)
    + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Path)).ToolTipText(FText::FromString(Path)).Font(Style.CodeFont).AutoWrapText(false)
     .OverflowPolicy(ETextOverflowPolicy::Ellipsis).WrapTextAt_Lambda([WeakPanel] { const auto Panel = WeakPanel.Pin(); return Panel && Panel->FromTool ? Panel->TextWidth : 0.0f; })]
    + SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)[SNew(STextBlock).Text(LOCTEXT("CurrentLocalFileReadOnlySnapshot10d556", "Current local file · read-only snapshot")).Font(Style.StrongFont)]
    + SVerticalBox::Slot().AutoHeight().Padding(0, 6)[SNew(STextBlock).Tag("NativeChat.FileStatus").Text_Lambda([this] { return Status; }).Font(Style.LabelFont).AutoWrapText(false).WrapTextAt_Lambda([WeakPanel] { const auto Panel = WeakPanel.Pin(); return Panel ? Panel->TextWidth : 280.0f; })]
    + SVerticalBox::Slot().FillHeight(1)[SAssignNew(List, SListView<TSharedPtr<FString>>).Tag("NativeChat.FileList").ListViewStyle(&Style.TranscriptList).ListItemsSource(&Lines).SelectionMode(ESelectionMode::None)
     .OnGenerateRow_Lambda([WeakPanel](TSharedPtr<FString> Line, const TSharedRef<STableViewBase>& Owner)
     { return SNew(STableRow<TSharedPtr<FString>>, Owner).Style(&FNativeChatStyle::Get().TranscriptRow).Padding(FMargin(2, 0))
       [SNew(SNativeFilePreviewText).Tag("NativeChat.FileText").Text(FText::FromString(*Line)).IsReadOnly(true).AutoWrapText(false)
        .WrapTextAt_Lambda([WeakPanel] { const auto Panel = WeakPanel.Pin(); return Panel ? Panel->TextWidth : 280.0f; }).Font(FNativeChatStyle::Get().CodeFont)]; })]
    + SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[SNew(SHorizontalBox)
     + SHorizontalBox::Slot().AutoWidth()[SNew(SButton).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(6, 3)).IsEnabled_Lambda([this] { return !Pending && !Closed; })
      .ToolTipText(LOCTEXT("ReadANewSnapshotOfTheCurrentLocalFile89d793", "Read a new snapshot of the current local file"))
      .OnClicked_Lambda([this] { Start(); return FReply::Handled(); })[SNew(STextBlock).Text(LOCTEXT("ReloadFilebe00eb", "Reload file")).Font(Style.LabelFont)]]
     + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)[SNew(SButton).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(6, 3)).IsEnabled_Lambda([this] { return !Text.IsEmpty() && !Closed; })
      .OnClicked_Lambda([this] { FPlatformApplicationMisc::ClipboardCopy(*Text); return FReply::Handled(); })[SNew(STextBlock).Text(LOCTEXT("CopyPreviewbb3b8a", "Copy preview")).Font(Style.LabelFont)]]]]];
  Start();
 }
 ~SNativeFilePreview() { Stop(); }
#if WITH_DEV_AUTOMATION_TESTS
 bool IsClosedForTest() const { return Closed; }
#endif
 virtual void Tick(const FGeometry& Geometry, double Time, float Delta) override
 {
  SCompoundWidget::Tick(Geometry, Time, Delta);
  const float Width = FMath::Max(64.0f, static_cast<float>(Geometry.GetLocalSize().X) - 42.0f);
  if (!Closed && !FMath::IsNearlyEqual(Width, TextWidth, 0.5f)) { TextWidth = Width; Wake.Request(); }
 }
 void CapacityNotice() { Status = LOCTEXT("Preview7ecb7ade14", "Four file previews are already open. Close one, then click the requested file again."); Wake.Request(); }
 void OnClosed(const TSharedRef<SWindow>&) { Stop(); }
 void Stop()
 {
  Closed = true; Pending = false; Scope.Cancel(); Wake.Stop();
  Future = TFuture<TOptional<FNativeFilePreviewResult>>();
  if (Ticker.IsValid()) { FTSTicker::RemoveTicker(Ticker); Ticker.Reset(); }
 }
private:
 void Start()
 {
  if (Closed || Pending) return;
  Scope.Reset(); Pending = true; Status = LOCTEXT("Preview905316b201", "Loading local UTF-8 text (preview limit: 128 KiB)…");
  Text.Reset(); Lines.Reset(); List->RequestListRefresh(); Wake.Request(); Deadline = FPlatformTime::Seconds() + 15;
  Future = GetBackgroundJobs().Submit<FNativeFilePreviewResult>(Scope, [OwnedPath = Path](const FBackgroundJobCancellation& Cancel) { return ReadNativeFilePreview(OwnedPath, Cancel); });
  Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeFilePreview::Poll), 0.05f);
 }
 bool Poll(float)
 {
  if (Closed) { Ticker.Reset(); return false; }
  if (!Future.IsReady() && FPlatformTime::Seconds() < Deadline) return true;
  Pending = false; Ticker.Reset();
  if (!Future.IsReady()) { Scope.Cancel(); Future = TFuture<TOptional<FNativeFilePreviewResult>>(); Status = LOCTEXT("Preview0633561a10", "Read timed out. You can retry; no file was changed."); }
  else
  {
   auto Result = Future.Consume();
   if (!Result.IsSet()) Status = LOCTEXT("Preview8cffb30a68", "Read cancelled or unavailable. You can retry.");
   else if (!Result->Error.IsEmpty()) Status = Result->Error;
   else
   {
    Text = MoveTemp(Result->Text);
    Status = Result->bTruncated ? LOCTEXT("Preview4e6b9a1202", "Showing only the first 128 KiB. Copy preview copies only this text.") : Text.IsEmpty() ? LOCTEXT("Preview9661b624cc", "Empty file. Preview limit: 128 KiB.")
     : FromTool ? LOCTEXT("Preview9ff8a027b0", "This may differ from the tool's recorded output. Preview limit: 128 KiB.") : LOCTEXT("Preview9db05388b6", "Preview limit: 128 KiB. Reload file reads a new local snapshot.");
    // Worker-prepared chunks keep both segmentation and text layouts bounded.
    for (int32 Index = 0; Index < Result->Chunks.Num(); ++Index)
    {
     auto& Chunk = Result->Chunks[Index];
     // The next row supplies this line break visually. Preserve the full exact
     // source in Text for Copy preview instead of showing two line advances.
     if (Index + 1 < Result->Chunks.Num() && Chunk.EndsWith(TEXT("\n")))
     { Chunk.LeftChopInline(1); if (Chunk.EndsWith(TEXT("\r"))) Chunk.LeftChopInline(1); }
     Lines.Add(MakeShared<FString>(MoveTemp(Chunk)));
    }
   }
  }
  List->RequestListRefresh(); Wake.Request(); return false;
 }
 FString Path, Text; FText Status;
 bool Pending = false, Closed = false, FromTool = true;
 double Deadline = 0;
 float TextWidth = 280.0f;
 TArray<TSharedPtr<FString>> Lines;
 TSharedPtr<SListView<TSharedPtr<FString>>> List;
 FBackgroundJobScope Scope;
 TFuture<TOptional<FNativeFilePreviewResult>> Future;
 FTSTicker::FDelegateHandle Ticker;
 FNativeSettingsWake Wake{*this};
};
}
FString ExtractNativeToolFilePath(const FString& ToolKind, const FString& ArgumentsJson)
{
 if ((ToolKind != TEXT("read") && ToolKind != TEXT("edit")) || !IsNativeJsonArgumentSafe(ArgumentsJson, 16 * 1024)) return {};
 TSharedPtr<FJsonObject> Object;
 if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ArgumentsJson), Object) || !Object) return {};
 FString Path, OtherPath;
 if (Object->HasField(TEXT("file_path")))
 {
  if (!Object->TryGetStringField(TEXT("file_path"), Path)) return {};
  if (Object->HasField(TEXT("path")) && (!Object->TryGetStringField(TEXT("path"), OtherPath) || OtherPath != Path)) return {};
 }
 else if (!Object->TryGetStringField(TEXT("path"), Path)) return {};
 return ValidPath(Path) ? Path : FString();
}
FNativeFilePreviewResult ReadNativeFilePreview(const FString& Path, const FBackgroundJobCancellation& Cancellation)
{
 FNativeFilePreviewResult Result;
 if (!ValidPath(Path)) { Result.Error = LOCTEXT("ThisIsNotAnEligibleLocalFilePathcb3846", "This is not an eligible local file path."); return Result; }
 if (Cancellation.IsCancelled()) return Result;
 auto& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
 TUniquePtr<IFileHandle> Handle(PlatformFile.OpenRead(*Path));
 if (!Handle) { Result.Error = LOCTEXT("CouldNotOpenThisFileItMayHaveMovedOrAccessWasDenied38e8b0", "Could not open this file. It may have moved or access was denied."); return Result; }
 const int64 Size = Handle->Size();
 if (Size < 0) { Result.Error = LOCTEXT("CouldNotDetermineThisFileSSize5d03fd", "Could not determine this file's size."); return Result; }
 Result.bTruncated = Size > NativeFilePreviewByteLimit;
 TArray<uint8> Bytes; Bytes.SetNumUninitialized(static_cast<int32>(FMath::Min(Size, NativeFilePreviewByteLimit)));
 for (int32 Offset = 0; Offset < Bytes.Num();)
 {
  if (Cancellation.IsCancelled()) return {};
  const int32 Count = FMath::Min(16 * 1024, Bytes.Num() - Offset);
  if (!Handle->Read(Bytes.GetData() + Offset, Count)) { Result.Error = LOCTEXT("FileChangedOrCouldNotBeReadRetryForANewSnapshota377c1", "File changed or could not be read. Retry for a new snapshot."); return Result; }
  Offset += Count;
 }
 int32 Length = 0;
 if (!TextBytes(Bytes, Result.bTruncated, Length)) { Result.Error = LOCTEXT("PreviewSupportsUtf8TextOnlyBinaryOrOtherEncodedContentWa3e9e50", "Preview supports UTF-8 text only. Binary or other encoded content was not displayed."); return Result; }
 const int32 Bom = Length >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf ? 3 : 0;
 if (Length > Bom) { FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Bom), Length - Bom); Result.Text = FString(Converted.Length(), Converted.Get()); }
 const auto Boundaries = FBreakIterator::CreateCharacterBoundaryIterator();
 Boundaries->SetStringRef(Result.Text);
 for (int32 Offset = 0; Offset < Result.Text.Len();)
 {
  if (Cancellation.IsCancelled()) { Boundaries->ClearString(); return {}; }
  int32 End = Offset + FMath::Min(2048, Result.Text.Len() - Offset);
  if (End < Result.Text.Len())
  {
   const int32 Candidate = Boundaries->MoveToCandidateBefore(End + 1);
   if (Candidate > Offset && Candidate <= End) End = Candidate;
   // Prefer complete lines without rescanning or trimming the prefix.
   for (int32 Index = End - 1; Index >= Offset + 1024; --Index)
    if (Result.Text[Index] == TEXT('\n')) { End = Index + 1; break; }
   // A pathological >2048-unit grapheme still cannot make an unbounded layout.
   if (End > Offset && Result.Text[End - 1] >= 0xd800 && Result.Text[End - 1] <= 0xdbff) --End;
  }
  Result.Chunks.Add(Result.Text.Mid(Offset, End - Offset)); Offset = End;
 }
 Boundaries->ClearString();
 return Result;
}
void OpenNativeFilePreview(const FString& FilePath, const TSharedPtr<SWidget>& Parent)
{
 if (!FSlateApplication::IsInitialized() || !ValidPath(FilePath)) return;
 Windows.RemoveAll([](const TWeakPtr<SWindow>& Window) { return !Window.IsValid(); });
 Panels.RemoveAll([](const TWeakPtr<SNativeFilePreview>& Panel) { return !Panel.IsValid(); });
 // Bound concurrently owned preview/read requests.
 if (Windows.Num() >= 4)
 {
  if (!Panels.IsEmpty()) if (auto Panel = Panels.Last().Pin()) Panel->CapacityNotice();
  if (auto Existing = Windows.Last().Pin()) Existing->BringToFront();
  return;
 }
 const auto Window = SNew(SWindow).Title(LOCTEXT("FilePreviewf28084", "File preview")).ClientSize(FVector2D(660, 480)).MinWidth(320).MinHeight(240).SupportsMaximize(false).SupportsMinimize(false);
 const auto Panel = SNew(SNativeFilePreview).Path(FilePath);
 Window->SetContent(Panel); Window->SetOnWindowClosed(FOnWindowClosed::CreateSP(Panel, &SNativeFilePreview::OnClosed));
 Windows.Add(Window); Panels.RemoveAll([](const auto& Item) { return !Item.IsValid(); }); Panels.Add(Panel);
 ShowNativePreviewWindow(Window, Parent);
}
TSharedRef<SWidget> BuildNativeInlineFilePreview(const FString& FilePath)
{
 const auto Panel = SNew(SNativeFilePreview).Path(FilePath).FromTool(false);
 Panels.RemoveAll([](const auto& Item) { return !Item.IsValid(); }); Panels.Add(Panel);
 return Panel;
}
void StopNativeInlineFilePreview(const TSharedRef<SWidget>& Preview)
{
 StaticCastSharedRef<SNativeFilePreview>(Preview)->Stop();
}
void ShutdownNativeFilePreviews()
{
 for (auto& Weak : Panels) if (auto Panel = Weak.Pin()) Panel->Stop();
 Panels.Reset();
 auto Closing = MoveTemp(Windows); Windows.Reset();
 for (auto& Weak : Closing) if (auto Window = Weak.Pin())
 {
  Window->SetOnWindowClosed(FOnWindowClosed());
  // Native destruction does not guarantee the shared SWindow has no remaining
  // owners. Release its module-defined widget before the module is unloaded.
  Window->SetContent(SNullWidget::NullWidget);
  Window->RequestDestroyWindow();
 }
}
#if WITH_DEV_AUTOMATION_TESTS
bool IsNativeFilePreviewClosedForTest(const TSharedRef<SWidget>& Preview)
{
 return StaticCastSharedRef<SNativeFilePreview>(Preview)->IsClosedForTest();
}
TArray<TSharedPtr<SWindow>> GetNativeFilePreviewWindowsForTest()
{
 TArray<TSharedPtr<SWindow>> Result;
 for (auto& Weak : Windows) if (auto Window = Weak.Pin()) Result.Add(Window);
 return Result;
}
#endif
}

#undef LOCTEXT_NAMESPACE
