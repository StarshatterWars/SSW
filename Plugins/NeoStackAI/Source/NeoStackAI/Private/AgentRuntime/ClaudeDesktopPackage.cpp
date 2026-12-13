// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ClaudeDesktopPackage.h"
#include "Misc/EngineVersionComparison.h"
#include "Dom/JsonObject.h"
#include "FileUtilities/ZipArchiveReader.h"
#include "FileUtilities/ZipArchiveWriter.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <shlwapi.h>
#include <shellapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackClaudeDesktop
{
namespace
{
constexpr int32 MaxBinary = 64 * 1024 * 1024, MaxZip = MaxBinary + 65536;
// Shared release/native resources. Packaging tests enforce these source pins.
constexpr const TCHAR* TemplateSha = TEXT("853c05a749a504098e1a0aeb036ecdf6b311dbaf691cd7bc96257f266bbc614d");
constexpr const TCHAR* LicenseSha = TEXT("e6e35429aeb581860fed32b514712f4bfa6fef8ab2ced9f5f02374496f912dc1");
bool Same(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
FString Hash(const TArray<uint8>& Bytes)
{
	uint8 Out[SHA256_DIGEST_LENGTH], Empty = 0;
	SHA256(Bytes.IsEmpty() ? &Empty : Bytes.GetData(), size_t(Bytes.Num()), Out);
	return BytesToHex(Out, SHA256_DIGEST_LENGTH).ToLower();
}
TArray<uint8> Utf8(const FString& Text)
{
	FTCHARToUTF8 Encoded(*Text, Text.Len()); TArray<uint8> Out;
	Out.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length()); return Out;
}
bool Hex(const FString& Text, int32 N)
{
	if (Text.Len() != N) return false;
	for (TCHAR C : Text) if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f'))) return false;
	return true;
}
bool Version(const FString& Text)
{
	if (Text.IsEmpty() || Text.Len() > 64) return false;
	TArray<FString> Parts; Text.ParseIntoArray(Parts, TEXT("."), false);
	if (Parts.Num() != 3) return false;
	for (const FString& P : Parts)
	{
		if (P.IsEmpty() || (P.Len() > 1 && P[0] == '0')) return false;
		for (TCHAR C : P) if (C < '0' || C > '9') return false;
	}
	return true;
}
// Native Chat packaging currently admits Windows x64, exactly like its bundled
// artifact. A file observation alone is never used as PE executable evidence.
bool Executable(const TArray<uint8>& B)
{
	if (B.Num() < 64 || B.Num() > MaxBinary || B[0] != 'M' || B[1] != 'Z') return false;
	auto U16 = [&](int32 I) { return uint16(B[I]) | (uint16(B[I + 1]) << 8); };
	auto U32 = [&](int32 I) { return uint32(B[I]) | (uint32(B[I + 1]) << 8) | (uint32(B[I + 2]) << 16) | (uint32(B[I + 3]) << 24); };
	const uint32 P = U32(60);
	if (P > uint32(B.Num() - 24) || U32(int32(P)) != 0x00004550 || U16(int32(P) + 4) != 0x8664) return false;
	const int32 O = int32(P) + 24, Size = U16(int32(P) + 20), Flags = U16(int32(P) + 22);
	return Size >= 112 && Size <= B.Num() - O && U16(O) == 0x20b && (Flags & 2) && !(Flags & 0x2000)
		&& (U16(O + 68) == 2 || U16(O + 68) == 3);
}
bool Catalog(const TArray<uint8>& Data, const TArray<uint8>& Binary, FString& OutVersion, TArray<uint8>& Canonical)
{
	if (Data.IsEmpty() || Data.Num() > 8192 || !Executable(Binary)) return false;
	FString Text; FFileHelper::BufferToString(Text, Data.GetData(), Data.Num());
	if (Utf8(Text) != Data) return false;
	auto Tokens = TJsonReaderFactory<>::Create(Text); EJsonNotation N; int32 Depth = 0; TSet<FString> Keys;
	while (Tokens->ReadNext(N))
	{
		if (N == EJsonNotation::ObjectStart) { if (++Depth != 1) return false; }
		else if (N == EJsonNotation::ObjectEnd) --Depth;
		else if (N == EJsonNotation::ArrayStart || N == EJsonNotation::ArrayEnd || N == EJsonNotation::Error) return false;
		else { const FString K = Tokens->GetIdentifier(); if (Depth != 1 || Keys.Contains(K)) return false; Keys.Add(K); }
	}
	TSharedPtr<FJsonObject> J;
	if (Depth || Keys.Num() != 10 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), J) || !J) return false;
	for (const TCHAR* K : {TEXT("id"), TEXT("platform"), TEXT("version"), TEXT("sourceCommit"), TEXT("sourceTreeSha256"), TEXT("executable"), TEXT("sha256")})
		if (!J->HasTypedField<EJson::String>(K)) return false;
	if (!J->HasTypedField<EJson::Number>(TEXT("schemaVersion")) || J->GetNumberField(TEXT("schemaVersion")) != 1
		|| !J->HasTypedField<EJson::Number>(TEXT("sizeBytes")) || J->GetNumberField(TEXT("sizeBytes")) != Binary.Num()
		|| !J->HasTypedField<EJson::Boolean>(TEXT("sourceDirty")) || J->GetBoolField(TEXT("sourceDirty"))
		|| !Same(J->GetStringField(TEXT("id")), TEXT("neostack-connect"))
		|| !Same(J->GetStringField(TEXT("platform")), TEXT("win32-x64"))
		|| !Same(J->GetStringField(TEXT("executable")), TEXT("neostack-bridge.exe"))
		|| !Hex(J->GetStringField(TEXT("sourceCommit")), 40) || !Hex(J->GetStringField(TEXT("sourceTreeSha256")), 64)
		|| !Same(J->GetStringField(TEXT("sha256")), Hash(Binary))) return false;
	OutVersion = J->GetStringField(TEXT("version")); if (!Version(OutVersion)) return false;
	// Canonical sorted, two-space, LF catalog encoding. Only strictly admitted
	// numeric/digest/version fields enter these JSON strings.
	Canonical = Utf8(FString::Printf(TEXT("{\n  \"executable\": \"neostack-bridge.exe\",\n  \"id\": \"neostack-connect\",\n  \"platform\": \"win32-x64\",\n  \"schemaVersion\": 1,\n  \"sha256\": \"%s\",\n  \"sizeBytes\": %d,\n  \"sourceCommit\": \"%s\",\n  \"sourceDirty\": false,\n  \"sourceTreeSha256\": \"%s\",\n  \"version\": \"%s\"\n}\n"),
		*J->GetStringField(TEXT("sha256")), Binary.Num(), *J->GetStringField(TEXT("sourceCommit")), *J->GetStringField(TEXT("sourceTreeSha256")), *OutVersion));
	return true;
}

