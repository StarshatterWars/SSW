// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

/**
 * After the editor connects to a detached daemon, chats the daemon still has
 * open for this project are resumed and attached rather than restarted, and
 * the most recent one is selected so the user lands back on the agent that
 * kept working while the editor was away.
 */
namespace NeoStackDetachedRuntime
{
void RegisterReattach();
void UnregisterReattach();
/** The chat ids a chat-list refresh would reattach, most recent first (pure, for tests). */
TArray<FString> LiveChatsToReattach();
}
