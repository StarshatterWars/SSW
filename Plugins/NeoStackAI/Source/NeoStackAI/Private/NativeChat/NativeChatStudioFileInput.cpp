// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStudioFileInput.h"
#include "NativeChat/NativeChatStudioModel.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/DragAndDrop.h"
#include "Misc/Paths.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatStudioFileInput"

namespace NeoStackNativeChat
{
namespace
{
class SNativeStudioFileInput final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeStudioFileInput) {}
		SLATE_ARGUMENT(TSharedPtr<FNativeStudioState>, State)
		SLATE_ARGUMENT(FString, Model)
		SLATE_ARGUMENT(FNativeStudioField, Field)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		State = Args._State; ModelId = Args._Model; InputField = Args._Field;
		FormRevision = Args._State->GetFileFormRevision();
		const auto& Style = FNativeChatStyle::Get();
		const TWeakPtr<SNativeStudioFileInput> Weak = SharedThis(this);
		const bool Image = NativeStudioFileKind(ModelId, InputField.Name, InputField.Type) == ENativeStudioFileKind::Image;
		ChildSlot[SNew(SBorder).BorderImage(&Style.Chip).Padding(8)
			[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(UrlBox, SEditableTextBox).Tag(FName(*(TEXT("NativeStudio.Field.") + InputField.Name)))
				.Font(Style.BodyFont).Text(FText::FromString(Args._State->Value(InputField))).HintText(LOCTEXT("PublicUrlOrChooseALocalFileBelow195bc9", "Public URL, or choose a local file below"))
				.IsEnabled_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->Current(); })
				.OnVerifyTextChanged_Lambda([](const FText& Text, FText& Error)
				{ if (Text.ToString().Len() <= 16384) return true; Error = LOCTEXT("UseChooseFileForLocalMediaUrlTextIsLimitedTo16384Charactersf48b93", "Use Choose file for local media. URL text is limited to 16,384 characters."); return false; })
				.OnTextChanged_Lambda([Weak](const FText& Text) { if (const auto Self = Weak.Pin()) if (!Self->bSyncing) if (const auto Owner = Self->State.Pin()) if (Self->Current()) Owner->SetValue(Self->InputField.Name, Text.ToString()); })]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,5)[SAssignNew(Summary, STextBlock).Tag(FName(*(TEXT("NativeStudio.FileSummary.") + InputField.Name)))
				.Font(Style.BodyFont).AutoWrapText(true)]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8,4))
				+ SWrapBox::Slot()[SNew(SButton).Tag(FName(*(TEXT("NativeStudio.ChooseFile.") + InputField.Name))).ButtonStyle(&Style.QuietButton)
					.Text((Image ? LOCTEXT("ChooseImaged3ff09", "Choose image…") : LOCTEXT("ChooseAudio0ce858", "Choose audio…")))
					.IsEnabled_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->Current() && !Self->bReading; })
					.OnClicked_Lambda([Weak] { if (const auto Self = Weak.Pin()) Self->Choose(); return FReply::Handled(); })]
				+ SWrapBox::Slot()[SNew(SButton).Tag(FName(*(TEXT("NativeStudio.RemoveFile.") + InputField.Name))).ButtonStyle(&Style.QuietButton)
					.Text_Lambda([Weak] { const auto Self = Weak.Pin(); return (Self && Self->bReading ? LOCTEXT("CancelFileRead6ea25c", "Cancel file read") : LOCTEXT("RemoveFile304b14", "Remove file")); })
					.IsEnabled_Lambda([Weak] { const auto Self = Weak.Pin(); const auto Owner = Self ? Self->State.Pin() : nullptr; return Self && Self->Current() && (Self->bReading || (Owner && Owner->LocalFile(Self->InputField.Name))); })
					.OnClicked_Lambda([Weak] { if (const auto Self = Weak.Pin()) { Self->StopRead(); if (const auto Owner = Self->State.Pin()) if (Self->Current()) Owner->RemoveLocalFile(Self->InputField.Name); Self->ReadError = FText(); Self->Refresh(); } return FReply::Handled(); })]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,5,0,0)[SNew(STextBlock).Font(Style.LabelFont).AutoWrapText(true)
				.Text((Image ? LOCTEXT("DropOnePngJpegHereUpTo12MibChangingModelsClearsLocalFile10b9b6", "Drop one PNG/JPEG here · up to 12 MiB. Changing models clears local files.") : LOCTEXT("DropOneWavMp3HereUpTo12MibChangingModelsClearsLocalFilese98a44", "Drop one WAV/MP3 here · up to 12 MiB. Changing models clears local files.")))]]];
		Args._State->OnChanged.AddSP(this, &SNativeStudioFileInput::Refresh); Refresh();
	}
	~SNativeStudioFileInput()
	{
		if (const auto Owner = State.Pin()) Owner->OnChanged.RemoveAll(this);
		StopRead(); Wake.Stop();
	}
	void OnDragEnter(const FGeometry&, const FDragDropEvent& Event) override
	{
		Drag.Reset(); const auto Files = Event.GetOperationAs<FExternalDragOperation>();
		if (!Files || !Files->HasFiles() || !Current()) return;
		if (const auto Owner = State.Pin()) { DragTarget = Owner->CaptureFileTarget(InputField.Name); Drag = Event.GetOperation(); }
	}
	void OnDragLeave(const FDragDropEvent&) override { Drag.Reset(); }
	FReply OnDragOver(const FGeometry&, const FDragDropEvent& Event) override
	{
		const auto Owner = State.Pin();
		return Drag.Pin() == Event.GetOperation() && Current() && Owner->IsFileTargetCurrent(DragTarget) ? FReply::Handled() : FReply::Unhandled();
	}
	FReply OnDrop(const FGeometry&, const FDragDropEvent& Event) override
	{
		const auto KeepAlive = SharedThis(this);
		const auto Files = Event.GetOperationAs<FExternalDragOperation>();
		if (Drag.Pin() != Event.GetOperation() || !Files || !Files->HasFiles()) return FReply::Unhandled();
		const auto Target = DragTarget; Drag.Reset(); Queue(Target, Files->GetFiles()); return FReply::Handled();
	}
