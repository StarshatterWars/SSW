// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatOnboardingPersistence.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <cstdlib>
#include <cerrno>
#include <sys/stat.h>
#endif

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatOnboardingPersistence"

namespace NeoStackNativeChat
{
namespace OnboardingIntentStorage
{
namespace
{
const TCHAR* Routes[] = {TEXT("native"), TEXT("claude-chat"), TEXT("claude-code-desktop"), TEXT("claude-code-cli"),
	TEXT("codex-desktop"), TEXT("codex-cli"), TEXT("copilot-desktop"), TEXT("copilot-cli"), TEXT("antigravity-desktop"), TEXT("antigravity-cli")};
const TCHAR* Steps[] = {TEXT("choose"), TEXT("connect"), TEXT("verify"), TEXT("first-task")};
const TCHAR* Situations[] = {TEXT("installed-app"), TEXT("existing-account"), TEXT("new-user"), TEXT("unsure")};
static_assert(UE_ARRAY_COUNT(Routes) == static_cast<int32>(ENativeOnboardingRoute::Count));
bool Same(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
bool ValidIntent(const FNativeOnboardingResume& I)
{
	return I.Route < ENativeOnboardingRoute::Count && I.Step <= ENativeOnboardingStep::FirstTask
		&& I.Situation <= ENativeOnboardingSituation::Unsure && (I.bHasRoute || I.Step == ENativeOnboardingStep::Choose);
}
template <size_t N> int32 Find(const FString& Value, const TCHAR* const (&Names)[N])
{ for (int32 I = 0; I < static_cast<int32>(N); ++I) if (Same(Value, Names[I])) return I; return INDEX_NONE; }
FString Digest(const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text); FSHAHash Hash;
	FSHA1::HashBuffer(Utf8.Get(), Utf8.Length(), Hash.Hash); return Hash.ToString();
}
bool CanonicalDirectory(const FString& Input, FString& Out)
{
	if (Input.IsEmpty() || Input.Len() > NeoStackClientReadiness::MaxPathCharacters || FPaths::IsRelative(Input)) return false;
#if PLATFORM_WINDOWS
	HANDLE Handle = ::CreateFileW(*Input, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
		OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (Handle == INVALID_HANDLE_VALUE) return false;
	BY_HANDLE_FILE_INFORMATION Info{};
	TArray<TCHAR> Buffer; Buffer.SetNumZeroed(NeoStackClientReadiness::MaxPathCharacters + 16);
	const DWORD Count = ::GetFinalPathNameByHandleW(Handle, Buffer.GetData(), Buffer.Num(), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	const bool bDirectory = !!::GetFileInformationByHandle(Handle, &Info) && (Info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
	::CloseHandle(Handle);
	if (!bDirectory || Count == 0 || Count >= static_cast<DWORD>(Buffer.Num())) return false;
	Out = Buffer.GetData();
	if (Out.StartsWith(TEXT("\\\\?\\UNC\\"), ESearchCase::CaseSensitive)) Out = TEXT("//") + Out.Mid(8);
	else Out.RemoveFromStart(TEXT("\\\\?\\"), ESearchCase::CaseSensitive);
#else
	char* Resolved = ::realpath(TCHAR_TO_UTF8(*Input), nullptr);
	if (!Resolved) return false;
	Out = UTF8_TO_TCHAR(Resolved); std::free(Resolved);
	struct stat Info{};
	if (::stat(TCHAR_TO_UTF8(*Out), &Info) != 0 || !S_ISDIR(Info.st_mode)) return false;
#endif
	FPaths::NormalizeDirectoryName(Out);
	return !Out.IsEmpty() && Out.Len() <= NeoStackClientReadiness::MaxPathCharacters;
}
bool SafeEntry(const FString& Path, bool bDirectory)
{
#if PLATFORM_WINDOWS
	const DWORD A = ::GetFileAttributesW(*Path);
	if (A == INVALID_FILE_ATTRIBUTES)
	{ const DWORD Error = ::GetLastError(); return Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND; }
	return !(A & FILE_ATTRIBUTE_REPARSE_POINT) && !!(A & FILE_ATTRIBUTE_DIRECTORY) == bDirectory;
#else
	struct stat Info{};
	if (::lstat(TCHAR_TO_UTF8(*Path), &Info) != 0) return errno == ENOENT;
	return !S_ISLNK(Info.st_mode) && (bDirectory ? S_ISDIR(Info.st_mode) : S_ISREG(Info.st_mode));
#endif
}
bool Location(const FContext& C, bool bCreate, FString& Project, FString& Path)
{
	FString User;
	if (!CanonicalDirectory(C.ProjectDirectory, Project) || !CanonicalDirectory(C.UserDirectory, User)) return false;
	FString Directory = User;
	for (const TCHAR* Part : {TEXT("NeoStack"), TEXT("Onboarding")})
	{
		Directory /= Part;
		if (!SafeEntry(Directory, true)) return false;
		if (bCreate && (!IFileManager::Get().MakeDirectory(*Directory, true) || !SafeEntry(Directory, true))) return false;
	}
	Path = Directory / (Digest(Project) + TEXT(".intent"));
	return SafeEntry(Path, false);
}
FResult ReadAt(const FString& Project, const FString& Path)
{
	FResult R; R.CanonicalProject = Project;
	if (!SafeEntry(Path, false)) return R;
	if (!IFileManager::Get().FileExists(*Path)) { R.State = EResult::Missing; return R; }
	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	if (!File) return R;
	const int64 Size = File->Size();
	if (Size <= 0 || Size > MaxRecordBytes) return R;
	TArray<uint8> Bytes; Bytes.SetNumUninitialized(static_cast<int32>(Size));
	if (!File->Read(Bytes.GetData(), Size) || File->Size() != Size) return R;
	FString Text; Text.Reserve(Bytes.Num());
	for (uint8 B : Bytes) { if (B == 0 || B > 0x7f) return R; Text.AppendChar(static_cast<TCHAR>(B)); }
	FNativeOnboardingResume Intent; FString RecordId;
	if (!Decode(Text, Project, Intent, RecordId)) return R;
	R.Revision = Digest(Text); R.Intent = Intent; R.State = EResult::Loaded; return R;
}
}
bool Encode(const FString& Project, const FString& Revision, const FNativeOnboardingResume& I, FString& Out)
{
	FGuid Parsed;
	if (Project.IsEmpty() || Project.Len() > NeoStackClientReadiness::MaxPathCharacters || !ValidIntent(I)
		|| !FGuid::ParseExact(Revision, EGuidFormats::Digits, Parsed) || !Parsed.IsValid()) return false;
	const FTCHARToUTF8 Utf8(*Project);
	const FString Encoded = FBase64::Encode(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	Out = FString::Printf(TEXT("NeoStack.OnboardingIntent/1\nproject=%s\nroute=%s\nstep=%s\nsituation=%s\ndeferred=%s\nrevision=%s\n"),
		*Encoded, I.bHasRoute ? Routes[static_cast<int32>(I.Route)] : TEXT("none"), Steps[static_cast<int32>(I.Step)],
		Situations[static_cast<int32>(I.Situation)], I.bPaused ? TEXT("1") : TEXT("0"), *Revision);
	return Out.Len() <= MaxRecordBytes;
}
bool Decode(const FString& Text, const FString& Project, FNativeOnboardingResume& Out, FString& Revision)
{
	if (Text.Len() > MaxRecordBytes) return false;
	TArray<FString> Lines; Text.ParseIntoArray(Lines, TEXT("\n"), false);
	if (Lines.Num() != 8 || !Same(Lines[0], TEXT("NeoStack.OnboardingIntent/1")) || !Lines[7].IsEmpty()) return false;
	const TCHAR* Keys[] = {TEXT("project="), TEXT("route="), TEXT("step="), TEXT("situation="), TEXT("deferred="), TEXT("revision=")};
	for (int32 I = 0; I < 6; ++I) if (!Lines[I + 1].RemoveFromStart(Keys[I], ESearchCase::CaseSensitive)) return false;
	TArray<uint8> Bytes;
	if (!FBase64::Decode(Lines[1], Bytes) || Bytes.IsEmpty() || !Same(FBase64::Encode(Bytes), Lines[1])) return false;
	const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FString SavedProject(Decoded.Length(), Decoded.Get());
	const FTCHARToUTF8 Encoded(*SavedProject, SavedProject.Len());
	if (SavedProject.Len() > NeoStackClientReadiness::MaxPathCharacters || !Same(SavedProject, Project)
		|| Encoded.Length() != Bytes.Num() || FMemory::Memcmp(Encoded.Get(), Bytes.GetData(), Bytes.Num()) != 0) return false;
	const int32 Route = Find(Lines[2], Routes), Step = Find(Lines[3], Steps), Situation = Find(Lines[4], Situations);
	const bool bHasRoute = !Same(Lines[2], TEXT("none")); FGuid Parsed;
	if ((bHasRoute && Route == INDEX_NONE) || Step == INDEX_NONE || Situation == INDEX_NONE
		|| (!Same(Lines[5], TEXT("0")) && !Same(Lines[5], TEXT("1")))
		|| !FGuid::ParseExact(Lines[6], EGuidFormats::Digits, Parsed) || !Parsed.IsValid()) return false;
	FNativeOnboardingResume Next;
	Next.Route = bHasRoute ? static_cast<ENativeOnboardingRoute>(Route) : ENativeOnboardingRoute::NativeChat;
	Next.Step = static_cast<ENativeOnboardingStep>(Step); Next.Situation = static_cast<ENativeOnboardingSituation>(Situation);
	Next.bHasRoute = bHasRoute; Next.bPaused = Same(Lines[5], TEXT("1"));
	if (!ValidIntent(Next)) return false;
	Out = Next; Revision = Lines[6]; return true;
}
FResult Read(const FContext& C)
{
	FString Project, Path;
	if (!Location(C, false, Project, Path)) return {};
	FSystemWideCriticalSection Lock(TEXT("NeoStackOnboarding-") + Digest(Path), FTimespan::Zero());
	return Lock.IsValid() ? ReadAt(Project, Path) : FResult();
}
FResult Write(const FContext& C, const FString& ExpectedProject, const FString& ExpectedRevision, const FNativeOnboardingResume& Intent)
{
	FString Project, Path;
	if (!Location(C, true, Project, Path) || !Same(Project, ExpectedProject)) return {};
	FSystemWideCriticalSection Lock(TEXT("NeoStackOnboarding-") + Digest(Path), FTimespan::Zero());
	if (!Lock.IsValid()) return {};
	FResult R = ReadAt(Project, Path);
	if ((R.State != EResult::Missing && R.State != EResult::Loaded) || !Same(R.Revision, ExpectedRevision))
	{ R.State = EResult::Conflict; return R; }
	FString Text, Error; const FString Revision = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (!Encode(Project, Revision, Intent, Text) || !NeoStackSettingsPersistence::WriteChecked(Path, Text, Error)) return {};
	R.State = EResult::Saved; R.Revision = Digest(Text); R.Intent = Intent; return R;
}
}

struct FNativeOnboardingPersistence::FImpl
{
	struct FBinding { uint64 Id = 0, Edits = 0, RestoreGeneration = 0; TWeakPtr<FNativeOnboardingJourney> Journey; FDelegateHandle Handle; };
	NeoStackClientReadiness::FKey Project;
	OnboardingIntentStorage::FContext Context;
	FNativeChatBackgroundJobs Jobs;
	FBackgroundJobScope Scope;
	TFuture<TOptional<OnboardingIntentStorage::FResult>> Future;
	FTSTicker::FDelegateHandle Ticker;
	TArray<FBinding> Bindings;
	TOptional<FNativeOnboardingResume> Latest;
	FString CanonicalProject, Revision; FText Message;
	uint64 NextBinding = 1, Desired = 0, Written = 0, Submitted = 0;
	bool bLoaded = false, bReading = false, bBlocked = false, bStopped = false, bCompleting = false;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<void()> BeforeRead;
#endif
};
FNativeOnboardingPersistence::FNativeOnboardingPersistence(const NeoStackClientReadiness::FKey& Project, FString User)
	: Impl(MakeUnique<FImpl>())
{
	Impl->Project = Project; Impl->Context = {Project.CanonicalProject, MoveTemp(User)};
	if (!Impl->Jobs.Start(1, 1)) { Impl->bBlocked = true; Impl->Message = LOCTEXT("PersistenceNotice0", "Setup choices cannot be saved right now. This visit still works."); }
}
TSharedRef<FNativeOnboardingPersistence> FNativeOnboardingPersistence::Create(const NeoStackClientReadiness::FKey& Project, FString User)
{ return MakeShareable(new FNativeOnboardingPersistence(Project, MoveTemp(User))); }
FNativeOnboardingPersistence::~FNativeOnboardingPersistence() { Shutdown(); }
TSharedRef<FNativeOnboardingJourney> FNativeOnboardingPersistence::Open()
{
	check(IsInGameThread()); const auto KeepAlive = AsShared(); auto& S = *Impl;
	const auto Journey = CreateNativeOnboardingJourney(S.Project);
	S.Bindings.RemoveAll([](const FImpl::FBinding& B) { return !B.Journey.IsValid(); });
	if (S.bStopped || S.Bindings.Num() >= 16) { Journey->SetPersistenceNotice(LOCTEXT("PersistenceNotice1", "This setup visit is temporary; saved choices are unavailable.")); return Journey; }
	// An explicit reopen after a conflict reloads the other editor's committed
	// intent. Existing live drafts are not overwritten by that reload.
	if (S.bBlocked && S.Jobs.IsRunning() && !S.Future.IsValid())
	{ S.bBlocked = S.bLoaded = false; S.Latest.Reset(); S.Desired = S.Written = 0; S.Message = FText(); }
	if (S.bLoaded && S.Latest) Journey->RestoreIntent(S.Latest.GetValue());
	Journey->SetPersistenceNotice(S.Message);
	const uint64 Id = S.NextBinding++;
	const auto Handle = Journey->IntentChanged.AddSPLambda(this, [this, Id](const FNativeOnboardingResume& Intent) { Changed(Id, Intent); });
	S.Bindings.Add({Id, 0, Journey->Target().Generation, Journey, Handle});
	Kick(); return Journey;
}
void FNativeOnboardingPersistence::Changed(uint64 Id, const FNativeOnboardingResume& Intent)
{
	check(IsInGameThread()); const auto KeepAlive = AsShared(); auto& S = *Impl;
	if (S.bStopped) return;
	const int32 Index = S.Bindings.IndexOfByPredicate([Id](const FImpl::FBinding& B) { return B.Id == Id && B.Journey.IsValid(); });
	if (Index == INDEX_NONE) return;
	++S.Bindings[Index].Edits; S.Latest = Intent; ++S.Desired;
	Kick();
}
void FNativeOnboardingPersistence::Kick()
{
	auto& S = *Impl;
	if (S.bStopped || S.bBlocked || S.bCompleting || S.Future.IsValid() || !S.Jobs.IsRunning()) return;
	if (S.Jobs.GetOutstandingJobs() != 0) return;
	if (!S.bLoaded)
	{
		S.bReading = true; S.Submitted = 0;
#if WITH_DEV_AUTOMATION_TESTS
		auto BeforeRead = MoveTemp(S.BeforeRead);
#endif
		S.Future = S.Jobs.Submit<OnboardingIntentStorage::FResult>(S.Scope, [Context = S.Context
#if WITH_DEV_AUTOMATION_TESTS
			, BeforeRead = MoveTemp(BeforeRead)
#endif
		](const FBackgroundJobCancellation&)
		{
#if WITH_DEV_AUTOMATION_TESTS
			if (BeforeRead) BeforeRead();
#endif
			return OnboardingIntentStorage::Read(Context);
		});
	}
	else if (S.Latest && S.Desired > S.Written)
	{
		S.bReading = false; S.Submitted = S.Desired;
		S.Future = S.Jobs.Submit<OnboardingIntentStorage::FResult>(S.Scope,
			[Context = S.Context, Project = S.CanonicalProject, Revision = S.Revision, Intent = S.Latest.GetValue()](const FBackgroundJobCancellation&)
			{ return OnboardingIntentStorage::Write(Context, Project, Revision, Intent); });
	}
	if (S.Future.IsValid() && !S.Ticker.IsValid()) S.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FNativeOnboardingPersistence::Poll));
}
void FNativeOnboardingPersistence::Notice(const FText& Text)
{
	auto& S = *Impl; S.Message = Text;
	const auto Bindings = S.Bindings;
	for (const auto& B : Bindings) if (!S.bStopped) if (const auto J = B.Journey.Pin()) J->SetPersistenceNotice(S.Message);
}
void FNativeOnboardingPersistence::Complete(bool bPublish)
{
	auto& S = *Impl; S.bCompleting = true;
	const auto Result = S.Future.Get(); S.Future = {};
	const bool Good = Result && (Result->State == OnboardingIntentStorage::EResult::Missing || Result->State == OnboardingIntentStorage::EResult::Loaded || Result->State == OnboardingIntentStorage::EResult::Saved);
	if (!Good)
	{
		S.bBlocked = true;
		S.Message = Result && Result->State == OnboardingIntentStorage::EResult::Conflict
			? LOCTEXT("PersistenceNotice2", "Saved setup choices changed in another editor. This visit was not saved; reopen this panel to reload.")
			: LOCTEXT("PersistenceNotice3", "Saved setup choices are unavailable. This visit still works; reopen this panel to retry.");
		if (bPublish) Notice(S.Message);
	}
	else
	{
		S.CanonicalProject = Result->CanonicalProject; S.Revision = Result->Revision; S.bLoaded = true;
		if (S.bReading)
		{
			if (S.Desired == 0) S.Latest = Result->Intent;
			const auto Bindings = S.Bindings;
			const auto Restored = S.Latest;
			if (bPublish && Restored) for (const auto& B : Bindings)
			{
				if (S.bStopped) break;
				const auto* Current = S.Bindings.FindByPredicate([&B](const FImpl::FBinding& Item) { return Item.Id == B.Id; });
				if (Current && Current->Edits == 0) if (const auto J = B.Journey.Pin())
					if (J->Target().Generation == Current->RestoreGeneration) J->RestoreIntent(Restored.GetValue());
			}
		}
		else S.Written = S.Submitted;
		if (bPublish && !S.bStopped) Notice(FText());
	}
	S.bCompleting = false;
}
bool FNativeOnboardingPersistence::Poll(float)
{
	const auto KeepAlive = AsShared(); auto& S = *Impl;
	if (S.bStopped) return false;
	if (S.Future.IsValid() && S.Future.IsReady() && S.Jobs.GetOutstandingJobs() == 0) Complete(true);
	Kick();
	if (!S.Future.IsValid())
	{
		// Explicit removal also makes the same pump safe for deterministic tests.
		if (S.Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(S.Ticker);
		S.Ticker.Reset(); return false;
	}
	return true;
}
void FNativeOnboardingPersistence::Shutdown()
{
	if (!Impl || Impl->bStopped) return;
	check(IsInGameThread()); auto& S = *Impl; S.bStopped = true;
	if (S.Ticker.IsValid()) { FTSTicker::GetCoreTicker().RemoveTicker(S.Ticker); S.Ticker.Reset(); }
	for (const auto& B : S.Bindings) if (const auto J = B.Journey.Pin()) J->IntentChanged.Remove(B.Handle);
	S.Bindings.Reset();
	// Module teardown only. Finish one in-flight operation, then at most one
	// coalesced newest intent; no GT continuations are needed to drain either.
	// Future-ready is not an unload barrier: each pass joins callable destruction.
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		if (S.Future.IsValid()) { S.Future.Wait(); S.Jobs.Shutdown(); Complete(false); }
		else S.Jobs.Shutdown();
		if (Pass == 0 && !S.bBlocked && S.bLoaded && S.Latest && S.Desired > S.Written && S.Jobs.Start(1, 1))
		{
			S.bReading = false; S.Submitted = S.Desired;
			S.Future = S.Jobs.Submit<OnboardingIntentStorage::FResult>(S.Scope,
				[Context = S.Context, Project = S.CanonicalProject, Revision = S.Revision, Intent = S.Latest.GetValue()](const FBackgroundJobCancellation&)
				{ return OnboardingIntentStorage::Write(Context, Project, Revision, Intent); });
		}
		else break;
	}
	S.Jobs.Shutdown();
}
namespace { TSharedPtr<FNativeOnboardingPersistence> ProductionStore; }
TSharedRef<FNativeOnboardingJourney> OpenPersistentNativeOnboardingJourney()
{
	check(IsInGameThread());
	if (!ProductionStore) ProductionStore = FNativeOnboardingPersistence::Create(CaptureNativeOnboardingProject(), FPlatformProcess::UserSettingsDir());
	return ProductionStore->Open();
}
void ShutdownNativeOnboardingPersistence()
{
	if (ProductionStore) ProductionStore->Shutdown(); ProductionStore.Reset();
}
#if WITH_DEV_AUTOMATION_TESTS
void FNativeOnboardingPersistenceTest::BeforeRead(const TSharedRef<FNativeOnboardingPersistence>& Store, TFunction<void()> Hook)
{ Store->Impl->BeforeRead = MoveTemp(Hook); }
bool FNativeOnboardingPersistenceTest::Busy(const TSharedRef<FNativeOnboardingPersistence>& Store)
{ return Store->Impl->Future.IsValid() || (!Store->Impl->bBlocked && !Store->Impl->bStopped && (!Store->Impl->bLoaded || Store->Impl->Desired > Store->Impl->Written)); }
void FNativeOnboardingPersistenceTest::Poll(const TSharedRef<FNativeOnboardingPersistence>& Store) { Store->Poll(0.f); }
#endif
}

#undef LOCTEXT_NAMESPACE
