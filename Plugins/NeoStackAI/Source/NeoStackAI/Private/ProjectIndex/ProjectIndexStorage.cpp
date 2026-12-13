// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ProjectIndex/ProjectIndexStorage.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "NativeChat/NativeChatJson.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/CriticalSection.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include <atomic>

namespace NeoStackProjectIndex
{
namespace ProjectIndexStoragePrivate
{
constexpr int64 MaxMetadataBytes = 128ll * 1024 * 1024;
constexpr int32 MaxManifestCharacters = 4096;
const TCHAR* ManifestName = TEXT("manifest-v2.json");
const TCHAR* LegacyNames[] = {TEXT("index.json"), TEXT("embeddings.bin"), TEXT("fileIndex.json")};
#if WITH_DEV_AUTOMATION_TESTS
std::atomic<EIndexStorageFailure> InjectFailure{EIndexStorageFailure::None};
bool Fails(EIndexStorageFailure Stage) { return InjectFailure.load() == Stage; }
#else
enum class EIndexStorageFailure : uint8 { Metadata, Vectors, Manifest, ClearFiles };
bool Fails(EIndexStorageFailure) { return false; }
#endif
FString Digest(const FString& Text)
{
 uint8 Bytes[20]; FSHA1::HashBuffer(*Text, Text.Len() * sizeof(TCHAR), Bytes); return BytesToHex(Bytes, UE_ARRAY_COUNT(Bytes));
}
bool NormalizeRoot(const FString& Input, FString& Root)
{
 if (Input.IsEmpty() || FPaths::IsRelative(Input)) return false;
 Root = FPaths::ConvertRelativePathToFull(Input); FPaths::NormalizeDirectoryName(Root);
 return FPaths::CollapseRelativeDirectories(Root) && !FPaths::IsDrive(Root) && Root.Len() > 3;
}
FString LockName(FString Root)
{
#if PLATFORM_WINDOWS
 Root.ToLowerInline();
#endif
 return TEXT("NeoStackProjectIndex-") + Digest(Root);
}
bool ValidGeneration(const FString& Value)
{
 if (Value.Len() != 32) return false;
 for (const TCHAR C : Value) if (!((C >= TEXT('0') && C <= TEXT('9')) || (C >= TEXT('a') && C <= TEXT('f')))) return false;
 return true;
}
FString MetadataPath(const FString& Root, const FString& Generation) { return Root / (TEXT("generation-") + Generation + TEXT(".json")); }
FString VectorPath(const FString& Root, const FString& Generation) { return Root / (TEXT("generation-") + Generation + TEXT(".f32")); }
bool WithinTokenBudget(const FString& Text, int64 Budget)
{
 bool InString = false, Escaped = false, Atom = false; int64 Tokens = 0;
 for (const TCHAR C : Text)
 {
  if (InString)
  {
   if (Escaped) Escaped = false;
   else if (C == TEXT('\\')) Escaped = true;
   else if (C == TEXT('"')) InString = false;
   continue;
  }
  if (C == TEXT('"')) { InString = true; Atom = false; ++Tokens; }
  else if (C == TEXT('{') || C == TEXT('[')) { Atom = false; ++Tokens; }
  else if (C == TEXT('}') || C == TEXT(']') || C == TEXT(',') || C == TEXT(':') || FChar::IsWhitespace(C)) Atom = false;
  else if (!Atom) { Atom = true; ++Tokens; }
  if (Tokens > Budget) return false;
 }
 return true;
}
bool ParseObject(const FString& Text, int32 MaxCharacters, TSharedPtr<FJsonObject>& Out,
 int64 TokenBudget = static_cast<int64>(MaxIndexChunks) * 12 + static_cast<int64>(MaxIndexSources) * 12 + 64)
{
 return NeoStackNativeChat::IsNativeJsonArgumentSafe(Text, MaxCharacters)
  && WithinTokenBudget(Text, TokenBudget)
  && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
}
FString Encode(const TSharedRef<FJsonObject>& Object)
{
 FString Text; auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
 FJsonSerializer::Serialize(Object, Writer); return Text;
}
bool Integer(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, int64 Min, int64 Max, int64& Out)
{
 double Number = 0;
 const auto Field = Object->TryGetField(Key);
 if (!Field || Field->Type != EJson::Number || !Field->TryGetNumber(Number) || !FMath::IsFinite(Number) || Number < Min || Number > Max
  || FMath::FloorToDouble(Number) != Number) return false;
 Out = static_cast<int64>(Number); return true;
}
bool BoundedString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, int32 Limit, FString& Out, bool AllowEmpty = false)
{
 const auto Field = Object->TryGetField(Key);
 return Field && Field->Type == EJson::String && Field->TryGetString(Out) && Out.Len() <= Limit && (AllowEmpty || !Out.IsEmpty());
}
bool Boolean(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, bool& Out)
{
 const auto Field = Object->TryGetField(Key); return Field && Field->Type == EJson::Boolean && Field->TryGetBool(Out);
}
bool NumericField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double& Out)
{
 const auto Field = Object->TryGetField(Key); return Field && Field->Type == EJson::Number && Field->TryGetNumber(Out) && FMath::IsFinite(Out);
}
bool ReadText(const FString& Path, int64 MaxBytes, FString& Text, FString* OutHash = nullptr)
{
 TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
 if (!Reader) return false;
 const int64 Size = Reader->TotalSize();
 if (Size < 0 || Size > MaxBytes || Size > MAX_int32) return false;
 TArray<uint8> Buffer; Buffer.SetNumUninitialized(static_cast<int32>(Size));
 if (Size) Reader->Serialize(Buffer.GetData(), Size);
 if (Reader->IsError() || !Reader->Close()) return false;
 if (OutHash)
 {
  FMD5 Hasher; Hasher.Update(Buffer.GetData(), Buffer.Num()); uint8 Bytes[16]; Hasher.Final(Bytes);
  *OutHash = BytesToHex(Bytes, UE_ARRAY_COUNT(Bytes));
 }
 FFileHelper::BufferToString(Text, Buffer.GetData(), Buffer.Num()); return true;
}
bool HashFile(const FString& Path, int64 MaxBytes, TFunctionRef<bool()> Cancelled, FString& Hash)
{
 TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
 if (!Reader || Reader->TotalSize() < 0 || Reader->TotalSize() > MaxBytes) return false;
 FMD5 Hasher; uint8 Buffer[64 * 1024];
 while (!Reader->AtEnd())
 {
  if (Cancelled()) return false;
  const int64 Count = FMath::Min<int64>(sizeof(Buffer), Reader->TotalSize() - Reader->Tell());
  Reader->Serialize(Buffer, Count); if (Reader->IsError()) return false;
  Hasher.Update(Buffer, static_cast<uint32>(Count));
 }
 uint8 Bytes[16]; Hasher.Final(Bytes); Hash = BytesToHex(Bytes, UE_ARRAY_COUNT(Bytes)); return Reader->Close();
}
struct FHead
{
 bool bSuccess = false, bExists = false, bCleared = false, bLegacy = false;
 FString Revision, Generation, MetadataHash, VectorHash, Error;
};
FHead ReadHead(const FString& Root, TFunctionRef<bool()> Cancelled)
{
 FHead Head; const FString Path = Root / ManifestName;
 if (!IFileManager::Get().FileExists(*Path))
 {
  if (IFileManager::Get().DirectoryExists(*Path)) { Head.Error = TEXT("Index manifest is not a readable file."); return Head; }
  FString LegacyRevision;
  for (const auto* Name : LegacyNames)
  {
   const FString Legacy = Root / Name;
   if (!IFileManager::Get().FileExists(*Legacy)) continue;
   FString Hash;
   if (!HashFile(Legacy, MaxIndexVectorValues * sizeof(float) + MaxMetadataBytes, Cancelled, Hash))
   { Head.Error = TEXT("Legacy index files are unreadable or exceed the supported size. They were preserved."); return Head; }
   Head.bLegacy = true; LegacyRevision += FString(Name) + Hash;
  }
  Head.bSuccess = true; Head.Revision = Head.bLegacy ? TEXT("legacy-") + Digest(LegacyRevision) : FString(); return Head;
 }
 FString Raw; TSharedPtr<FJsonObject> Object; int64 Version = 0;
 if (!ReadText(Path, MaxManifestCharacters * 4, Raw))
 { Head.Error = TEXT("Index manifest is unreadable or oversized. Existing data was preserved."); return Head; }
 Head.Revision = Digest(Raw); Head.bExists = true;
 if (!ParseObject(Raw, MaxManifestCharacters, Object, 32)
  || !Integer(Object, TEXT("version"), 2, 2, Version) || !Boolean(Object, TEXT("cleared"), Head.bCleared))
 { Head.Error = TEXT("Index manifest is unreadable or malformed. Existing data was preserved."); return Head; }
 if (!Head.bCleared && (!BoundedString(Object, TEXT("generation"), 32, Head.Generation) || !ValidGeneration(Head.Generation)
  || !BoundedString(Object, TEXT("metadataHash"), 32, Head.MetadataHash) || Head.MetadataHash.Len() != 32
  || !BoundedString(Object, TEXT("vectorHash"), 32, Head.VectorHash) || Head.VectorHash.Len() != 32))
 { Head.Error = TEXT("Index manifest has invalid generation metadata."); return Head; }
 Head.bSuccess = true; return Head;
}
bool ValidateData(const FIndexData& Data, FString& Error)
{
 const int64 Values = static_cast<int64>(Data.Chunks.Num()) * Data.Dimensions;
 if (Data.Model.IsEmpty() || Data.Model.Len() > 512 || Data.BuiltAt.Len() > 128 || Data.EmbeddingIdentity.IsEmpty() || Data.EmbeddingIdentity.Len() > 128 || Data.Dimensions < 1 || Data.Dimensions > MaxIndexDimensions
  || Data.Chunks.Num() > MaxIndexChunks || Values > MaxIndexVectorValues || Values != Data.Embeddings.Num() || Data.Files.Num() > MaxIndexSources)
 { Error = TEXT("Index counts, model or vector dimensions are invalid."); return false; }
 TMap<FString, const FChunk*> Chunks; int64 TextCharacters = 0;
 for (const auto& Chunk : Data.Chunks)
 {
  TextCharacters += Chunk.Text.Len();
  if (Chunk.Id.IsEmpty() || Chunk.Id.Len() > 256 || Chunks.Contains(Chunk.Id) || Chunk.SourcePath.IsEmpty() || Chunk.SourcePath.Len() > 4096
   || Chunk.SourceType.IsEmpty() || Chunk.SourceType.Len() > 64 || Chunk.Offset < 0 || TextCharacters > MaxIndexTextCharacters)
  { Error = TEXT("Index chunk metadata is invalid or exceeds supported limits."); return false; }
  Chunks.Add(Chunk.Id, &Chunk);
 }
 TSet<FString> Referenced;
 for (const auto& File : Data.Files)
 {
  if (File.Key.IsEmpty() || File.Key.Len() > 4096 || File.Value.Hash.Len() > 128 || File.Value.DiskPath.Len() > 4096
   || File.Value.SourceType.IsEmpty() || File.Value.SourceType.Len() > 64 || !FMath::IsFinite(File.Value.Mtime) || File.Value.ChunkIds.Num() > MaxIndexChunks)
  { Error = TEXT("Index file metadata is invalid."); return false; }
  for (const auto& Id : File.Value.ChunkIds)
  {
   const auto* Found = Chunks.Find(Id);
   if (!Found || Referenced.Contains(Id) || (*Found)->SourcePath != File.Key || (*Found)->SourceType != File.Value.SourceType)
   { Error = TEXT("Index file-to-chunk references do not match."); return false; }
   Referenced.Add(Id);
  }
 }
 if (Referenced.Num() != Data.Chunks.Num()) { Error = TEXT("Index has unreferenced chunks."); return false; }
 for (const float Value : Data.Embeddings) if (!FMath::IsFinite(Value)) { Error = TEXT("Index contains a nonfinite vector value."); return false; }
 return true;
}
TSharedRef<FJsonObject> EncodeData(const FIndexData& Data)
{
 auto Object = MakeShared<FJsonObject>(); Object->SetNumberField(TEXT("version"), 2);
 Object->SetStringField(TEXT("model"), Data.Model); Object->SetStringField(TEXT("builtAt"), Data.BuiltAt); Object->SetNumberField(TEXT("dimensions"), Data.Dimensions);
 Object->SetStringField(TEXT("embeddingIdentity"), Data.EmbeddingIdentity);
 TArray<TSharedPtr<FJsonValue>> Chunks;
 for (const auto& Chunk : Data.Chunks)
 {
  auto C = MakeShared<FJsonObject>(); C->SetStringField(TEXT("id"), Chunk.Id); C->SetStringField(TEXT("sourcePath"), Chunk.SourcePath);
  C->SetStringField(TEXT("sourceType"), Chunk.SourceType); C->SetStringField(TEXT("text"), Chunk.Text); C->SetNumberField(TEXT("offset"), Chunk.Offset);
  Chunks.Add(MakeShared<FJsonValueObject>(C));
 }
 Object->SetArrayField(TEXT("chunks"), Chunks); auto Files = MakeShared<FJsonObject>();
 for (const auto& File : Data.Files)
 {
  auto F = MakeShared<FJsonObject>(); F->SetStringField(TEXT("hash"), File.Value.Hash); F->SetStringField(TEXT("diskPath"), File.Value.DiskPath);
  F->SetStringField(TEXT("sourceType"), File.Value.SourceType); F->SetNumberField(TEXT("mtime"), File.Value.Mtime);
  TArray<TSharedPtr<FJsonValue>> Ids; for (const auto& Id : File.Value.ChunkIds) Ids.Add(MakeShared<FJsonValueString>(Id));
  F->SetArrayField(TEXT("chunkIds"), Ids); Files->SetObjectField(File.Key, F);
 }
 Object->SetObjectField(TEXT("files"), Files); return Object;
}
bool DecodeData(const FString& Raw, FIndexData& Data)
{
 TSharedPtr<FJsonObject> Object; int64 Number = 0;
 if (!ParseObject(Raw, static_cast<int32>(MaxMetadataBytes), Object) || !Integer(Object, TEXT("version"), 2, 2, Number)
  || !Integer(Object, TEXT("dimensions"), 1, MaxIndexDimensions, Number) || !BoundedString(Object, TEXT("model"), 512, Data.Model)
  || !BoundedString(Object, TEXT("builtAt"), 128, Data.BuiltAt, true)
  || !BoundedString(Object, TEXT("embeddingIdentity"), 128, Data.EmbeddingIdentity)) return false;
 Data.Dimensions = static_cast<int32>(Number);
 const TArray<TSharedPtr<FJsonValue>>* Chunks = nullptr; const TSharedPtr<FJsonObject>* Files = nullptr;
 if (!Object->TryGetArrayField(TEXT("chunks"), Chunks) || Chunks->Num() > MaxIndexChunks
  || !Object->TryGetObjectField(TEXT("files"), Files) || (*Files)->Values.Num() > MaxIndexSources) return false;
 int64 Characters = 0;
 for (const auto& Value : *Chunks)
 {
  const TSharedPtr<FJsonObject>* C = nullptr; FChunk Chunk;
  if (!Value.IsValid() || !Value->TryGetObject(C) || !BoundedString(*C, TEXT("id"), 256, Chunk.Id)
   || !BoundedString(*C, TEXT("sourcePath"), 4096, Chunk.SourcePath) || !BoundedString(*C, TEXT("sourceType"), 64, Chunk.SourceType)
   || !BoundedString(*C, TEXT("text"), static_cast<int32>(MaxIndexTextCharacters), Chunk.Text, true)
   || !Integer(*C, TEXT("offset"), 0, MAX_int32, Number)) return false;
  Characters += Chunk.Text.Len(); if (Characters > MaxIndexTextCharacters) return false;
  Chunk.Offset = static_cast<int32>(Number); Data.Chunks.Add(MoveTemp(Chunk));
 }
 for (const auto& Pair : (*Files)->Values)
 {
  const TSharedPtr<FJsonObject>* F = nullptr; const TArray<TSharedPtr<FJsonValue>>* Ids = nullptr; FFileRecord Record;
  if (Pair.Key.Len() > 4096 || !Pair.Value.IsValid() || !Pair.Value->TryGetObject(F)
   || !BoundedString(*F, TEXT("hash"), 128, Record.Hash, true) || !BoundedString(*F, TEXT("diskPath"), 4096, Record.DiskPath, true)
   || !BoundedString(*F, TEXT("sourceType"), 64, Record.SourceType) || !NumericField(*F, TEXT("mtime"), Record.Mtime)
   || !(*F)->TryGetArrayField(TEXT("chunkIds"), Ids) || Ids->Num() > MaxIndexChunks) return false;
  for (const auto& Id : *Ids) { FString Text; if (!Id.IsValid() || Id->Type != EJson::String || !Id->TryGetString(Text) || Text.Len() > 256) return false; Record.ChunkIds.Add(MoveTemp(Text)); }
  Data.Files.Add(FString(*Pair.Key), MoveTemp(Record));
 }
 return true;
}
bool WriteVectors(const FString& Path, const TArray<float>& Values, TFunctionRef<bool()> Cancelled)
{
 TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*Path)); if (!Writer) return false;
 for (int32 Offset = 0; Offset < Values.Num(); Offset += 16384)
 {
  if (Cancelled()) return false;
  Writer->Serialize(const_cast<float*>(Values.GetData()) + Offset, FMath::Min(16384, Values.Num() - Offset) * sizeof(float));
  if (Writer->IsError()) return false;
 }
 return Writer->Close();
}
bool DeleteOwnedFile(const FString& Path)
{
 if (IFileManager::Get().DirectoryExists(*Path)) return false;
 return !IFileManager::Get().FileExists(*Path) || IFileManager::Get().Delete(*Path, true, false, true);
}
bool DeleteGeneration(const FString& Root, const FString& Generation)
{
 if (Generation.IsEmpty()) return true;
 if (!ValidGeneration(Generation)) return false;
 const bool Metadata = DeleteOwnedFile(MetadataPath(Root, Generation)); const bool Vectors = DeleteOwnedFile(VectorPath(Root, Generation));
 return Metadata && Vectors;
}
bool ClearOwnedGenerations(const FString& Root)
{
 // A prior clear may have committed its tombstone before cleanup failed. Find
 // only our exact flat filenames so retry also removes those orphaned files.
 TArray<FString> Names; bool WithinLimit = true;
 const bool Enumerated = IFileManager::Get().IterateDirectory(*Root, [&](const TCHAR* Filename, bool IsDirectory)
 {
  if (IsDirectory) return true;
  const FString Name = FPaths::GetCleanFilename(Filename);
  if (!Name.StartsWith(TEXT("generation-"))) return true;
  const FString Extension = FPaths::GetExtension(Name);
  const FString Generation = FPaths::GetBaseFilename(Name).RightChop(11);
  if ((Extension != TEXT("json") && Extension != TEXT("f32")) || !ValidGeneration(Generation)) return true;
  if (Names.Num() >= 10000) { WithinLimit = false; return false; }
  Names.Add(Name); return true;
 });
 bool Removed = WithinLimit && Enumerated;
 for (const auto& Name : Names) Removed = DeleteOwnedFile(Root / Name) && Removed;
 return Removed;
}
}
#if WITH_DEV_AUTOMATION_TESTS
void SetIndexStorageFailureForTest(EIndexStorageFailure Failure) { ProjectIndexStoragePrivate::InjectFailure.store(Failure); }
#endif

