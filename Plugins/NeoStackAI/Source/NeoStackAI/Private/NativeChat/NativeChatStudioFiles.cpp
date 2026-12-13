// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStudioFiles.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatStudioFiles"

namespace NeoStackNativeChat
{
ENativeStudioFileKind NativeStudioFileKind(const FString& Model, const FString& Field, const FString& Type)
{
	if (Type != TEXT("string")) return ENativeStudioFileKind::None;
	if (Field == TEXT("image_url") && (Model == TEXT("meshy-v6-image-to-3d") || Model == TEXT("tripo-v2.5-image-to-3d"))) return ENativeStudioFileKind::Image;
	if (Field == TEXT("audio_url") && Model == TEXT("elevenlabs-scribe-v2")) return ENativeStudioFileKind::Audio;
	return ENativeStudioFileKind::None;
}
bool IsNativeStudioFilePath(const FString& Path, ENativeStudioFileKind Kind)
{
	if (Kind == ENativeStudioFileKind::None || Path.IsEmpty() || Path.Len() > 4096 || FPaths::IsRelative(Path)) return false;
	for (TCHAR Ch : Path) if (Ch < 32 || Ch == 127 || Ch == TEXT('"') || Ch == TEXT('|') || Ch == TEXT('*') || Ch == TEXT('?')) return false;
#if PLATFORM_WINDOWS
	if (Path.Len() < 3 || !FChar::IsAlpha(Path[0]) || Path[1] != TEXT(':') || (Path[2] != TEXT('/') && Path[2] != TEXT('\\')) || Path.Mid(2).Contains(TEXT(":"))) return false;
	const FString Leaf = FPaths::GetBaseFilename(Path).ToUpper();
	if (Leaf == TEXT("CON") || Leaf == TEXT("PRN") || Leaf == TEXT("AUX") || Leaf == TEXT("NUL") ||
		(Leaf.Len() == 4 && (Leaf.StartsWith(TEXT("COM")) || Leaf.StartsWith(TEXT("LPT"))) && Leaf[3] >= TEXT('1') && Leaf[3] <= TEXT('9'))) return false;
#else
	if (Path.StartsWith(TEXT("//")) || Path.StartsWith(TEXT("/dev/")) || Path.StartsWith(TEXT("/proc/")) || Path.StartsWith(TEXT("/sys/"))) return false;
#endif
	const FString Extension = FPaths::GetExtension(Path).ToLower();
	return Kind == ENativeStudioFileKind::Image ? Extension == TEXT("png") || Extension == TEXT("jpg") || Extension == TEXT("jpeg")
		: Extension == TEXT("wav") || Extension == TEXT("mp3");
}
FNativeStudioFileRead ReadNativeStudioFile(const FString& Path, ENativeStudioFileKind Kind, TFunctionRef<bool()> Cancelled)
{
	FNativeStudioFileRead Result;
	if (Cancelled()) return Result;
	if (!IsNativeStudioFilePath(Path, Kind)) { Result.Error = LOCTEXT("ChooseALocalPngJpegImageOrWavMp3AudioFileMatchingThisFie5acca1", "Choose a local PNG/JPEG image or WAV/MP3 audio file matching this field."); return Result; }
	auto& Platform = FPlatformFileManager::Get().GetPlatformFile();
	const FFileStatData Stat = Platform.GetStatData(*Path);
	if (!Stat.bIsValid || Stat.bIsDirectory || Stat.FileSize <= 0 || Stat.FileSize > NativeStudioMaxFileBytes)
	{ Result.Error = LOCTEXT("TheSelectedFileMustBeReadableNonemptyAndNoLargerThan12Mie3ef63", "The selected file must be readable, nonempty, and no larger than 12 MiB."); return Result; }
	if (Cancelled()) return Result;
	TUniquePtr<IFileHandle> Handle(Platform.OpenRead(*Path));
	if (!Handle || Handle->Size() != Stat.FileSize) { Result.Error = LOCTEXT("TheSelectedFileCouldNotBeOpenedOrChangedWhileOpeningChoo7c4a90", "The selected file could not be opened or changed while opening. Choose it again."); return Result; }
	auto File = MakeShared<FNativeStudioLocalFile, ESPMode::ThreadSafe>();
	File->Name = FPaths::GetCleanFilename(Path).Left(256); File->Kind = Kind;
	File->Bytes.SetNumUninitialized(int32(Stat.FileSize));
	for (int32 Offset = 0; Offset < File->Bytes.Num();)
	{
		if (Cancelled()) return Result;
		const int32 Count = FMath::Min(64 * 1024, File->Bytes.Num() - Offset);
		if (!Handle->Read(File->Bytes.GetData() + Offset, Count)) { Result.Error = LOCTEXT("TheSelectedFileCouldNotBeReadCompletelyChooseItAgain462950", "The selected file could not be read completely. Choose it again."); return Result; }
		Offset += Count;
	}
	if (Cancelled()) return Result;
	if (Handle->Size() != Stat.FileSize || Platform.GetStatData(*Path).ModificationTime != Stat.ModificationTime)
	{ Result.Error = LOCTEXT("TheSelectedFileChangedWhileBeingReadChooseItAgaine8e027", "The selected file changed while being read. Choose it again."); return Result; }
	const auto& B = File->Bytes; const FString Extension = FPaths::GetExtension(Path).ToLower();
	if (Kind == ENativeStudioFileKind::Image && Extension == TEXT("png") && B.Num() >= 8 &&
		B[0] == 0x89 && B[1] == 'P' && B[2] == 'N' && B[3] == 'G' && B[4] == 13 && B[5] == 10 && B[6] == 26 && B[7] == 10) File->Mime = TEXT("image/png");
	else if (Kind == ENativeStudioFileKind::Image && Extension != TEXT("png") && B.Num() >= 3 && B[0] == 0xff && B[1] == 0xd8 && B[2] == 0xff) File->Mime = TEXT("image/jpeg");
	else if (Kind == ENativeStudioFileKind::Audio && Extension == TEXT("wav") && B.Num() >= 12 &&
		FMemory::Memcmp(B.GetData(), "RIFF", 4) == 0 && FMemory::Memcmp(B.GetData() + 8, "WAVE", 4) == 0) File->Mime = TEXT("audio/wav");
	else if (Kind == ENativeStudioFileKind::Audio && Extension == TEXT("mp3") && B.Num() >= 3 &&
		(FMemory::Memcmp(B.GetData(), "ID3", 3) == 0 || (B[0] == 0xff && (B[1] & 0xe0) == 0xe0))) File->Mime = TEXT("audio/mpeg");
	if (File->Mime.IsEmpty()) { Result.Error = LOCTEXT("TheFileHeaderDoesNotMatchTheSelectedPngJpegOrWavMp3Forma2d03fc", "The file header does not match the selected PNG/JPEG or WAV/MP3 format."); return Result; }
	// This is a byte snapshot, not a decoder or a claim of provider acceptance.
	Result.File = File; return Result;
}
FNativeStudioPreparedUpload PrepareNativeStudioUpload(const FString& Model, const TSharedRef<FJsonObject>& Input,
	const FNativeStudioFiles& Files, TFunctionRef<bool()> Cancelled)
{
	FNativeStudioPreparedUpload Result;
	int64 Total = 0;
	for (const auto& Pair : Files)
	{
		if (Cancelled()) return Result;
		const auto& File = Pair.Value;
		const auto Kind = NativeStudioFileKind(Model, Pair.Key, TEXT("string"));
		if (!File || !Input->HasField(Pair.Key) || Kind == ENativeStudioFileKind::None || Kind != File->Kind || File->Bytes.IsEmpty() || File->Mime.IsEmpty())
		{ Result.Error = LOCTEXT("ALocalFileNoLongerMatchesTheSelectedModelFieldRemoveItAnc9f805", "A local file no longer matches the selected model field. Remove it and choose again."); return Result; }
		Total += File->Bytes.Num();
		if (Total > NativeStudioMaxFileBytes) { Result.Error = LOCTEXT("LocalFilesInOneStudioDraftMustTotalAtMost12Mib90bcd6", "Local files in one Studio draft must total at most 12 MiB."); return Result; }
	}
	// Input is a fresh private object transferred to this worker, never the UI draft.
	for (const auto& Pair : Files)
	{
		if (Cancelled()) return Result;
		const auto& File = Pair.Value;
		FString Uri = TEXT("data:") + File->Mime + TEXT(";base64,");
		Uri.Reserve(Uri.Len() + ((File->Bytes.Num() + 2) / 3) * 4);
		// Divisible-by-three chunks concatenate without interior base64 padding.
		for (int32 Offset = 0; Offset < File->Bytes.Num();)
		{
			if (Cancelled()) return Result;
			const int32 Count = FMath::Min(48 * 1024, File->Bytes.Num() - Offset);
			Uri += FBase64::Encode(File->Bytes.GetData() + Offset, Count); Offset += Count;
		}
		Input->SetStringField(Pair.Key, MoveTemp(Uri));
	}
	if (Cancelled()) return Result;
	auto Body = MakeShared<FJsonObject>(); Body->SetStringField(TEXT("model"), Model); Body->SetObjectField(TEXT("input"), Input);
	FString Json;
	if (!FJsonSerializer::Serialize(Body, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json)))
	{ Result.Error = LOCTEXT("TheGenerationInputCouldNotBeEncodedcfc203", "The generation input could not be encoded."); return Result; }
	if (Cancelled()) return Result;
	const FTCHARToUTF8 Utf8(*Json, Json.Len());
	if (Utf8.Length() > NativeStudioMaxPostBytes) { Result.Error = LOCTEXT("TheEncodedGenerationExceedsNeostackCloudS20MibRequestLimae25a7", "The encoded generation exceeds NeoStack Cloud's 20 MiB request limit. Use a smaller file or prompt."); return Result; }
	Result.Utf8.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	return Result;
}
}

#undef LOCTEXT_NAMESPACE
