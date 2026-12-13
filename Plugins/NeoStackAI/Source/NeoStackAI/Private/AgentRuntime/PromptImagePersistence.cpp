// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/PromptImagePersistence.h"
#include "AgentRuntime/PromptImageCapture.h"
#include "AgentRuntime/AssistantImageCapture.h"
#include "ACPSessionManager.h"
#include "Chat/ChatStore.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cerrno>
#endif

namespace NeoStackPromptImages
{
namespace PromptImagePersistencePrivate
{
TUniquePtr<FPersistence> Service;
bool bServiceStopped = false;
class FExclusiveSidecar
{
public:
	explicit FExclusiveSidecar(const FString& Path)
	{
#if PLATFORM_WINDOWS
		Handle = ::CreateFileW(*Path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
#else
		Handle = ::open(TCHAR_TO_UTF8(*Path), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, S_IRUSR | S_IWUSR);
#endif
	}
	~FExclusiveSidecar() { Close(); }
	bool IsOpen() const
	{
#if PLATFORM_WINDOWS
		return Handle != INVALID_HANDLE_VALUE;
#else
		return Handle >= 0;
#endif
	}
	bool Write(const uint8* Bytes, int32 Count)
	{
#if PLATFORM_WINDOWS
		DWORD Written = 0; return ::WriteFile(Handle, Bytes, static_cast<DWORD>(Count), &Written, nullptr) && Written == static_cast<DWORD>(Count);
#else
		int32 Offset = 0;
		while (Offset < Count)
		{
			const ssize_t Written = ::write(Handle, Bytes + Offset, Count - Offset);
			if (Written < 0 && errno == EINTR) continue;
			if (Written <= 0) return false;
			Offset += static_cast<int32>(Written);
		}
		return true;
#endif
	}
	bool Close()
	{
		if (!IsOpen()) return true;
#if PLATFORM_WINDOWS
		const bool Flushed = !!::FlushFileBuffers(Handle); const bool Closed = !!::CloseHandle(Handle); Handle = INVALID_HANDLE_VALUE;
#else
		const bool Flushed = ::fsync(Handle) == 0; const bool Closed = ::close(Handle) == 0; Handle = -1;
#endif
		return Flushed && Closed;
	}
private:
#if PLATFORM_WINDOWS
	HANDLE Handle = INVALID_HANDLE_VALUE;
#else
	int Handle = -1;
#endif
};
bool ValidSession(const FString& Id)
{
	if (Id.IsEmpty() || Id.Len() > 256 || Id.Contains(TEXT("/")) || Id.Contains(TEXT("\\")) || Id.Contains(TEXT(":")) || Id.Contains(TEXT(".."))) return false;
	for (TCHAR C : Id) if (C < 0x20 || C == 0x7f) return false;
	return true;
}
bool UnlinkedParents(FString Path)
{
	auto& Files = FPlatformFileManager::Get().GetPlatformFile();
	for (int32 Count = 0; Count < 256; ++Count)
	{
		if (Files.IsSymlink(*Path) == ESymlinkResult::Symlink) return false;
		const FString Parent = FPaths::GetPath(Path);
		if (Parent.IsEmpty() || Parent == Path) return true;
		Path = Parent;
	}
	return false;
}
bool Persist(FNeoStackChatStore& Store, IImageWrapperModule& Images, const FString& Base, const FString& SessionId,
	int32 MessageIndex, const FGuid& MessageId, const FGuid& ImageId, int32 PartIndex, bool bAssistant, const FString& Mime,
	const TSharedRef<const FString, ESPMode::ThreadSafe>& Encoded,
	const TSharedRef<FACPImageSidecarPublication, ESPMode::ThreadSafe>& Publication,
	const NeoStackNativeChat::FBackgroundJobCancellation& Cancel, TFunction<void(const NeoStackNativeChat::FBackgroundJobCancellation&)> BeforeCommit)
{
	check(!IsInGameThread());
	const auto Eligible = [&] { return !Cancel.IsCancelled() && Publication->bEligible.Load(); };
	if (!Eligible() || !ValidSession(SessionId) || Encoded->IsEmpty() || Encoded->Len() > MaxEncodedCharacters) return false;
	FNeoStackPreparedImageSidecar Prepared;
	if (!(bAssistant ? Store.PrepareAssistantImageSidecar(SessionId, MessageIndex, MessageId, PartIndex, ImageId, Mime, Publication->FileName, Prepared)
		: Store.PrepareUserImageSidecar(SessionId, MessageIndex, MessageId, ImageId, Mime, Publication->FileName, Prepared))) return false;
	TArray<uint8> Bytes;
	if (!Eligible() || !FBase64::Decode(*Encoded, Bytes) || Bytes.IsEmpty() || Bytes.Num() > MaxCompressedBytes) return false;
	const EImageFormat Format = Mime.Equals(TEXT("image/png"), ESearchCase::IgnoreCase) ? EImageFormat::PNG
		: Mime.Equals(TEXT("image/jpeg"), ESearchCase::IgnoreCase) ? EImageFormat::JPEG : EImageFormat::Invalid;
	if (Format == EImageFormat::Invalid || Images.DetectImageFormat(Bytes.GetData(), Bytes.Num()) != Format) return false;
	auto Header = Images.CreateImageWrapper(Format);
	if (!Header || !Header->SetCompressed(Bytes.GetData(), Bytes.Num())) return false;
	const int64 Width = Header->GetWidth(), Height = Header->GetHeight();
	if (Width <= 0 || Height <= 0 || Width > 4096 || Height > 4096 || Width * Height > MaxPixels || Header->GetBitDepth() > 8) return false;
	Header.Reset();
	FString Root = FPaths::ConvertRelativePathToFull(Base); FPaths::NormalizeDirectoryName(Root);
	if (Root.IsEmpty() || Root.Len() > 4096 || !FPaths::CollapseRelativeDirectories(Root) || !UnlinkedParents(Root)) return false;
	const FString Directory = Root / SessionId, Path = Directory / Publication->FileName;
	if (!FPaths::IsUnderDirectory(Directory, Root) || !UnlinkedParents(Directory) || !Eligible()) return false;
	if (!IFileManager::Get().MakeDirectory(*Directory, true) || !UnlinkedParents(Directory)) return false;
	// Exclusive create prevents overwriting an existing sidecar. As with the
	// existing reader, link checks do not claim an atomic hostile-filesystem sandbox.
	// UE5.8's generic CreateFileWriter ignores FILEWRITE_NoReplaceExisting;
	// use the platform's actual exclusive create rather than a preflight check.
	FExclusiveSidecar File(Path);
	if (!File.IsOpen()) return false;
	bool bCommitted = false;
	ON_SCOPE_EXIT
	{
		File.Close();
		if (!bCommitted && UnlinkedParents(Directory)) IFileManager::Get().Delete(*Path, false, false, true);
	};
	for (int32 Offset = 0; Offset < Bytes.Num();)
	{
		if (!Eligible()) return false;
		const int32 Count = FMath::Min(64 * 1024, Bytes.Num() - Offset);
		if (!File.Write(Bytes.GetData() + Offset, Count)) return false;
		Offset += Count;
	}
	if (!File.Close()) return false;
	Bytes.Reset();
	if (BeforeCommit) BeforeCommit(Cancel);
	if (!Eligible() || !UnlinkedParents(Directory)) return false;
	bCommitted = Store.CommitUserImageSidecar(Prepared, Publication);
	return bCommitted;
}
} // namespace PromptImagePersistencePrivate

FPersistence::FPersistence(FACPSessionManager& InManager, FNeoStackChatStore& InStore, IImageWrapperModule& InImages, FString InRoot)
	: Manager(InManager), Store(InStore), Images(InImages), Root(MoveTemp(InRoot)) {}
FPersistence::~FPersistence() { Shutdown(); }
TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe> FPersistence::Queue(const FString& SessionId, int32 MessageIndex,
	const FGuid& MessageId, const FACPToolResultImage& Image, EACPUserImageSaveState* OutState, int32 PartIndex)
{
	using namespace PromptImagePersistencePrivate;
	check(IsInGameThread());
	if (OutState) *OutState = EACPUserImageSaveState::Unavailable;
	if (bStopped || !ValidSession(SessionId) || MessageIndex < 0 || !MessageId.IsValid()
		|| !Image.GetSaveIdentity().IsValid() || (Image.MediaId.IsValid() && (Image.AttachmentId.IsValid() || PartIndex < 0)) || !Image.CapturedBase64 || Image.CapturedBase64->Len() > MaxEncodedCharacters
		|| !Image.GetRecordedFileName().IsEmpty() || Image.SidecarPublication) return {};
	const FString Extension = Image.MimeType.Equals(TEXT("image/png"), ESearchCase::IgnoreCase) ? TEXT(".png")
		: Image.MimeType.Equals(TEXT("image/jpeg"), ESearchCase::IgnoreCase) ? TEXT(".jpg") : FString();
	if (Extension.IsEmpty()) return {};
	// Retired callables remain charged until the worker actually releases them.
	if (Pending.Num() + Captures.Num() >= 4 || Jobs.GetOutstandingJobs() >= 4)
	{ if (OutState) *OutState = EACPUserImageSaveState::Busy; return {}; }
	if (!Jobs.IsRunning() && !Jobs.Start(1, 4)) return {};
	const auto Publication = MakeShared<FACPImageSidecarPublication, ESPMode::ThreadSafe>(FGuid::NewGuid().ToString(EGuidFormats::Digits) + Extension);
	FPending Item; Item.SessionId = SessionId; Item.MessageIndex = MessageIndex; Item.MessageId = MessageId;
	Item.AttachmentId = Image.GetSaveIdentity(); Item.PartIndex = PartIndex; Item.Publication = Publication;
	TFunction<void(const NeoStackNativeChat::FBackgroundJobCancellation&)> BeforeCommit;
#if WITH_DEV_AUTOMATION_TESTS
	BeforeCommit = BeforeCommitForTest;
#endif
	Item.Future = Jobs.Submit<bool>(Scope, [Store = &Store, Images = &Images, Base = Root, SessionId, MessageIndex, MessageId,
		ImageId = Image.GetSaveIdentity(), PartIndex, bAssistant = Image.MediaId.IsValid(), Mime = Image.MimeType, Encoded = Image.CapturedBase64.ToSharedRef(), Publication, BeforeCommit = MoveTemp(BeforeCommit)]
		(const NeoStackNativeChat::FBackgroundJobCancellation& Cancel) mutable
	{ return Persist(*Store, *Images, Base, SessionId, MessageIndex, MessageId, ImageId, PartIndex, bAssistant, Mime, Encoded, Publication, Cancel, MoveTemp(BeforeCommit)); });
	Pending.Add(MoveTemp(Item));
	if (OutState) *OutState = EACPUserImageSaveState::Saving;
	if (!Ticker.IsValid()) Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPersistence::Poll), .03f);
	return Publication;
}
bool FPersistence::QueueAssistantCapture(const FACPAssistantImageIdentity& Identity, const FACPAssistantImageSource& Source,
	const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility)
{
	using namespace PromptImagePersistencePrivate;
	check(IsInGameThread());
	if (bStopped || !Eligibility->Load() || !ValidSession(Identity.SessionId) || Identity.MessageIndex < 0
		|| Identity.PartIndex < 0 || !Identity.MessageId.IsValid() || !Identity.MediaId.IsValid()
		|| !Source.Error.IsEmpty() || !Source.EncodedValue || Source.EncodedValue->Type != EJson::String
		|| Source.EncodedValue->GetMemoryFootprint() > SIZE_T(NeoStackAssistantImages::MaxSourceCharacters + 1) * sizeof(TCHAR) + 256
		|| (Source.MimeType != TEXT("image/png") && Source.MimeType != TEXT("image/jpeg"))
		|| Pending.Num() + Captures.Num() >= 4 || Jobs.GetOutstandingJobs() >= 4) return false;
	if (!Jobs.IsRunning() && !Jobs.Start(1, 4)) return false;
	FCapture Item; Item.Identity = Identity; Item.SourcePin = Source.EncodedValue; Item.Eligibility = Eligibility;
	// Only the scalar pointer crosses threads. Item pins the immutable scalar on
	// the GT, including cancellation, until the callable has returned or joined.
	Item.Future = Jobs.Submit<FACPToolResultImage>(Scope,
		[Value = Item.SourcePin.Get(), Mime = Source.MimeType, Images = &Images, Eligibility]
		(const NeoStackNativeChat::FBackgroundJobCancellation& Cancel)
		{
			if (!Eligibility->Load()) return FACPToolResultImage();
			return NeoStackAssistantImages::Capture(Value, Mime, *Images, *Eligibility, Cancel);
		});
	Captures.Add(MoveTemp(Item));
	if (!Ticker.IsValid()) Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPersistence::Poll), .03f);
	return true;
}
bool FPersistence::Poll(float)
{
	check(IsInGameThread());
	if (bStopped) return false;
	for (int32 Index = Captures.Num() - 1; Index >= 0; --Index)
	{
		if (!Captures[Index].Future.IsReady()) continue;
		FCapture Item = MoveTemp(Captures[Index]); Captures.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		auto Result = Item.Future.Consume();
		Manager.FinishAssistantImageCapture(Item.Identity, Item.Eligibility.ToSharedRef(), Result ? MoveTemp(Result.GetValue()) : FACPToolResultImage());
		// SourcePin releases here on the GT, never on a worker's destructor path.
	}
	for (int32 Index = Pending.Num() - 1; Index >= 0; --Index)
	{
		if (!Pending[Index].Future.IsReady()) continue;
		FPending Item = MoveTemp(Pending[Index]); Pending.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		Item.Future.Consume();
		Manager.FinishImagePersistence(Item.SessionId, Item.MessageIndex, Item.MessageId, Item.AttachmentId, Item.Publication.ToSharedRef(), true, Item.PartIndex);
	}
	if (Pending.IsEmpty() && Captures.IsEmpty())
	{
		// Poll is also used by the owned CPU fixture. Remove the registered
		// callback even when this drain was not entered by FTSTicker itself.
		if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
		Ticker.Reset(); return false;
	}
	return true;
}
void FPersistence::Shutdown()
{
	check(IsInGameThread());
	if (bStopped) return;
	bStopped = true;
	if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	Ticker.Reset(); Scope.Cancel();
	for (auto& Item : Pending) Item.Publication->bEligible.Store(false);
	for (auto& Item : Captures) Item.Eligibility->Store(false);
	Jobs.Shutdown();
	for (auto& Item : Pending) Manager.FinishImagePersistence(Item.SessionId, Item.MessageIndex, Item.MessageId, Item.AttachmentId, Item.Publication.ToSharedRef(), false, Item.PartIndex);
	Pending.Reset();
	for (auto& Item : Captures)
	{
		FACPToolResultImage Empty;
		Manager.FinishAssistantImageCapture(Item.Identity, Item.Eligibility.ToSharedRef(), MoveTemp(Empty), false);
	}
	Captures.Reset(); // GT releases pins only after the worker has joined.
}
namespace PromptImagePersistencePrivate
{
FPersistence* GetService()
{
	check(IsInGameThread());
	if (bServiceStopped) return nullptr;
	if (!Service)
	{
		// Attachment startup already loads this dependency. No module/disk work is
		// introduced into the accepted-message path if it is unexpectedly absent.
		auto* Images = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
		if (!Images) return nullptr;
		Service = MakeUnique<FPersistence>(FACPSessionManager::Get(), FNeoStackChatStore::Get(), *Images,
			FPaths::ProjectSavedDir() / TEXT("NeoStackAI/ChatImages"));
	}
	return Service.Get();
}
} // namespace PromptImagePersistencePrivate
bool QueueAssistantCapture(const FACPAssistantImageIdentity& Identity, const FACPAssistantImageSource& Source,
	const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility)
{
	auto* Current = PromptImagePersistencePrivate::GetService();
	return Current && Current->QueueAssistantCapture(Identity, Source, Eligibility);
}
TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe> QueuePersistence(const FString& SessionId, int32 MessageIndex,
	const FGuid& MessageId, const FACPToolResultImage& Image, EACPUserImageSaveState* OutState, int32 PartIndex)
{
	check(IsInGameThread());
	if (OutState) *OutState = EACPUserImageSaveState::Unavailable;
	auto* Current = PromptImagePersistencePrivate::GetService();
	if (!Current) return {};
	return Current->Queue(SessionId, MessageIndex, MessageId, Image, OutState, PartIndex);
}
void ShutdownPersistence()
{
	using namespace PromptImagePersistencePrivate;
	check(IsInGameThread()); bServiceStopped = true;
	if (Service) Service->Shutdown();
	Service.Reset();
}
bool PollPersistence()
{
	using namespace PromptImagePersistencePrivate;
	check(IsInGameThread());
	return Service && Service->Poll(0.0f);
}
}
