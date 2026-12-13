// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaEditorActions.h"
#include "Lua/LuaSubsystem.h"

#include "Framework/Application/SlateApplication.h"
#include "RenderingThread.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace NeoLuaEditor
{

namespace
{
	// Process-wide record of assets whose editors NeoStack opened. Weak so a
	// deleted or collected asset never keeps anything alive; pruned on read.
	TArray<TWeakObjectPtr<UObject>>& OpenedByNeoStack()
	{
		static TArray<TWeakObjectPtr<UObject>> Registry;
		return Registry;
	}
}

void RememberOpenedEditor(UObject* Asset)
{
	if (!Asset || !IsInGameThread())
	{
		return;
	}
	OpenedByNeoStack().AddUnique(Asset);
}

void ForgetOpenedEditor(UObject* Asset)
{
	if (!Asset || !IsInGameThread())
	{
		return;
	}
	OpenedByNeoStack().RemoveAll([Asset](const TWeakObjectPtr<UObject>& Weak)
	{
		return !Weak.IsValid() || Weak.Get() == Asset;
	});
}

TArray<TWeakObjectPtr<UObject>> GetEditorsOpenedByNeoStack()
{
	TArray<TWeakObjectPtr<UObject>>& Registry = OpenedByNeoStack();
	UAssetEditorSubsystem* Sub = NeoLuaSubsystem::GetEditor<UAssetEditorSubsystem>();
	Registry.RemoveAll([Sub](const TWeakObjectPtr<UObject>& Weak)
	{
		UObject* Asset = Weak.Get();
		if (!Asset)
		{
			return true;
		}
		// The user (or an earlier rollback) may already have closed it.
		return Sub && Sub->FindEditorForAsset(Asset, /*bFocusIfOpen=*/false) == nullptr;
	});
	return Registry;
}

bool OpenAssetEditor(UObject* Asset)
{
	if (!Asset) return false;
	UAssetEditorSubsystem* Sub = NeoLuaSubsystem::GetEditor<UAssetEditorSubsystem>();
	if (!Sub) return false;
	const bool bOpened = Sub->OpenEditorForAsset(Asset);
	if (bOpened)
	{
		RememberOpenedEditor(Asset);
	}
	return bOpened;
}

int32 CloseAssetEditorsFor(UObject* Asset)
{
	if (!Asset) return 0;
	ForgetOpenedEditor(Asset);
	UAssetEditorSubsystem* Sub = NeoLuaSubsystem::GetEditor<UAssetEditorSubsystem>();
	if (!Sub) return 0;
	return Sub->CloseAllEditorsForAsset(Asset);
}

bool CloseAllAssetEditors()
{
	OpenedByNeoStack().Reset();
	UAssetEditorSubsystem* Sub = NeoLuaSubsystem::GetEditor<UAssetEditorSubsystem>();
	return Sub ? Sub->CloseAllAssetEditors() : false;
}

IAssetEditorInstance* OpenAssetEditorAndWait(UObject* Asset, int32 MaxTickSteps, bool bFocusIfOpen)
{
	if (!Asset) return nullptr;
	UAssetEditorSubsystem* Sub = NeoLuaSubsystem::GetEditor<UAssetEditorSubsystem>();
	if (!Sub) return nullptr;

	// Fast path: already open. It may have been opened by the user; only
	// record it when NeoStack actually asked for it below.
	if (IAssetEditorInstance* Existing = Sub->FindEditorForAsset(Asset, bFocusIfOpen))
	{
		return Existing;
	}

	Sub->OpenEditorForAsset(Asset);

	// Pump Slate until the editor reports ready. Sleep would block the game
	// thread and prevent the editor from ever initializing.
	for (int32 i = 0; i < MaxTickSteps; ++i)
	{
		if (IAssetEditorInstance* Instance = Sub->FindEditorForAsset(Asset, bFocusIfOpen))
		{
			RememberOpenedEditor(Asset);
			return Instance;
		}
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().Tick();
		}
		FlushRenderingCommands();
	}
	// The request went out even though the editor did not report ready in
	// time; it can still finish opening on a later tick.
	RememberOpenedEditor(Asset);
	return nullptr;
}

}