private:
	bool OwnsCurrentForm() const
	{
		const auto Owner = State.Pin();
		return Owner && Owner->GetFileFormRevision() == FormRevision && Owner->SelectedModel() && Owner->SelectedModel()->Id == ModelId;
	}
	bool Current() const
	{
		const auto Owner = State.Pin();
		return OwnsCurrentForm() && Owner->IsFileTargetCurrent(Owner->CaptureFileTarget(InputField.Name));
	}
	void Refresh()
	{
		const auto KeepAlive = SharedThis(this); const auto Owner = State.Pin();
		if (bReading && (!Current() || !Owner->IsFileTargetCurrent(ReadTarget))) { StopRead(); ReadError = LOCTEXT("StudioStatus0", "File preparation cancelled because the Studio target changed."); }
		const auto File = OwnsCurrentForm() ? Owner->LocalFile(InputField.Name) : nullptr;
		if (File != DisplayedFile) { DisplayedFile = File; if (File) { bSyncing = true; UrlBox->SetText(FText()); bSyncing = false; } }
		FText Message = bReading ? LOCTEXT("StudioStatus1", "Reading local file…") : ReadError;
		if (File)
		{
			FNumberFormattingOptions Format; Format.SetMinimumFractionalDigits(2).SetMaximumFractionalDigits(2);
			const FText Metadata = FText::Format(LOCTEXT("FileMetadata", "{Name} · {Mime} · {Size} MiB"), FFormatNamedArguments{{TEXT("Name"), FText::FromString(File->Name)}, {TEXT("Mime"), FText::FromString(File->Mime)}, {TEXT("Size"), FText::AsNumber(File->Bytes.Num() / double(1024 * 1024), &Format)}});
			Message = Message.IsEmpty() ? Metadata : FText::Join(FText::AsCultureInvariant(TEXT("\n")), FFormatOrderedArguments{Metadata, Message});
		}
		if (Message.IsEmpty()) Message = LOCTEXT("StudioStatus2", "No local file selected. Files are sent only when you choose Generate.");
		Summary->SetText(Message); Wake.Request();
	}
	void Choose()
	{
		const auto KeepAlive = SharedThis(this); const auto Owner = State.Pin(); if (!Owner || !Current()) return;
		const auto Target = Owner->CaptureFileTarget(InputField.Name);
		if (IDesktopPlatform* Desktop = FDesktopPlatformModule::Get())
		{
			TArray<FString> Paths;
			const FString Filter = Target.Kind == ENativeStudioFileKind::Image
				? LOCTEXT("ImageFormats", "PNG and JPEG").ToString() + TEXT(" (*.png;*.jpg;*.jpeg)|*.png;*.jpg;*.jpeg")
				: LOCTEXT("AudioFormats", "WAV and MP3").ToString() + TEXT(" (*.wav;*.mp3)|*.wav;*.mp3");
			if (Desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()), LOCTEXT("ChooseInput", "Choose Studio input").ToString(), FPaths::ProjectDir(), FString(), Filter, EFileDialogFlags::None, Paths))
				Queue(Target, Paths);
		}
		else { ReadError = LOCTEXT("StudioStatus3", "The native file picker is unavailable. Drop a local file into this field instead."); Refresh(); }
	}
	void Queue(const FNativeStudioFileTarget& Target, const TArray<FString>& Paths)
	{
		const auto Owner = State.Pin();
		if (!Current() || !Owner->IsFileTargetCurrent(Target)) { ReadError = LOCTEXT("StudioStatus4", "Studio changed while choosing the file. Choose it again for the current model."); Refresh(); return; }
		if (Paths.Num() != 1) { ReadError = LOCTEXT("StudioStatus5", "Choose or drop exactly one local file for this field."); Refresh(); return; }
		if (!IsNativeStudioFilePath(Paths[0], Target.Kind)) { ReadError = LOCTEXT("StudioStatus6", "Choose a local file in the formats listed below."); Refresh(); return; }
		StopRead(); ReadScope.Reset(); bReading = true; ReadTarget = Target; Owner->SetFileReadPending(Target, true);
		if (!bReading || !Current() || !Owner->IsFileTargetCurrent(Target)) return;
		ReadError = FText(); Deadline = FPlatformTime::Seconds() + 15;
		Future = GetBackgroundJobs().Submit<FNativeStudioFileRead>(ReadScope, [Path = Paths[0], Kind = Target.Kind](const FBackgroundJobCancellation& Cancel)
			{ return ReadNativeStudioFile(Path, Kind, [&] { return Cancel.IsCancelled(); }); });
		ReadTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeStudioFileInput::Poll), 0.05f); Refresh();
	}
	void StopRead()
	{
		ReadScope.Cancel(); Future = {}; const bool WasReading = bReading; bReading = false;
		if (WasReading) if (const auto Owner = State.Pin()) Owner->SetFileReadPending(ReadTarget, false);
		if (ReadTicker.IsValid()) { FTSTicker::RemoveTicker(ReadTicker); ReadTicker.Reset(); }
	}
	bool Poll(float)
	{
		const auto KeepAlive = SharedThis(this); const auto Owner = State.Pin();
		if (!Current() || !Owner->IsFileTargetCurrent(ReadTarget)) { StopRead(); ReadError = LOCTEXT("StudioStatus7", "File preparation cancelled because Studio changed."); Refresh(); return false; }
		if (!Future.IsReady() && FPlatformTime::Seconds() < Deadline) return true;
		ReadTicker.Reset();
		if (!Future.IsReady()) { StopRead(); ReadError = LOCTEXT("StudioStatus8", "The local file read timed out. Choose the file again."); Refresh(); return false; }
		auto Result = Future.Consume(); Future = {}; bReading = false; Owner->SetFileReadPending(ReadTarget, false);
		if (Current() && Result.IsSet() && Result->File && Owner->SetLocalFile(ReadTarget, Result->File)) ReadError = FText();
		else ReadError = Result.IsSet() && !Result->Error.IsEmpty() ? Result->Error : LOCTEXT("StudioStatus9", "The file read was cancelled or the worker queue is busy. Try again.");
		Refresh(); return false;
	}
	TWeakPtr<FNativeStudioState> State;
	FString ModelId; FText ReadError;
	FNativeStudioField InputField;
	TSharedPtr<SEditableTextBox> UrlBox;
	TSharedPtr<STextBlock> Summary;
	TSharedPtr<const FNativeStudioLocalFile, ESPMode::ThreadSafe> DisplayedFile;
	FNativeStudioFileTarget ReadTarget, DragTarget;
	TWeakPtr<FDragDropOperation> Drag;
	FBackgroundJobScope ReadScope;
	TFuture<TOptional<FNativeStudioFileRead>> Future;
	FTSTicker::FDelegateHandle ReadTicker;
	FNativeSettingsWake Wake{*this};
	double Deadline = 0;
	uint64 FormRevision = 0;
	bool bReading = false, bSyncing = false;
};
}
TSharedRef<SWidget> BuildNativeStudioFileInput(const TSharedRef<FNativeStudioState>& State, const FString& Model, const FNativeStudioField& Field)
{
	return SNew(SNativeStudioFileInput).Tag(FName(*(TEXT("NativeStudio.FileDrop.") + Field.Name))).State(State).Model(Model).Field(Field);
}
}

#undef LOCTEXT_NAMESPACE