FIndexReadResult ReadIndex(const FString& InputRoot, TFunctionRef<bool()> IsCancelled)
{
 using namespace ProjectIndexStoragePrivate;
 FIndexReadResult Result; FString Root;
 if (!NormalizeRoot(InputRoot, Root)) { Result.Error = TEXT("Index directory must be an absolute owned directory."); return Result; }
 FSystemWideCriticalSection Lock(LockName(Root), FTimespan::FromSeconds(1));
 if (!Lock.IsValid()) { Result.Error = TEXT("Another editor is updating this project index. Try again."); return Result; }
 const auto Head = ReadHead(Root, IsCancelled); Result.Revision = Head.Revision;
 if (!Head.bSuccess || IsCancelled()) { Result.Error = IsCancelled() ? TEXT("Index read cancelled.") : Head.Error; return Result; }
 if (Head.bLegacy)
 { Result.bSuccess = true; Result.bRequiresRebuild = true; Result.Error = TEXT("A legacy index is present. Rebuild explicitly to use the checked index format; its files are preserved."); return Result; }
 if (!Head.bExists || Head.bCleared) { Result.bSuccess = true; return Result; }
 FString MetadataHash, VectorHash, Raw;
 const FString Metadata = MetadataPath(Root, Head.Generation), Vectors = VectorPath(Root, Head.Generation);
 if (IsCancelled() || !ReadText(Metadata, MaxMetadataBytes, Raw, &MetadataHash) || MetadataHash != Head.MetadataHash
  || !DecodeData(Raw, Result.Data))
 { Result.Error = TEXT("Index generation is incomplete, unreadable or corrupt. Existing files were preserved."); return Result; }
 const int64 Count = static_cast<int64>(Result.Data.Chunks.Num()) * Result.Data.Dimensions;
 TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Vectors, FILEREAD_Silent));
 if (Count > MaxIndexVectorValues || !Reader || Reader->TotalSize() != Count * sizeof(float))
 { Result.Error = TEXT("Index vector size does not match metadata."); return Result; }
 Result.Data.Embeddings.SetNumUninitialized(static_cast<int32>(Count));
 FMD5 VectorHasher;
 for (int32 Offset = 0; Offset < Count; Offset += 16384)
 {
  if (IsCancelled()) { Result.Error = TEXT("Index read cancelled."); return Result; }
  const int64 Bytes = FMath::Min<int64>(16384, Count - Offset) * sizeof(float);
  Reader->Serialize(Result.Data.Embeddings.GetData() + Offset, Bytes);
  if (Reader->IsError()) { Result.Error = TEXT("Index vectors could not be read."); return Result; }
  VectorHasher.Update(reinterpret_cast<const uint8*>(Result.Data.Embeddings.GetData() + Offset), static_cast<uint32>(Bytes));
 }
 uint8 HashBytes[16]; VectorHasher.Final(HashBytes); VectorHash = BytesToHex(HashBytes, UE_ARRAY_COUNT(HashBytes));
 if (VectorHash != Head.VectorHash) { Result.Error = TEXT("Index vector checksum does not match its committed generation."); return Result; }
 if (!Reader->Close() || !ValidateData(Result.Data, Result.Error) || IsCancelled())
 { if (Result.Error.IsEmpty()) Result.Error = TEXT("Index read could not complete."); return Result; }
 Result.Data.Generation = Head.Generation; Result.SizeBytes = IFileManager::Get().FileSize(*Metadata) + IFileManager::Get().FileSize(*Vectors);
 Result.bFound = Result.bSuccess = true; return Result;
}