// Writer and reader own separate handles on the same private immutable bytes.
// We never pass an external ZIP to the reader or allocate from its advertised sizes.
class FMemoryHandle final : public IFileHandle
{
public:
	FMemoryHandle(TArray<uint8>& InBytes, bool bInWrite) : Bytes(InBytes), bWrite(bInWrite) {}
	int64 Tell() override { return Position; }
	int64 Size() override { return Bytes.Num(); }
	bool Seek(int64 P) override { if (P < 0 || P > Bytes.Num()) return false; Position = P; return true; }
	bool SeekFromEnd(int64 P = 0) override { return P <= 0 && Seek(Bytes.Num() + P); }
	bool Read(uint8* Out, int64 Count) override { if (!ReadAt(Out, Count, Position)) return false; Position += Count; return true; }
	bool ReadAt(uint8* Out, int64 Count, int64 Offset) override
	{
		if (Count < 0 || Offset < 0 || Offset > Bytes.Num() || Count > Bytes.Num() - Offset) return false;
		if (Count) FMemory::Memcpy(Out, Bytes.GetData() + Offset, Count); return true;
	}
	bool Write(const uint8* In, int64 Count) override
	{
		if (!bWrite || Count < 0 || Count > MaxZip - Position) return false;
		const int32 End = int32(Position + Count); if (End > Bytes.Num()) Bytes.SetNumUninitialized(End);
		if (Count) FMemory::Memcpy(Bytes.GetData() + Position, In, Count); Position = End; return true;
	}
	bool Flush(bool = false) override { return true; }
	bool Truncate(int64 N) override { if (!bWrite || N < 0 || N > MaxZip) return false; Bytes.SetNum(int32(N)); Position = FMath::Min(Position, N); return true; }
private:
	TArray<uint8>& Bytes; int64 Position = 0; bool bWrite;
};

