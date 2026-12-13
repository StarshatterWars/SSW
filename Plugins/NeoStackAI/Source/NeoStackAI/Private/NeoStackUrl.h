// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

/**
 * Opening links in the user's default browser.
 *
 * UE 5.5-5.7 pick the browser themselves: they read the legacy
 * `UrlAssociations\http\UserChoice` registry key and, when it is missing or
 * unreadable, fall back to `HKCR\http\shell\open\command`, which is usually
 * Edge. Recent Windows 11 builds keep the default elsewhere, so a user with
 * Chrome as the default can get Edge. UE 5.8 asks Windows instead. This helper
 * asks Windows on every engine: web links go through the Windows shell.
 */
namespace NeoStackUrl
{
/** http:// or https:// with no whitespace, quotes or control characters. */
bool IsWebUrl(const FString& Url);

/** Open a link in the default browser (web links) or its registered handler.
 *  Honors UE's ShouldLaunchUrl / LaunchCustomHandlerForURL hooks. */
bool Open(const FString& Url, FString* OutError = nullptr);

/** Multi-line report of how this machine resolves the default browser: the
 *  legacy and current registry choices, what Windows resolves, and UE's
 *  fallback. For `NSAI.BrowserInfo`; contains no user data beyond app IDs. */
FString DescribeBrowserResolution();
}