FIndexWriteResult PublishIndex(const FString& InputRoot, const FIndexData& Data, const FString& ExpectedRevision,
 TFunctionRef<bool()> IsCancelled, TFunctionRef<bool()> TryBeginCommit)
{
 using namespace ProjectIndexStoragePrivate;
 FIndexWriteResult Result; FString Root;
 if (!NormalizeRoot(InputRoot, Root) || !ValidateData(Data, Result.Error))
 { if (Result.Error.IsEmpty()) Result.Error = TEXT("Invalid index directory."); return Result; }
 if (IsCancelled()) { Result.Error = TEXT("Index build cancelled."); return Result; }
 // Generation creation and clear share this worker-only cross-process lock.
 // A successful clear cannot race a publisher creating untracked files behind it.
 FSystemWideCriticalSection Lock(LockName(Root), FTimespan::FromSeconds(1));
 if (!Lock.IsValid()) { Result.Error = TEXT("Another editor is updating this project index. Try again."); return Result; }
 const auto Head = ReadHead(Root, IsCancelled);
 if (!Head.bSuccess || Head.Revision != ExpectedRevision)
 { Result.bConflict = Head.bSuccess; Result.Error = Head.bSuccess ? TEXT("Project index changed in another operation. Reload before rebuilding.") : Head.Error; return Result; }
 auto& Files = IFileManager::Get();
 if (!Files.MakeDirectory(*Root, true)) { Result.Error = TEXT("Index directory is unavailable."); return Result; }
 const FString Generation = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
 const FString Metadata = MetadataPath(Root, Generation), Vectors = VectorPath(Root, Generation);
 auto Cleanup = [&] { DeleteGeneration(Root, Generation); };
 FString Raw = Encode(EncodeData(Data)), MetadataHash, VectorHash;
 if (Raw.Len() > MaxMetadataBytes || Fails(EIndexStorageFailure::Metadata) || IsCancelled()
  || !FFileHelper::SaveStringToFile(Raw, *Metadata, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
  || !HashFile(Metadata, MaxMetadataBytes, IsCancelled, MetadataHash))
 { Cleanup(); Result.Error = TEXT("Index metadata could not be saved. Previous index was preserved."); return Result; }
 if (Fails(EIndexStorageFailure::Vectors) || !WriteVectors(Vectors, Data.Embeddings, IsCancelled)
  || !HashFile(Vectors, MaxIndexVectorValues * sizeof(float), IsCancelled, VectorHash))
 { Cleanup(); Result.Error = TEXT("Index vectors could not be saved. Previous index was preserved."); return Result; }
 if (IsCancelled() || Fails(EIndexStorageFailure::Manifest) || !TryBeginCommit())
 { Cleanup(); Result.Error = TEXT("Index publication cancelled or unavailable. Previous index was preserved."); return Result; }
 auto Manifest = MakeShared<FJsonObject>(); Manifest->SetNumberField(TEXT("version"), 2); Manifest->SetBoolField(TEXT("cleared"), false);
 Manifest->SetStringField(TEXT("generation"), Generation); Manifest->SetStringField(TEXT("metadataHash"), MetadataHash); Manifest->SetStringField(TEXT("vectorHash"), VectorHash);
 const FString Encoded = Encode(Manifest);
 if (!NeoStackSettingsPersistence::WriteChecked(Root / ManifestName, Encoded, Result.Error)) { Cleanup(); return Result; }
 Result.bCommitted = Result.bSuccess = true; Result.Revision = Digest(Encoded);
 Result.SizeBytes = Files.FileSize(*Metadata) + Files.FileSize(*Vectors);
 // The old active generation becomes unreachable only after publication. A
 // cleanup failure does not undo a successful new index; report retained data.
 if (!DeleteGeneration(Root, Head.Generation)) Result.Error = TEXT("Index is ready; previous generation files could not be removed.");
 return Result;
}

FIndexWriteResult ClearIndex(const FString& InputRoot, const FString& ExpectedRevision, TFunctionRef<bool()> TryBeginCommit)
{
 using namespace ProjectIndexStoragePrivate;
 FIndexWriteResult Result; FString Root;
 if (!NormalizeRoot(InputRoot, Root)) { Result.Error = TEXT("Invalid index directory."); return Result; }
 FSystemWideCriticalSection Lock(LockName(Root), FTimespan::FromSeconds(1));
 if (!Lock.IsValid()) { Result.Error = TEXT("Another editor is updating this project index. Try again."); return Result; }
 const auto Head = ReadHead(Root, [] { return false; });
 // Explicit Clear can recover a malformed but readable manifest. Build cannot
 // overwrite it. Its exact raw digest still protects against stale callers.
 if ((!Head.bSuccess && (!Head.bExists || Head.Revision.IsEmpty())) || Head.Revision != ExpectedRevision)
 { Result.bConflict = Head.bSuccess; Result.Error = Head.bSuccess ? TEXT("Project index changed. Reload before clearing.") : Head.Error; return Result; }
 if (!TryBeginCommit()) { Result.Error = TEXT("Index clear was cancelled."); return Result; }
 auto Manifest = MakeShared<FJsonObject>(); Manifest->SetNumberField(TEXT("version"), 2); Manifest->SetBoolField(TEXT("cleared"), true);
 Manifest->SetStringField(TEXT("clearId"), FGuid::NewGuid().ToString(EGuidFormats::Digits)); const FString Encoded = Encode(Manifest);
 if (!NeoStackSettingsPersistence::WriteChecked(Root / ManifestName, Encoded, Result.Error)) return Result;
 Result.bCommitted = true; Result.Revision = Digest(Encoded);
 bool Removed = !Fails(EIndexStorageFailure::ClearFiles);
 if (Removed) Removed = ClearOwnedGenerations(Root);
 for (const auto* Name : LegacyNames) if (!Fails(EIndexStorageFailure::ClearFiles)) Removed = DeleteOwnedFile(Root / Name) && Removed;
 Result.bSuccess = Removed;
 if (!Removed) Result.Error = TEXT("Index is inactive, but some index files could not be removed. Settings and source files were preserved.");
 return Result;
}

FEmbeddingResult ValidateEmbeddingResponse(const FString& Json, int32 ExpectedCount, int32 Dimensions)
{
 using namespace ProjectIndexStoragePrivate;
 FEmbeddingResult Result;
 if (ExpectedCount < 1 || ExpectedCount > EmbeddingBatchSize || Dimensions < 1 || Dimensions > MaxIndexDimensions
  || static_cast<int64>(ExpectedCount) * Dimensions > MaxIndexVectorValues)
 { Result.Error = TEXT("Embedding request dimensions or count are invalid."); return Result; }
 TSharedPtr<FJsonObject> Object; const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
 const int64 TokenBudget = static_cast<int64>(ExpectedCount) * (Dimensions + 8) + 32;
 if (!ParseObject(Json, 32 * 1024 * 1024, Object, TokenBudget) || !Object->TryGetArrayField(TEXT("data"), Entries) || Entries->Num() != ExpectedCount)
 { Result.Error = TEXT("Embedding response did not contain the requested number of vectors."); return Result; }
 TArray<bool> Seen; Seen.Init(false, ExpectedCount); Result.Values.SetNumZeroed(ExpectedCount * Dimensions);
 for (const auto& Entry : *Entries)
 {
  const TSharedPtr<FJsonObject>* Value = nullptr; const TArray<TSharedPtr<FJsonValue>>* Vector = nullptr; int64 Index = 0;
  if (!Entry.IsValid() || !Entry->TryGetObject(Value) || !Integer(*Value, TEXT("index"), 0, ExpectedCount - 1, Index)
   || Seen[static_cast<int32>(Index)] || !(*Value)->TryGetArrayField(TEXT("embedding"), Vector) || Vector->Num() != Dimensions)
  { Result.Error = TEXT("Embedding response has missing, duplicate or invalid indices/dimensions."); Result.Values.Reset(); return Result; }
  Seen[static_cast<int32>(Index)] = true;
  for (int32 I = 0; I < Dimensions; ++I)
  {
   double Number = 0;
   if (!(*Vector)[I].IsValid() || (*Vector)[I]->Type != EJson::Number || !(*Vector)[I]->TryGetNumber(Number) || !FMath::IsFinite(Number)
    || Number > MAX_flt || Number < -MAX_flt)
   { Result.Error = TEXT("Embedding response contains invalid numeric values."); Result.Values.Reset(); return Result; }
   Result.Values[static_cast<int32>(Index) * Dimensions + I] = static_cast<float>(Number);
  }
 }
 Result.bSuccess = true; return Result;
}
}