bool Build(const TArray<uint8>& CatalogBytes, const TArray<uint8>& Binary, const TArray<uint8>& Template,
	const TArray<uint8>& License, TArray<uint8>& Zip, FString& OutVersion, FString& OutCatalogSha, FString& Error, TFunctionRef<bool()> Cancel)
{
	Zip.Reset();
	if (Cancel()) return false;
	TArray<uint8> CanonicalCatalog;
	if (!Catalog(CatalogBytes, Binary, OutVersion, CanonicalCatalog)) { Error = TEXT("The bundled connector catalog or executable is invalid. Repair or update NeoStack."); return false; }
	OutCatalogSha = Hash(CanonicalCatalog);
	if (!Same(Hash(Template), TemplateSha) || !Same(Hash(License), LicenseSha))
	{ Error = TEXT("The bundled Desktop Chat package metadata is missing or changed. Repair or update NeoStack."); return false; }
	FString Text; FFileHelper::BufferToString(Text, Template.GetData(), Template.Num());
	Text.ReplaceInline(TEXT("@VERSION@"), *OutVersion, ESearchCase::CaseSensitive);
	Text.ReplaceInline(TEXT("@EXECUTABLE@"), TEXT("neostack-bridge.exe"), ESearchCase::CaseSensitive);
	Text.ReplaceInline(TEXT("@PLATFORM@"), TEXT("win32"), ESearchCase::CaseSensitive);
	const auto Manifest = Utf8(Text);
	const TCHAR* Names[] = {TEXT("BINARY-LICENSE.txt"), TEXT("bin/neostack-bridge.exe"), TEXT("manifest.json"), TEXT("neostack-connect.json")};
	const TArray<uint8>* Contents[] = {&License, &Binary, &Manifest, &CanonicalCatalog};
	{
#if UE_VERSION_OLDER_THAN(5, 6, 0)
		FZipArchiveWriter Writer(new FMemoryHandle(Zip, true));
#else
		FZipArchiveWriter Writer(new FMemoryHandle(Zip, true), EZipArchiveOptions::None);
#endif
		for (int32 I = 0; I < 4; ++I)
		{
			if (Cancel()) return false;
			Writer.AddFile(Names[I], *Contents[I], FDateTime(2020, 1, 1));
		}
	}
	if (Cancel()) return false;
	FZipArchiveReader Reader(new FMemoryHandle(Zip, false));
	if (!Reader.IsValid() || Reader.GetFileNames().Num() != 4) { Error = TEXT("The Desktop Chat package could not be verified."); return false; }
	for (int32 I = 0; I < 4; ++I)
	{
		TArray<uint8> Readback;
		if (Cancel()) return false;
		if (!Reader.TryReadFile(Names[I], Readback) || Readback != *Contents[I])
		{ Error = TEXT("The Desktop Chat package contents did not match their source."); return false; }
	}
	return true;
}

