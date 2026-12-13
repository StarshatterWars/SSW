// Copyright 2026 Betide Studio. All Rights Reserved.
#include "CrashReports/NativeCrashUploadReceipts.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "NSAICrashReporter.h"
#include "NativeChat/NativeChatJson.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <sys/stat.h>
#include <cerrno>
#endif

namespace NeoStackCrashReports
{
namespace
{
constexpr int32 MaxReceiptBytes = 64 * 1024;
constexpr TCHAR Owner[] = TEXT("neostack-native-crash-uploads-v1");
FString ReceiptPath(const FString& HistoryPath) { return HistoryPath + TEXT(".uploads.json"); }
bool ValidHash(const FString& Value)
{
 if (Value.Len() != 40) return false;
 for (TCHAR C : Value) if (!FChar::IsHexDigit(C)) return false;
 return true;
}
}
FUploadReceiptRead ReadUploadReceipts(const FString& HistoryPath, TFunctionRef<bool()> IsCancelled)
{
 FUploadReceiptRead Result;
 if (IsCancelled()) return Result;
 auto& Files = IPlatformFile::GetPlatformPhysical(); const FString Path = ReceiptPath(HistoryPath);
 if (Files.IsSymlink(*Path) == ESymlinkResult::Symlink || Files.DirectoryExists(*Path)) return Result;
 TUniquePtr<IFileHandle> File(Files.OpenRead(*Path));
 if (!File)
 {
  // FileExists(false) also covers denied access. Only proven absence is writable.
#if PLATFORM_WINDOWS
  if (::GetFileAttributesW(*Path) == INVALID_FILE_ATTRIBUTES)
  { const DWORD Error = ::GetLastError(); Result.bWritable = Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND; }
#else
  struct stat Stat;
  if (::lstat(TCHAR_TO_UTF8(*Path), &Stat) != 0) Result.bWritable = errno == ENOENT;
#endif
  return Result;
 }
 const int64 Size = File->Size();
 if (Size <= 0 || Size > MaxReceiptBytes) return Result;
 TArray<uint8> Bytes; Bytes.SetNumUninitialized(static_cast<int32>(Size));
 if (!File->Read(Bytes.GetData(), Size) || IsCancelled() || Files.FileSize(*Path) != Size) return Result;
 FString Json; FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num());
 if (!NeoStackNativeChat::IsNativeJsonArgumentSafe(Json, MaxReceiptBytes)) return Result;
 TSharedPtr<FJsonObject> Root; const TArray<TSharedPtr<FJsonValue>>* Values = nullptr; FString ActualOwner;
 if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root
  || !Root->TryGetStringField(TEXT("owner"), ActualOwner) || !ActualOwner.Equals(Owner, ESearchCase::CaseSensitive)
  || !Root->TryGetArrayField(TEXT("receipts"), Values) || Values->Num() > FManualReportService::MaxReceipts) return Result;
 for (const auto& Value : *Values)
 {
  if (IsCancelled() || !Value || Value->Type != EJson::Object) return {};
  const auto Object = Value->AsObject(); FStoredUploadReceipt Entry; FString Id; double Code = 0;
  if (!Object || !Object->TryGetStringField(TEXT("crashId"), Entry.CrashId) || Entry.CrashId.IsEmpty() || Entry.CrashId.Len() >= 260
   || !Object->TryGetStringField(TEXT("historyIdentity"), Entry.HistoryIdentity) || !ValidHash(Entry.HistoryIdentity)
   || !Object->TryGetStringField(TEXT("requestId"), Id) || !FGuid::ParseExact(Id, EGuidFormats::Digits, Entry.Receipt.Id)
   || !Entry.Receipt.Id.IsValid() || !Object->HasTypedField<EJson::Number>(TEXT("httpStatus"))
   || !Object->TryGetNumberField(TEXT("httpStatus"), Code) || Code < 200 || Code > 299 || FMath::TruncToDouble(Code) != Code) return {};
  for (TCHAR C : Entry.CrashId) if (C < 32 || C > 126 || FString(TEXT("/\\:<>\"|?*")).Contains(FString::Chr(C))) return {};
  if (Result.Records.ContainsByPredicate([&](const auto& Prior) { return Prior.CrashId.Equals(Entry.CrashId, ESearchCase::CaseSensitive)
   && Prior.HistoryIdentity.Equals(Entry.HistoryIdentity, ESearchCase::CaseSensitive); })) return {};
  Entry.Receipt.State = EManualReportState::Sent; Entry.Receipt.HttpStatus = static_cast<int32>(Code); Entry.Receipt.bReceiptRecorded = true;
  Entry.Receipt.Message = TEXT("Sent to the report service.");
  Result.Records.Add(MoveTemp(Entry));
 }
 Result.bWritable = true; return Result;
}
bool SaveUploadReceipt(const FString& HistoryPath, const FString& CrashId, const FString& HistoryIdentity,
 const FManualReportReceipt& Receipt, TFunctionRef<bool()> IsCancelled)
{
 if (IsCancelled() || Receipt.State != EManualReportState::Sent || Receipt.HttpStatus < 200 || Receipt.HttpStatus > 299) return false;
 const uint64 Generation = FNSAICrashReporter::GetCrashHistoryWriteGeneration();
 if ((Generation & 1) != 0) return false;
 const auto History = FNSAICrashReporter::ReadCrashHistoryFile(HistoryPath, IsCancelled);
 if (History.State != ENSAICrashHistoryReadState::Readable || IsCancelled()
  || !CrashHistoryIdentity(History.Json).Equals(HistoryIdentity, ESearchCase::CaseSensitive)) return false;
 auto Existing = ReadUploadReceipts(HistoryPath, IsCancelled);
 if (!Existing.bWritable || IsCancelled()) return false;
 // Preserve all receipts for the current exact source. Old source generations
 // cannot describe a current row and are retired instead of growing forever.
 Existing.Records.RemoveAll([&](const auto& Entry) { return !Entry.HistoryIdentity.Equals(HistoryIdentity, ESearchCase::CaseSensitive); });
 if (const auto* Prior = Existing.Records.FindByPredicate([&](const auto& Entry) { return Entry.CrashId.Equals(CrashId, ESearchCase::CaseSensitive); }))
  return Prior->Receipt.Id == Receipt.Id;
 if (Existing.Records.Num() >= FManualReportService::MaxReceipts) return false;
 Existing.Records.Add({CrashId, HistoryIdentity, Receipt});
 TArray<TSharedPtr<FJsonValue>> Values;
 for (const auto& Entry : Existing.Records)
 {
  const auto Object = MakeShared<FJsonObject>(); Object->SetStringField(TEXT("crashId"), Entry.CrashId);
  Object->SetStringField(TEXT("historyIdentity"), Entry.HistoryIdentity);
  Object->SetStringField(TEXT("requestId"), Entry.Receipt.Id.ToString(EGuidFormats::Digits));
  Object->SetNumberField(TEXT("httpStatus"), Entry.Receipt.HttpStatus); Values.Add(MakeShared<FJsonValueObject>(Object));
 }
 const auto Root = MakeShared<FJsonObject>(); Root->SetStringField(TEXT("owner"), Owner); Root->SetArrayField(TEXT("receipts"), Values);
 FString Json; FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Json));
 if (FTCHARToUTF8(*Json).Length() > MaxReceiptBytes || IsCancelled() || Generation != FNSAICrashReporter::GetCrashHistoryWriteGeneration()) return false;
 // Service serializes its one writer. External editors/processes are not locked:
 // this is exact observed-source admission, not a cross-process filesystem CAS.
 FString Error; return NeoStackSettingsPersistence::WriteChecked(ReceiptPath(HistoryPath), Json, Error);
}
}
