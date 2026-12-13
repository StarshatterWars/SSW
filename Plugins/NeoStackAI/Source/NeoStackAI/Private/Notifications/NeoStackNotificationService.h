// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"
class SWindow;
class FGenericWindow;

namespace NeoStackNotifications
{
// Module-owned, independent of how many native/WebUI panels are open.
void Startup();
void Shutdown();
FGuid PreviewSound(const FSoftObjectPath& Path, float Volume, TFunction<void(bool, const FString&)> Completion);
void CancelPreview(const FGuid& Id);
// Existing Slate windows only; remains usable after application deactivation.
// Selection does not show, focus, flash or create any native window.
TSharedPtr<FGenericWindow> FindAttentionWindow(const TSharedPtr<SWindow>& ActiveWindow,
	const TArray<TSharedRef<SWindow>>& TopLevelWindows);

// Event identity also guards async loads: a resolved request, closed chat or
// newer turn must not play a stale sound when loading eventually completes.
class FEventTracker
{
public:
	void Begin(const FString& Session)
	{
		auto& Entry = Sessions.FindOrAdd(Session);
		if (!Entry.bArmed) { Entry = FEntry(); Entry.Revision = ++Revision; Entry.bArmed = true; }
	}
	uint64 Finish(const FString& Session)
	{
		auto* Entry = Sessions.Find(Session);
		if (!Entry || !Entry->bArmed) return 0;
		Entry->bArmed = false; Entry->Pending.Reset(); return Entry->Revision;
	}
	uint64 Request(const FString& Session, const FString& Id)
	{
		auto& Entry = Sessions.FindOrAdd(Session);
		if (!Entry.Revision) Entry.Revision = ++Revision;
		if (Id.IsEmpty() || Entry.Seen.Contains(Id) || Entry.Seen.Num() >= 256) return 0;
		Entry.Seen.Add(Id); Entry.Pending.Add(Id); return Entry.Revision;
	}
	void Resolve(const FString& Session, const FString& Id) { if (auto* Entry = Sessions.Find(Session)) Entry->Pending.Remove(Id); }
	bool IsCurrent(const FString& Session, uint64 Value, const FString& Request = FString()) const
	{
		const auto* Entry = Sessions.Find(Session);
		return Entry && Value != 0 && Entry->Revision == Value && (Request.IsEmpty() || Entry->Pending.Contains(Request));
	}
	void Close(const FString& Session) { Sessions.Remove(Session); }
private:
	struct FEntry { uint64 Revision = 0; bool bArmed = false; TSet<FString> Seen, Pending; };
	TMap<FString, FEntry> Sessions;
	uint64 Revision = 0;
};
}
