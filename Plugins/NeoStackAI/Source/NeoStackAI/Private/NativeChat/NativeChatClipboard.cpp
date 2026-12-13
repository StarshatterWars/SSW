// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatClipboard.h"
#if PLATFORM_WINDOWS
#include "Framework/Application/SlateApplication.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace NeoStackNativeChat
{
ENativeClipboardCapability NativeClipboardCapability()
{
#if PLATFORM_WINDOWS || PLATFORM_MAC
	return ENativeClipboardCapability::CheckedWriter;
#else
	// Linux's exported engine ClipboardCopy is void. Linking another SDL instance
	// or looking up runtime symbols is not a supported checked clipboard seam.
	return ENativeClipboardCapability::Unavailable;
#endif
}
#if PLATFORM_WINDOWS
namespace
{
struct FWindowsClipboardOps
{
	HWND Owner = nullptr;
	bool HasOwner() const
	{
		DWORD ProcessId = 0;
		return Owner && ::IsWindow(Owner)
			&& ::GetWindowThreadProcessId(Owner, &ProcessId) == ::GetCurrentThreadId()
			&& ProcessId == ::GetCurrentProcessId();
	}
	void* Allocate(SIZE_T Bytes) { return ::GlobalAlloc(GMEM_MOVEABLE, Bytes); }
	void Free(void* Memory) { ::GlobalFree(Memory); }
	void* Lock(void* Memory) { return ::GlobalLock(Memory); }
	bool Unlock(void* Memory)
	{
		::SetLastError(ERROR_SUCCESS);
		return ::GlobalUnlock(Memory) != 0 || ::GetLastError() == ERROR_SUCCESS;
	}
	bool Open() { return ::OpenClipboard(Owner) != 0; }
	bool Empty() { return ::EmptyClipboard() != 0; }
	bool Publish(void* Memory) { return ::SetClipboardData(CF_UNICODETEXT, Memory) != nullptr; }
	bool Close() { return ::CloseClipboard() != 0; }
};
}
#endif
#if !PLATFORM_MAC
bool TryCopyNativeText(const FString& Text)
{
	if (!IsInGameThread()) return false;
#if PLATFORM_WINDOWS
	// A real owned editor HWND is necessary: OpenClipboard(nullptr) followed by
	// EmptyClipboard leaves no owner and can make SetClipboardData fail.
	FWindowsClipboardOps Ops;
	Ops.Owner = ::GetActiveWindow();
	if (!Ops.HasOwner() && FSlateApplication::IsInitialized())
		Ops.Owner = static_cast<HWND>(const_cast<void*>(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr)));
	return ClipboardPrivate::TryCopyText(Text, Ops);
#else
	// The engine's portable ClipboardCopy API returns void. Do not claim success
	// or risk its platform fatal paths by pretending that void is an outcome.
	return false;
#endif
}
#endif
}
