// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// Editor-action helpers — open and close asset editors in one call, with the
// "no GEditor / no AssetEditorSubsystem yet" guard handled once.
//
// Every asset editor NeoStack opens through these helpers is recorded in a
// process-wide weak list (GetEditorsOpenedByNeoStack). FNeoLuaState consults
// that list before an Undo-based rollback so editors opened outside a Lua
// segment's OnAssetOpenedInEditor window are closed too: a rooted editor object
// during UndoTransaction hits UObject::MarkAsGarbage's check(!IsRooted()) when
// the undone record created that object. Editors the user opened themselves are
// never listed and never closed.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

class UObject;
class IAssetEditorInstance;

namespace NeoLuaEditor
{

// Open the asset editor for the given asset. Returns false if no GEditor, no
// AssetEditorSubsystem, or asset is null. Records the asset on success.
NEOSTACKAI_API bool OpenAssetEditor(UObject* Asset);

// Close all open asset editors for the given asset. Returns the number of editors closed.
// Forgets the asset in the NeoStack-opened registry.
NEOSTACKAI_API int32 CloseAssetEditorsFor(UObject* Asset);

// Close every open asset editor (e.g. before destructive bulk operations).
NEOSTACKAI_API bool CloseAllAssetEditors();

// Open the asset editor and pump Slate up to MaxTickSteps until the editor is
// actually initialized. Returns the live IAssetEditorInstance, or nullptr if the
// editor never opened within the tick budget. If the editor is already open,
// returns immediately. Records the asset when the editor is (or becomes) open.
//
// Centralizes the "OpenEditorForAsset -> Tick -> FindEditorForAsset" sequence.
NEOSTACKAI_API IAssetEditorInstance* OpenAssetEditorAndWait(
    UObject* Asset,
    int32 MaxTickSteps = 40,
    bool bFocusIfOpen = false);

// Record that NeoStack opened an editor for Asset (used by the helpers above
// and by callers that open editors through other engine entry points).
NEOSTACKAI_API void RememberOpenedEditor(UObject* Asset);

// Drop Asset from the NeoStack-opened registry (call when closing it).
NEOSTACKAI_API void ForgetOpenedEditor(UObject* Asset);

// Assets whose editors NeoStack opened and that still have an open editor.
// Stale entries (collected assets, editors closed by the user) are pruned.
// Game thread only.
NEOSTACKAI_API TArray<TWeakObjectPtr<UObject>> GetEditorsOpenedByNeoStack();

}