bool LocalPath(const FString& Path, bool bAllowReparse = false)
{
#if PLATFORM_WINDOWS
	if (Path.Len() < 3 || Path.Len() > 4096 || Path[1] != ':' || (Path[2] != '/' && Path[2] != '\\') || !FChar::IsAlpha(Path[0])) return false;
	FString P = Path; FPaths::NormalizeFilename(P);
	TArray<FString> Segments; P.Mid(3).ParseIntoArray(Segments, TEXT("/"), false);
	FString Current = P.Left(3);
	for (const auto& S : Segments)
	{
		if (S.IsEmpty() || S == TEXT(".") || S == TEXT("..") || S.EndsWith(TEXT(".")) || S.EndsWith(TEXT(" "))) return false;
		for (TCHAR C : S) if (C < 32 || C == ':' || C == '"' || C == '*' || C == '?' || C == '<' || C == '>' || C == '|') return false;
		Current /= S; const DWORD A = ::GetFileAttributesW(*Current);
		if (!bAllowReparse && A != INVALID_FILE_ATTRIBUTES && (A & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
	}
	return true;
#else
	return false;
#endif
}
bool Read(const FString& Path, int32 Limit, TArray<uint8>& Out, TFunctionRef<bool()> Cancel)
{
	if (!LocalPath(Path) || Cancel()) return false;
	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	if (!File || File->Size() <= 0 || File->Size() > Limit) return false;
	const int64 N = File->Size(); Out.SetNumUninitialized(int32(N));
	for (int32 Offset = 0; Offset < N;)
	{
		const int32 Count = FMath::Min(64 * 1024, int32(N) - Offset);
		if (Cancel() || !File->Read(Out.GetData() + Offset, Count)) return false; Offset += Count;
	}
	return !Cancel() && File->Size() == N;
}
// PluginManager can legitimately identify a junction-mounted plugin. Resolve
// its trusted read-only sources on the exact open handle, then validate/read
// that physical file. Destination/cache paths still forbid every reparse point.
bool ReadSource(const FString& Path, int32 Limit, TArray<uint8>& Out, TFunctionRef<bool()> Cancel)
{
#if PLATFORM_WINDOWS
	if (!LocalPath(Path, true) || Cancel()) return false;
	HANDLE Handle = ::CreateFileW(*Path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (Handle == INVALID_HANDLE_VALUE) return false;
	TCHAR FinalName[4096] = {};
	const DWORD Length = ::GetFinalPathNameByHandleW(Handle, FinalName, UE_ARRAY_COUNT(FinalName), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	if (!Length || Length >= UE_ARRAY_COUNT(FinalName)) { ::CloseHandle(Handle); return false; }
	FinalName[Length] = 0;
	FString Final = FinalName;
	if (Final.StartsWith(TEXT("\\\\?\\"), ESearchCase::CaseSensitive)) Final.RightChopInline(4);
	LARGE_INTEGER Size = {}; BY_HANDLE_FILE_INFORMATION Info = {};
	bool Ok = LocalPath(Final)
		&& ::GetFileType(Handle) == FILE_TYPE_DISK && ::GetFileInformationByHandle(Handle, &Info)
		&& !(Info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		&& ::GetFileSizeEx(Handle, &Size) && Size.QuadPart > 0 && Size.QuadPart <= Limit;
	if (Ok)
	{
		Out.SetNumUninitialized(int32(Size.QuadPart));
		for (int32 Offset = 0; Offset < Out.Num() && Ok;)
		{
			DWORD Count = 0; const DWORD Wanted = DWORD(FMath::Min(65536, Out.Num() - Offset));
			Ok = !Cancel() && ::ReadFile(Handle, Out.GetData() + Offset, Wanted, &Count, nullptr) && Count == Wanted;
			Offset += int32(Wanted);
		}
		LARGE_INTEGER End = {}; Ok = Ok && !Cancel() && ::GetFileSizeEx(Handle, &End) && End.QuadPart == Size.QuadPart;
	}
	::CloseHandle(Handle); return Ok;
#else
	return false;
#endif
}
bool Matches(const FString& Path, const TArray<uint8>& Bytes, TFunctionRef<bool()> Cancel)
{
	TArray<uint8> Data; return Read(Path, Bytes.Num(), Data, Cancel) && Data == Bytes;
}
// Content-addressed files are never overwritten. Only a fresh GUID temporary
// owned by this call is removed. Existing mismatches are reported for recovery.
bool Publish(const FString& Path, const TArray<uint8>& Bytes, TFunctionRef<bool()> Cancel)
{
#if PLATFORM_WINDOWS
	if (!LocalPath(Path) || Cancel()) return false;
	if (IFileManager::Get().FileExists(*Path)) return Matches(Path, Bytes, Cancel);
	const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
	HANDLE Handle = ::CreateFileW(*Temp, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (Handle == INVALID_HANDLE_VALUE) return false;
	bool Ok = true;
	for (int32 Offset = 0; Offset < Bytes.Num() && Ok;)
	{
		DWORD Written = 0; const DWORD Count = DWORD(FMath::Min(65536, Bytes.Num() - Offset));
		Ok = !Cancel() && ::WriteFile(Handle, Bytes.GetData() + Offset, Count, &Written, nullptr) && Written == Count; Offset += int32(Count);
	}
	Ok = Ok && ::FlushFileBuffers(Handle); ::CloseHandle(Handle);
	if (Ok && !Cancel() && LocalPath(Path)) Ok = ::MoveFileExW(*Temp, *Path, MOVEFILE_WRITE_THROUGH) != 0 || Matches(Path, Bytes, Cancel);
	else Ok = false;
	// No replacement, no traversal into other projects or client settings.
	if (LocalPath(Temp)) ::DeleteFileW(*Temp);
	return Ok && Matches(Path, Bytes, Cancel);
#else
	return false;
#endif
}
bool Open(const FString& Path, const FString& App, TFunctionRef<bool()> Cancel)
{
#if PLATFORM_WINDOWS
	if (!LocalPath(App) || !IFileManager::Get().FileExists(*App) || Cancel()) return false;
	TCHAR Handler[4096] = {}; DWORD Count = UE_ARRAY_COUNT(Handler);
	if (FAILED(::AssocQueryStringW(ASSOCF_VERIFY, ASSOCSTR_EXECUTABLE, L".mcpb", L"open", Handler, &Count))) return false;
	FString Actual = Handler, Expected = App; FPaths::NormalizeFilename(Actual); FPaths::NormalizeFilename(Expected);
	if (!Actual.Equals(Expected, ESearchCase::IgnoreCase) || !LocalPath(Actual) || Cancel()) return false;
	const bool Com = FPlatformMisc::CoInitialize();
	// Last cancellation check is the admission boundary. Once handed to the OS,
	// cancellation cannot revoke Claude's normal consent UI or claim it did.
	// The UE default-open helper retries a NULL/default verb on association
	// errors. Only the explicit 'open' verb was verified above; never retry another.
	const bool Opened = Com && !Cancel() && reinterpret_cast<INT_PTR>(::ShellExecuteW(nullptr, L"open", *Path, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
	if (Com) FPlatformMisc::CoUninitialize();
	return Opened;
#else
	return false;
#endif
}
using FOpener = TFunction<bool(const FString&, const FString&)>;
FResult Execute(const FContext& C, EAction Action, TFunctionRef<bool()> Cancel, const FOpener* TestOpen)
{
	FResult R;
	auto Fail = [&](const FString& Message)
	{
		R.State = Cancel() ? EState::Cancelled : EState::Failed;
		R.Message = Cancel() ? TEXT("Package setup cancelled. Client settings were not changed.") : Message; return R;
	};
	if (!LocalPath(C.BundledDirectory, true) || !LocalPath(C.ResourceDirectory, true) || !LocalPath(C.ArtifactRoot))
		return Fail(TEXT("Desktop Chat setup requires local Windows folders. Repair or update NeoStack."));
	TArray<uint8> CatalogBytes, Binary, Template, License, Zip;
	if (!ReadSource(C.BundledDirectory / TEXT("neostack-connect.json"), 8192, CatalogBytes, Cancel)
		|| !ReadSource(C.BundledDirectory / TEXT("neostack-bridge.exe"), MaxBinary, Binary, Cancel)
		|| !ReadSource(C.ResourceDirectory / TEXT("mcpb-manifest.template.json"), 8192, Template, Cancel)
		|| !ReadSource(C.ResourceDirectory / TEXT("BINARY-LICENSE.txt"), 8192, License, Cancel))
		{ R.bBundleInvalid = !Cancel(); return Fail(TEXT("The bundled Desktop Chat files are unavailable. Repair or update NeoStack.")); }
	FString Error, CatalogSha;
	if (!Build(CatalogBytes, Binary, Template, License, Zip, R.Version, CatalogSha, Error, Cancel))
	{ R.bBundleInvalid = !Cancel(); return Fail(Error); }
	R.PackageSha256 = Hash(Zip);
	const FString Directory = C.ArtifactRoot / TEXT("DesktopChat");
	R.PackagePath = Directory / (TEXT("neostack-connect-") + R.PackageSha256 + TEXT(".mcpb"));
	R.ReceiptPath = R.PackagePath + TEXT(".receipt.json");
	const auto Receipt = Utf8(FString::Printf(TEXT("{\"schemaVersion\":1,\"id\":\"neostack-connect\",\"kind\":\"mcpb-preparation\",\"version\":\"%s\",\"packageSha256\":\"%s\",\"catalogSha256\":\"%s\",\"artifactSha256\":\"%s\",\"installed\":false}\n"),
		*R.Version, *R.PackageSha256, *CatalogSha, *Hash(Binary)));
	if (Cancel()) return Fail({});
	if (!LocalPath(Directory) || !IFileManager::Get().MakeDirectory(*Directory, true) || !LocalPath(Directory)
		|| !Publish(R.PackagePath, Zip, Cancel) || !Publish(R.ReceiptPath, Receipt, Cancel))
		return Fail(TEXT("The package cache could not be verified. Existing files were kept. Repair the NeoStack Connect cache, then retry."));
	R.bPackageVerified = true; R.State = EState::Prepared;
	R.Message = TEXT("Package prepared. In Claude, choose Settings > Extensions > Advanced settings > Install Extension and select this file.");
	if (Cancel()) return Fail({});
	if (Action == EAction::ShowFile)
	{
		// Test opener is mandatory in fixtures; never falls through to Explorer.
		if (!TestOpen) FPlatformProcess::ExploreFolder(*R.PackagePath);
		R.State = EState::FileShown; R.Message = TEXT("Asked Explorer to show the prepared package. Import it from Claude's Extensions settings."); return R;
	}
	const bool Opened = TestOpen ? (*TestOpen)(R.PackagePath, C.ClaudeExecutable) : Open(R.PackagePath, C.ClaudeExecutable, Cancel);
	if (Opened)
	{
		R.State = EState::OpenRequested;
		R.Message = TEXT("Package sent to Claude. Review and finish its installation prompt. Installation and editor connection have not been verified.");
	}
	else if (Cancel()) return Fail({});
	else R.Message = TEXT("Package prepared, but Claude's file handler could not be confirmed or opened. Use Show file, then import it from Claude's Extensions settings.");
	return R;
}
}
FResult Run(const FContext& C, EAction A, TFunctionRef<bool()> Cancel) { return Execute(C, A, Cancel, nullptr); }
bool FOperation::Start(NeoStackNativeChat::FNativeChatBackgroundJobs& Jobs, const FContext& C, EAction A, FWorker Worker)
{
	if (bStopped || bPending) return false;
	if (!Jobs.IsRunning()) { Result.State = EState::Failed; Result.Message = TEXT("The setup worker is unavailable. Retry shortly."); return false; }
	Scope.Reset(); Cancelled = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	Deadline = FPlatformTime::Seconds() + 60; bPending = true; bCancelling = false;
	Future = Jobs.Submit<FResult>(Scope, [C, A, Worker = MoveTemp(Worker), Flag = Cancelled, End = Deadline]
		(const NeoStackNativeChat::FBackgroundJobCancellation& Token)
	{
		auto Cancel = [&] { return Flag->load() || Token.IsCancelled() || FPlatformTime::Seconds() >= End; };
		return Worker ? Worker(C, A, Cancel) : Run(C, A, Cancel);
	});
	return true;
}
bool FOperation::Poll()
{
	if (bStopped || !bPending) return false;
	if (Future.IsValid() && Future.IsReady())
	{
		auto Value = Future.Get(); Future = {}; bPending = false;
		if (Value) Result = MoveTemp(*Value);
		else { Result.State = EState::Failed; Result.Message = TEXT("The setup worker stopped or its queue is full. Retry shortly."); }
		return true;
	}
	if (!bCancelling && FPlatformTime::Seconds() >= Deadline) { Cancel(); return true; }
	return false;
}
void FOperation::Cancel() { if (!bStopped && bPending) { bCancelling = true; if (Cancelled) Cancelled->store(true); } }
void FOperation::Shutdown()
{
	if (bStopped) return; Cancel(); Scope.Cancel(); Future = {}; bPending = false; bStopped = true;
}
#if WITH_DEV_AUTOMATION_TESTS
bool BuildForTest(const TArray<uint8>& CatalogBytes, const TArray<uint8>& Binary, const TArray<uint8>& Template,
	const TArray<uint8>& License, TArray<uint8>& Zip, FString& Error)
{ FString V, CatalogSha; return Build(CatalogBytes, Binary, Template, License, Zip, V, CatalogSha, Error, [] { return false; }); }
FResult RunForTest(const FContext& C, EAction A, TFunctionRef<bool()> Cancel, FOpenForTest Opener)
{ if (!Opener) Opener = [](const FString&, const FString&) { return false; }; return Execute(C, A, Cancel, &Opener); }
#endif
}
