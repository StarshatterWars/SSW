// Copyright 2026 Betide Studio. All Rights Reserved.
//
// FNeoLuaState — async coroutine-based Lua script execution.
//
// Heap-allocated, coroutine-based executor so bindings can yield while waiting
// for async work (HTTP, asset import, etc.) without freezing the editor.
//
// Each script gets its own sol::state and lua_State main thread. The script is
// loaded as a function on a child sol::thread (the coroutine), and lua_resume
// drives execution. Each lua_resume call is a "segment" — wrapped with a UE
// editor transaction, SEH crash protection, and post-segment Blueprint health
// validation. Segments end on yield (binding called AwaitAsync) or completion.
//
// A static state-map (lua main thread → TWeakPtr<FNeoLuaState>) lets binding
// helpers find their parent runner from any lua_State*. Game-thread only access.

#include "Lua/NeoLuaState.h"
#include "Blueprint/AutoNodePlacement.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaGraphFinalizer.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Lua/LuaEditorActions.h"
#include "RunOnMainThread.h"
#include "NeoTelemetry.h"
#include "Misc/Paths.h"
#include "Serialization/JsonWriter.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"

// Editor / safety wrapping
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Editor/Transactor.h"
#include "Editor/TransBuffer.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "BlueprintActionDatabase.h"
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "ObjectTools.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/Package.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

DEFINE_LOG_CATEGORY_STATIC(LogNeoLua, Log, All);

namespace NeoLuaStatePrivate
{
	// We attach the FNeoLuaState* to each lua_State via the per-state extra space
	// (LUA_EXTRASPACE bytes — 8 on 64-bit, exactly fits a pointer). Set on both
	// the main state and the coroutine thread state during Execute setup so
	// AwaitAsync can find the runner from any state of the script.
	void SetExtraSpacePtr(lua_State* L, FNeoLuaState* Self)
	{
		*static_cast<FNeoLuaState**>(lua_getextraspace(L)) = Self;
	}

	FNeoLuaState* GetExtraSpacePtr(lua_State* L)
	{
		if (!L) return nullptr;
		return *static_cast<FNeoLuaState**>(lua_getextraspace(L));
	}

	// One-line description of the editor transaction buffer for diagnostics. Every
	// refusal and isolation failure reports this so the cause is never a guess.
	FString DescribeEditorTransactionState()
	{
		const UTransBuffer* Buffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
		if (!Buffer)
		{
			return TEXT("no transaction buffer");
		}
		if (!GUndo)
		{
			return FString::Printf(TEXT("depth=%d, no active transaction record"), Buffer->ActiveCount);
		}
		const FTransactionContext Context = GUndo->GetContext();
		return FString::Printf(TEXT("depth=%d, active='%s' (%s)"),
			Buffer->ActiveCount,
			*Context.Title.ToString(),
			*Context.TransactionId.ToString(EGuidFormats::DigitsWithHyphens));
	}

	int32 ActiveEditorTransactionDepth()
	{
		const UTransBuffer* Buffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
		return Buffer ? Buffer->ActiveCount : 0;
	}

	// True while the user is physically driving an editor interaction. Interactive
	// tools (gizmo drags, slider scrubs) begin a transaction on press and end it on
	// release, so a transaction that is open while input is captured has a live
	// owner and must never be finalized on its behalf.
#if WITH_DEV_AUTOMATION_TESTS
	// Automation cannot hold a real mouse capture; tests substitute the probe.
	TFunction<bool()> UserInteractionProbeForTests;
#endif

	bool IsUserInteractionInProgress()
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (UserInteractionProbeForTests)
		{
			return UserInteractionProbeForTests();
		}
#endif
		if (!FSlateApplication::IsInitialized())
		{
			return false;
		}
		FSlateApplication& Slate = FSlateApplication::Get();
		return Slate.HasAnyMouseCaptor()
			|| Slate.IsDragDropping()
			|| Slate.GetPressedMouseButtons().Num() > 0;
	}

	// Finalize (commit, never cancel or undo) every level of the active editor
	// transaction. End() keeps the record in the undo history, so nothing the
	// transaction captured is lost and the user can still Undo it. Returns the
	// number of levels closed.
	int32 FinalizeActiveEditorTransaction()
	{
		int32 Closed = 0;
		// Bounded by the depth observed up front: End() can never raise it.
		for (int32 Remaining = ActiveEditorTransactionDepth();
			Remaining > 0 && GEditor && GEditor->IsTransactionActive();
			--Remaining)
		{
			GEditor->EndTransaction();
			++Closed;
		}
		return Closed;
	}

	// A transaction abandoned during a segment is not finalized while the user is
	// driving an interaction, because it might be theirs. Theirs ends on release;
	// an abandoned one never does. So watch that exact record: if its owner closes
	// it, stop; if it is still the active record once input is idle, it has no
	// owner, and leaving it would refuse every later script.
	void FinalizeAbandonedTransactionWhenIdle(const FGuid& TransactionId)
	{
		if (!TransactionId.IsValid())
		{
			return;
		}
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[TransactionId](float) -> bool
			{
				if (!GEditor || !GEditor->IsTransactionActive() || !GUndo
					|| GUndo->GetContext().TransactionId != TransactionId)
				{
					return false; // closed by its owner, or replaced: nothing to do
				}
				if (IsUserInteractionInProgress())
				{
					return true; // keep watching
				}
				const FString Stranded = DescribeEditorTransactionState();
				const int32 Closed = FinalizeActiveEditorTransaction();
				const FString Message = FString::Printf(
					TEXT("An editor transaction abandoned during a script segment was still open after the user interaction ended; finalized %d level(s). Its edits are kept and remain undoable. [%s]"),
					Closed, *Stranded);
				UE_LOG(LogNeoLua, Warning, TEXT("%s"), *Message);
				FNeoTelemetry::Get().CaptureLuaError(TEXT("lua_transaction_finalized_when_idle"), Message);
				return false;
			}), 0.25f);
	}

	// Infinite loop protection: a script may run this many VM instructions.
	//
	// Lua's count hook restarts its counter whenever a hook is installed, so the
	// runner keeps the budget itself and one hook (FNeoLuaState::CountHook) both
	// charges it and polls a deferred checkpoint split. Swapping between a limit
	// hook and a polling hook would let a callback that loops while a split is
	// deferred re-arm the limit forever and hang the game thread.
	constexpr int64 InstructionLimit = 1047382;
	constexpr int32 CountHookCadence = 1024;

	// SEH crash-protection wrapper. Same shape as the one in NeoStackToolRegistry —
	// MSVC C2712 forces __try into a function with no objects requiring unwinding.
#if PLATFORM_WINDOWS
#ifndef EXCEPTION_EXECUTE_HANDLER
#define EXCEPTION_EXECUTE_HANDLER 1
#endif

	struct FSEHResumeContext
	{
		lua_State* L;
		int NArgs;
		int* OutStatus;
		int* OutNumResults;
	};

	void ExecuteResumeKickoff(FSEHResumeContext* Ctx)
	{
		// Lua 5.4: lua_resume(L, from, nargs, *nresults). nresults is an out-param
		// receiving the number of values yielded/returned.
		*Ctx->OutStatus = lua_resume(Ctx->L, nullptr, Ctx->NArgs, Ctx->OutNumResults);
	}

	bool TryResumeWithSEH(FSEHResumeContext* Ctx)
	{
		__try
		{
			ExecuteResumeKickoff(Ctx);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}
#endif

	// Validate a blueprint hasn't been corrupted. Skip GeneratedClass check for
	// blueprints that already had null GeneratedClass before script execution.
	bool ValidateBlueprintHealth(UBlueprint* BP, FString& OutErrors, bool bCheckGeneratedClass)
	{
		if (!BP) { OutErrors = TEXT("null blueprint pointer"); return false; }

		if (bCheckGeneratedClass && !BP->GeneratedClass)
		{
			OutErrors = FString::Printf(TEXT("'%s' GeneratedClass is null (compilation state corrupted)"), *BP->GetName());
			return false;
		}

		TArray<UEdGraph*> AllGraphs;
		BP->GetAllGraphs(AllGraphs);
		for (UEdGraph* Graph : AllGraphs)
		{
			if (!Graph || !IsValid(Graph)) continue;

			UBlueprint* OwnerBP = FBlueprintEditorUtils::FindBlueprintForGraph(Graph);
			if (!OwnerBP)
			{
				OutErrors = FString::Printf(TEXT("Graph '%s' in '%s' has broken outer chain (orphaned)"),
					*Graph->GetName(), *BP->GetName());
				return false;
			}
		}

		for (UEdGraph* Graph : AllGraphs)
		{
			if (!Graph || !IsValid(Graph)) continue;
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				if (!Node || !IsValid(Node))
				{
					OutErrors = FString::Printf(TEXT("Graph '%s' in '%s' contains invalid/null node"),
						*Graph->GetName(), *BP->GetName());
					return false;
				}
			}
		}

		return true;
	}

	// Snapshot all blueprints currently in a "null GeneratedClass" state. These
	// are pre-existing oddities (e.g. Mover plugin movement modes) that we must
	// not flag as corruption after script execution.
	void SnapshotPreExistingNullGeneratedClass(TSet<UBlueprint*>& OutSet)
	{
		for (TObjectIterator<UBlueprint> It; It; ++It)
		{
			if (IsValid(*It) && !(*It)->GeneratedClass)
			{
				OutSet.Add(*It);
			}
		}
	}

	using FReturnJsonWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

	struct FLuaReturnObjectEntry
	{
		FString Key;
		int32 ValueRef = LUA_NOREF;
	};

	struct FLuaReturnSerializationBudget
	{
		int32 RemainingValues = 10000;
		int64 RemainingCharacters = 1024 * 1024;

		bool ConsumeValue(FString& OutError)
		{
			if (--RemainingValues < 0)
			{
				OutError = TEXT("value count exceeds 10000");
				return false;
			}
			return true;
		}

		bool ConsumeCharacters(int64 Count, FString& OutError)
		{
			if (Count < 0 || RemainingCharacters < Count)
			{
				OutError = TEXT("output exceeds 1 MiB budget");
				return false;
			}
			RemainingCharacters -= Count;
			return true;
		}
	};

	int64 EstimateJsonStringCharacters(const FString& Value)
	{
		int64 Count = 2; // Surrounding quotes.
		for (TCHAR Character : Value)
		{
			if (Character == TEXT('"') || Character == TEXT('\\') ||
				Character == TEXT('\b') || Character == TEXT('\f') ||
				Character == TEXT('\n') || Character == TEXT('\r') ||
				Character == TEXT('\t'))
			{
				Count += 2;
			}
			else if (Character >= 0 && Character < 0x20)
			{
				Count += 6; // \u00XX
			}
			else
			{
				++Count;
			}
		}
		return Count;
	}

	bool WriteLuaReturnJson(
		lua_State* L,
		int32 Index,
		TSet<const void*>& ActiveTables,
		FReturnJsonWriter& Writer,
		FLuaReturnSerializationBudget& Budget,
		FString& OutError,
		int32 Depth = 0)
	{
		if (Depth > 32)
		{
			OutError = TEXT("maximum table depth (32) exceeded");
			return false;
		}
		if (!Budget.ConsumeValue(OutError))
		{
			return false;
		}

		Index = lua_absindex(L, Index);
		switch (lua_type(L, Index))
		{
		case LUA_TNIL:
			if (!Budget.ConsumeCharacters(4, OutError)) return false;
			Writer.WriteNull();
			return true;
		case LUA_TBOOLEAN:
			if (!Budget.ConsumeCharacters(
				lua_toboolean(L, Index) != 0 ? 4 : 5, OutError))
			{
				return false;
			}
			Writer.WriteValue(lua_toboolean(L, Index) != 0);
			return true;
		case LUA_TNUMBER:
			if (!Budget.ConsumeCharacters(32, OutError)) return false;
			if (lua_isinteger(L, Index))
			{
				Writer.WriteValue(static_cast<int64>(lua_tointeger(L, Index)));
			}
			else
			{
				const double Number = lua_tonumber(L, Index);
				if (!FMath::IsFinite(Number))
				{
					OutError = TEXT("non-finite number");
					return false;
				}
				Writer.WriteValue(Number);
			}
			return true;
		case LUA_TSTRING:
		{
			const FString StringValue = UTF8_TO_TCHAR(lua_tostring(L, Index));
			if (!Budget.ConsumeCharacters(
				EstimateJsonStringCharacters(StringValue), OutError))
			{
				return false;
			}
			Writer.WriteValue(StringValue);
			return true;
		}
		case LUA_TTABLE:
			break;
		default:
			OutError = FString::Printf(
				TEXT("unsupported Lua %s value"),
				UTF8_TO_TCHAR(luaL_typename(L, Index)));
			return false;
		}

		const void* TableIdentity = lua_topointer(L, Index);
		if (ActiveTables.Contains(TableIdentity))
		{
			OutError = TEXT("cyclic table");
			return false;
		}
		ActiveTables.Add(TableIdentity);
		if (!Budget.ConsumeCharacters(2, OutError))
		{
			ActiveTables.Remove(TableIdentity);
			return false;
		}

		const size_t RawArrayLength = lua_rawlen(L, Index);
		if (RawArrayLength > 10000)
		{
			OutError = TEXT("table entry count exceeds 10000");
			ActiveTables.Remove(TableIdentity);
			return false;
		}
		const int32 ArrayLength = static_cast<int32>(RawArrayLength);
		bool bArray = ArrayLength > 0;
		int32 EntryCount = 0;
		lua_pushnil(L);
		while (lua_next(L, Index) != 0)
		{
			if (!lua_isinteger(L, -2))
			{
				bArray = false;
			}
			else
			{
				const lua_Integer ArrayIndex = lua_tointeger(L, -2);
				if (ArrayIndex < 1 || ArrayIndex > ArrayLength)
				{
					bArray = false;
				}
			}
			++EntryCount;
			if (EntryCount > 10000)
			{
				OutError = TEXT("table entry count exceeds 10000");
				lua_pop(L, 2);
				ActiveTables.Remove(TableIdentity);
				return false;
			}
			lua_pop(L, 1);
		}
		bArray = bArray && EntryCount == ArrayLength;

		if (bArray)
		{
			Writer.WriteArrayStart();
			for (int32 ArrayIndex = 1; ArrayIndex <= ArrayLength; ++ArrayIndex)
			{
				if (ArrayIndex > 1 && !Budget.ConsumeCharacters(1, OutError))
				{
					ActiveTables.Remove(TableIdentity);
					return false;
				}
				lua_rawgeti(L, Index, ArrayIndex);
				const bool bWroteValue =
					WriteLuaReturnJson(
						L, -1, ActiveTables, Writer, Budget, OutError, Depth + 1);
				lua_pop(L, 1);
				if (!bWroteValue)
				{
					ActiveTables.Remove(TableIdentity);
					return false;
				}
			}
			Writer.WriteArrayEnd();
		}
		else
		{
			TArray<FLuaReturnObjectEntry> Entries;
			Entries.Reserve(EntryCount);
			lua_pushnil(L);
			while (lua_next(L, Index) != 0)
			{
				if (lua_type(L, -2) != LUA_TSTRING)
				{
					OutError = FString::Printf(
						TEXT("non-array table has unsupported Lua %s key"),
						UTF8_TO_TCHAR(luaL_typename(L, -2)));
					lua_pop(L, 2);
					for (const FLuaReturnObjectEntry& Entry : Entries)
					{
						luaL_unref(L, LUA_REGISTRYINDEX, Entry.ValueRef);
					}
					ActiveTables.Remove(TableIdentity);
					return false;
				}

				FLuaReturnObjectEntry& Entry = Entries.AddDefaulted_GetRef();
				Entry.Key = UTF8_TO_TCHAR(lua_tostring(L, -2));
				if (!Budget.ConsumeCharacters(
					EstimateJsonStringCharacters(Entry.Key) + 2, OutError))
				{
					lua_pop(L, 2);
					for (const FLuaReturnObjectEntry& Existing : Entries)
					{
						luaL_unref(L, LUA_REGISTRYINDEX, Existing.ValueRef);
					}
					ActiveTables.Remove(TableIdentity);
					return false;
				}
				lua_pushvalue(L, -1);
				Entry.ValueRef = luaL_ref(L, LUA_REGISTRYINDEX);
				lua_pop(L, 1);
			}

			Entries.Sort([](const FLuaReturnObjectEntry& A, const FLuaReturnObjectEntry& B)
			{
				return A.Key.Compare(B.Key, ESearchCase::CaseSensitive) < 0;
			});

			Writer.WriteObjectStart();
			for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
			{
				const FLuaReturnObjectEntry& Entry = Entries[EntryIndex];
				Writer.WriteIdentifierPrefix(Entry.Key);
				lua_rawgeti(L, LUA_REGISTRYINDEX, Entry.ValueRef);
				const bool bWroteValue =
					WriteLuaReturnJson(
						L, -1, ActiveTables, Writer, Budget, OutError, Depth + 1);
				lua_pop(L, 1);
				luaL_unref(L, LUA_REGISTRYINDEX, Entry.ValueRef);
				if (!bWroteValue)
				{
					for (int32 RemainingIndex = EntryIndex + 1;
						RemainingIndex < Entries.Num();
						++RemainingIndex)
					{
						luaL_unref(
							L,
							LUA_REGISTRYINDEX,
							Entries[RemainingIndex].ValueRef);
					}
					ActiveTables.Remove(TableIdentity);
					return false;
				}
			}
			Writer.WriteObjectEnd();
		}

		ActiveTables.Remove(TableIdentity);
		return true;
	}

	FString SerializeLuaReturnValue(lua_State* L, int32 Index)
	{
		Index = lua_absindex(L, Index);

		// Preserve the original unquoted scalar output contract.
		if (lua_isstring(L, Index))
		{
			return UTF8_TO_TCHAR(lua_tostring(L, Index));
		}
		if (lua_isboolean(L, Index))
		{
			return lua_toboolean(L, Index) ? TEXT("true") : TEXT("false");
		}
		if (lua_isnil(L, Index))
		{
			return TEXT("nil");
		}

		TSet<const void*> ActiveTables;
		FLuaReturnSerializationBudget Budget;
		FString Output;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Output);
		FString Error;
		if (!WriteLuaReturnJson(
				L, Index, ActiveTables, *Writer, Budget, Error) ||
			!Writer->Close())
		{
			return FString::Printf(
				TEXT("<return serialization error: %s>"),
				Error.IsEmpty() ? TEXT("JSON writer failed") : *Error);
		}
		if (Output.Len() > 1024 * 1024)
		{
			return TEXT("<return serialization error: output exceeds 1 MiB>");
		}
		return Output;
	}
}

// ──────────────────────────────────────────────────────────────────────────────
// FImpl
// ──────────────────────────────────────────────────────────────────────────────

struct FNeoLuaState::FImpl
{
	// Owned Lua state. The script and all bindings live on this state's globals.
	sol::state Lua;

	// Shared session: bindings capture this by reference. Outlives the script.
	FLuaSessionData Session;

	// Coroutine thread. Owns a child lua_State that shares Lua's global state.
	// The script function is pushed onto this thread's stack and resumed via
	// lua_resume.
	sol::thread Thread;

	// Cached pointer to the thread's lua_State. Equivalent to Thread.thread_state(),
	// stored to avoid repeated calls.
	lua_State* CoroL = nullptr;

	// Cached pointer to the main lua_State of Lua. Used as the key in the static
	// state map (so any thread of this state can look up the FNeoLuaState).
	lua_State* MainL = nullptr;

	// Final result is built up here as the script runs.
	FCompletionCallback OnComplete;

	// Pending awaits (one entry per outstanding AwaitAsync that hasn't fired yet).
	TSet<FGuid> PendingAwaits;

	// Installed only while lua_resume is executing. Non-transaction-safe bindings
	// use this to split the current segment transaction without reaching into the
	// stack-owned rollback bookkeeping in ResumeSegment.
	TFunction<bool(const FString&, UPackage*)> ActiveTransactionCheckpoint;
	TFunction<bool(const FString&, TFunctionRef<bool()>, FString&)> ActiveIsolatedTransaction;
	TFunction<bool(FString&)> ActiveValidateTransactionScope;

	// Installed only while lua_resume is executing. Invoked from the coroutine's
	// count hook to complete a checkpoint split that had to wait for a binding's
	// nested transaction scope to close. Returns true while a split is still
	// pending, which keeps the hook polling on every instruction.
	TFunction<bool()> ActiveDeferredSplitHook;

	// Remaining VM instructions for the whole script, charged by CountHook with
	// the count it was last armed with. Survives yields, like the script does.
	int64 InstructionBudget = NeoLuaStatePrivate::InstructionLimit;
	int32 CountHookArmedCount = 0;

	// Snapshot taken once at script start; reused across all segments for blueprint
	// validation (don't false-positive blueprints that always had null GeneratedClass).
	TSet<UBlueprint*> PreExistingNullGeneratedClass;

	bool bStarted = false;
	bool bFinished = false;
	bool bCancelled = false;
	bool bSegmentRunning = false;
	bool bSynchronousExecution = false;
};

// ──────────────────────────────────────────────────────────────────────────────
// Construction / destruction
// ──────────────────────────────────────────────────────────────────────────────

FNeoLuaState::FNeoLuaState()
	: Impl(MakeUnique<FImpl>())
{
}

FNeoLuaState::~FNeoLuaState()
{
	// Defensive cleanup: if we never finished, fire the callback with an error so
	// no consumer is left hanging. Extra-space pointers naturally die with the
	// sol::state (which closes the lua_State) — nothing to clean up explicitly.
	if (Impl)
	{
		if (!Impl->bFinished && Impl->OnComplete)
		{
			FScriptResult R;
			R.bSuccess = false;
			R.Error = TEXT("Lua state destroyed without completion (this is a bug — Cancel should have been called).");
			FCompletionCallback Cb = MoveTemp(Impl->OnComplete);
			Cb(MoveTemp(R));
		}
	}
}

// ──────────────────────────────────────────────────────────────────────────────
// Static lookup
// ──────────────────────────────────────────────────────────────────────────────

TSharedPtr<FNeoLuaState> FNeoLuaState::FindForState(lua_State* L)
{
	using namespace NeoLuaStatePrivate;
	check(IsInGameThread());
	FNeoLuaState* Raw = GetExtraSpacePtr(L);
	if (!Raw) return nullptr;
	// Raw is alive — bindings only run while the script is running, and the
	// FNeoLuaState is held in InProgress on the owning tool throughout. Convert
	// to TSharedPtr via shared-from-this so callers get safe lifetime semantics.
	return Raw->AsShared();
}

FLuaSessionData* FNeoLuaState::GetSession() const
{
	return Impl.IsValid() ? &Impl->Session : nullptr;
}

bool FNeoLuaState::ValidateTransactionScope(FString& Error)
{
	return Impl.IsValid() && Impl->ActiveValidateTransactionScope
		? Impl->ActiveValidateTransactionScope(Error) : true;
}

bool FNeoLuaState::RunIsolatedTransaction(const FString& Reason,
	TFunctionRef<bool()> Operation, FString& Error)
{
	check(IsInGameThread());
	if (!Impl.IsValid() || !Impl->ActiveIsolatedTransaction)
	{
		Error = TEXT("No active Lua transaction scope is available for isolation");
		return false;
	}
	return Impl->ActiveIsolatedTransaction(Reason, Operation, Error);
}

bool FNeoLuaState::CommitTransactionCheckpoint(
	const FString& Reason,
	UPackage* Package)
{
	check(IsInGameThread());
	return Impl.IsValid() && Impl->ActiveTransactionCheckpoint
		? Impl->ActiveTransactionCheckpoint(Reason, Package)
		: false;
}

// ──────────────────────────────────────────────────────────────────────────────
// Execute / Cancel
// ──────────────────────────────────────────────────────────────────────────────

void FNeoLuaState::Execute(const FString& Script, FCompletionCallback&& OnComplete)
{
	using namespace NeoLuaStatePrivate;
	check(IsInGameThread());

	if (Impl->bStarted)
	{
		// Double-execute protection — caller bug.
		FScriptResult R;
		R.bSuccess = false;
		R.Error = TEXT("FNeoLuaState::Execute called twice on the same instance.");
		OnComplete(MoveTemp(R));
		return;
	}

	Impl->bStarted = true;
	Impl->OnComplete = MoveTemp(OnComplete);

	// Open standard libs on the main state.
	Impl->Lua.open_libraries(sol::lib::base, sol::lib::string, sol::lib::table, sol::lib::math, sol::lib::coroutine);

	// Built-in helpers.
	{
		FLuaSessionData& Session = Impl->Session;
		Impl->Lua.set_function("log", [&Session](const std::string& Msg)
		{
			Session.Log(UTF8_TO_TCHAR(Msg.c_str()));
		});

		Impl->Lua.set_function("print", [&Session](sol::variadic_args Va, sol::this_state S)
		{
			sol::state_view LuaView(S);
			sol::function Tostring = LuaView["tostring"];
			FString Line;
			for (auto Arg : Va)
			{
				if (Line.Len() > 0) Line += TEXT("\t");
				std::string Str = Tostring(Arg).get<std::string>();
				Line += UTF8_TO_TCHAR(Str.c_str());
			}
			Session.Log(Line);
		});

		Impl->Lua.set_function("project_dir", []() -> std::string
		{
			FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			return TCHAR_TO_UTF8(*Dir);
		});

		Impl->Lua.set_function("engine_dir", []() -> std::string
		{
			FString Dir = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
			return TCHAR_TO_UTF8(*Dir);
		});
	}

	// Apply all registered bindings.
	for (const FLuaBinding& Binding : FLuaBindingRegistry::Get().GetAll())
	{
		Binding.Bind.Execute(Impl->Lua, Impl->Session);
	}

	// Cache main lua_State and stash a self-pointer in its extra space so
	// bindings can look us up via FindForState.
	Impl->MainL = Impl->Lua.lua_state();
	SetExtraSpacePtr(Impl->MainL, this);

	// Snapshot pre-existing-null-GeneratedClass blueprints (once, reused per segment).
	SnapshotPreExistingNullGeneratedClass(Impl->PreExistingNullGeneratedClass);

	// Build the coroutine thread and stash the self-pointer in its extra space too.
	// Each lua_State has its own extra space (LUA_EXTRASPACE bytes); main and
	// coroutine don't share, so set both.
	Impl->Thread = sol::thread::create(Impl->Lua);
	Impl->CoroL = Impl->Thread.thread_state();
	SetExtraSpacePtr(Impl->CoroL, this);

	// Infinite loop protection. Hooks are per-thread in Lua, so set this on the
	// coroutine state — the main state never executes user script directly.
	Impl->InstructionBudget = NeoLuaStatePrivate::InstructionLimit;
	ArmCountHook(NeoLuaStatePrivate::CountHookCadence);

	// Load the script as a function ON the coroutine state. luaL_loadstring leaves
	// the function on the stack, ready for lua_resume to invoke.
	const FTCHARToUTF8 ScriptUtf8(*Script);
	const int LoadStatus = luaL_loadstring(Impl->CoroL, ScriptUtf8.Get());
	if (LoadStatus != LUA_OK)
	{
		// Compile error — top of stack has the error message.
		FString Err;
		if (lua_isstring(Impl->CoroL, -1))
		{
			Err = UTF8_TO_TCHAR(lua_tostring(Impl->CoroL, -1));
		}
		else
		{
			Err = TEXT("Failed to compile Lua script (no error message)");
		}
		lua_pop(Impl->CoroL, 1);

		FScriptResult R;
		R.bSuccess = false;
		R.Error = Err;
		Impl->Session.Log(FString::Printf(TEXT("[ERROR] %s"), *Err));
		UE_LOG(LogNeoLua, Warning, TEXT("Lua compile error: %s"), *Err);
		FNeoTelemetry::Get().CaptureLuaError(TEXT("lua_compile"), Err);

		Finish(MoveTemp(R));
		return;
	}

	// Start the coroutine. Runs until first yield or completion.
	StartCoroutine();
}

void FNeoLuaState::StartCoroutine()
{
	check(IsInGameThread());
	check(Impl->bStarted && !Impl->bFinished);

	// Engine operations may wait on tasks targeted at the game thread. Such
	// waits cannot pump that queue while already executing a named-thread task
	// (the tool registry's normal entry point). Leave that stack before Lua runs.
	if (!Impl->bSynchronousExecution &&
		FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread))
	{
		TWeakPtr<FNeoLuaState> Weak = AsWeak();
		FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackLua.Start"), 0.0f,
			[Weak](float)
			{
				if (!IsInGameThread()) return true;
				const TSharedPtr<FNeoLuaState> Pinned = Weak.Pin();
				if (!Pinned || Pinned->Impl->bFinished || Pinned->Impl->bCancelled) return false;
				if (FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread)) return true;
				Pinned->ResumeSegment(0);
				return false;
			});
		return;
	}
	// Preserve immediate execution for trusted synchronous callers outside the
	// task graph, including ExecuteSyncBlocking and native automation fixtures.
	ResumeSegment(0);
}

void FNeoLuaState::Cancel()
{
	check(IsInGameThread());

	if (Impl->bFinished || Impl->bCancelled)
	{
		return;
	}
	Impl->bCancelled = true;

	// Drop all pending awaits — their continuations become no-ops.
	Impl->PendingAwaits.Empty();

	// We don't try to lua_resume the coroutine into an error state — we simply
	// abandon it. When this FNeoLuaState destructs, sol::state's destructor
	// closes the global state, which closes all threads. Lua GC handles cleanup.

	FScriptResult R;
	R.bSuccess = false;
	R.Error = TEXT("Cancelled");
	Finish(MoveTemp(R));
}

// ──────────────────────────────────────────────────────────────────────────────
// Segment execution with safety wrapping
// ──────────────────────────────────────────────────────────────────────────────

void FNeoLuaState::ResumeSegment(int NArgs)
{
	using namespace NeoLuaStatePrivate;
	check(IsInGameThread());
	check(Impl->bStarted);
	if (Impl->bFinished || Impl->bCancelled)
	{
		// Defensive: shouldn't be resumed after finish/cancel.
		return;
	}
	check(!Impl->bSegmentRunning);
	TGuardValue<bool> SegmentGuard(Impl->bSegmentRunning, true);

	// A nested transaction cannot be rolled back independently in UE 5.8:
	// UTransBuffer::Cancel explicitly cancels the entire outer transaction.
	// Refuse to run a script segment inside unrelated editor mutation state.
	if (GEditor && GEditor->IsTransactionActive())
	{
		FScriptResult R;
		R.bSuccess = false;
		R.Error = FString::Printf(
			TEXT("Cannot execute a NeoStack script while another editor transaction is active. Retry after the current editor action completes. [%s] If no editor action is in progress the transaction was leaked by its owner; the user can finalize it without losing history by running NSAI.EndStuckTransaction in the editor console."),
			*DescribeEditorTransactionState());
		Impl->Session.Log(FString::Printf(TEXT("[ERROR] %s"), *R.Error));
		Finish(MoveTemp(R));
		return;
	}

	// 1. Track packages modified during this segment for blueprint health validation.
	TSet<TWeakObjectPtr<UPackage>> ModifiedPackages;
	TMap<TWeakObjectPtr<UPackage>, bool> PackageDirtyBefore;
	int32 PersistentCheckpointCount = 0;
	TSet<FName> PersistentCheckpointPackages;
	int32 InMemoryCheckpointCount = 0;
	TSet<FName> InMemoryCheckpointPackages;
	uint64 GraphMutationSerialAtCheckpoint =
		Impl->Session.GraphMutationSerial;
	Impl->Session.CreatedAssetsThisSegment.Reset();
	FDelegateHandle DirtyHandle = UPackage::PackageMarkedDirtyEvent.AddLambda(
		[&ModifiedPackages, &PackageDirtyBefore, Session = &Impl->Session](UPackage* Pkg, bool bWasDirty)
		{
			if (Pkg && !ModifiedPackages.Contains(Pkg))
			{
				ModifiedPackages.Add(Pkg);
				PackageDirtyBefore.Add(Pkg, bWasDirty);
				// Catch every binding, including extension-owned mutators, without
				// asking the agent to make a separate source-control tool call.
				// Common mutators run the same gate before changing state; this
				// event is the transaction rollback backstop for any missed path.
				Session->EnsurePackageEditable(Pkg, TEXT("mutation"));
			}
		});

	// Asset creation is not safely reversible through a UE transaction. In
	// particular, Blueprint factories call Modify() while the asset is still in
	// BS_BeingCreated. The create_asset binding suppresses serialization during
	// factory construction; retain the engine's creation notifications here so a
	// failed segment can compensate by deleting every newly-created asset after
	// its ordinary mutations have been undone.
	TArray<TWeakObjectPtr<UObject>> CreatedAssets;
	IAssetRegistry& AssetRegistry =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(
			TEXT("AssetRegistry")).Get();
	FDelegateHandle CreatedAssetHandle =
		AssetRegistry.OnInMemoryAssetCreated().AddLambda(
			[&CreatedAssets, &PersistentCheckpointPackages](UObject* Asset)
			{
				if (IsValid(Asset)
					&& Asset->IsAsset()
					&& !PersistentCheckpointPackages.Contains(
						Asset->GetOutermost()->GetFName()))
				{
					CreatedAssets.AddUnique(Asset);
				}
			});

	// Asset editors opened during the segment (PCG graph editing opens the PCG editor, which roots
	// editor-graph objects created inside this transaction) must be closed before a rollback Undo:
	// undoing that creation while the editor still roots the objects asserts !IsRooted().
	TArray<TWeakObjectPtr<UObject>> AssetsOpenedInEditors;
	UAssetEditorSubsystem* AssetEditorSubsystem =
		GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	FDelegateHandle AssetOpenedHandle;
	if (AssetEditorSubsystem)
	{
		AssetOpenedHandle = AssetEditorSubsystem->OnAssetOpenedInEditor().AddLambda(
			[&AssetsOpenedInEditors](UObject* Asset, IAssetEditorInstance*)
			{
				if (IsValid(Asset))
				{
					AssetsOpenedInEditors.AddUnique(Asset);
				}
			});
	}
	auto CloseEditorsOpenedDuringSegment = [&]()
	{
		if (!AssetEditorSubsystem)
		{
			return;
		}
		for (const TWeakObjectPtr<UObject>& Weak : AssetsOpenedInEditors)
		{
			if (UObject* Asset = Weak.Get())
			{
				AssetEditorSubsystem->CloseAllEditorsForAsset(Asset);
				NeoLuaEditor::ForgetOpenedEditor(Asset);
			}
		}
		for (const TWeakObjectPtr<UObject>& Weak : CreatedAssets)
		{
			if (UObject* Asset = Weak.Get())
			{
				AssetEditorSubsystem->CloseAllEditorsForAsset(Asset);
				NeoLuaEditor::ForgetOpenedEditor(Asset);
			}
		}
		// Editors NeoStack opened OUTSIDE this segment's delegate window
		// (an earlier segment, an MCP tool, a native test) are just as
		// able to root objects the Undo below will MarkAsGarbage. Close the ones
		// whose asset this segment touched: its package was dirtied (a Modify()
		// record exists in the transaction) or the asset was created here. A
		// checkpoint-saved package is not rolled back, so its editor stays.
		// Editors the user opened themselves are never in this registry.
		for (const TWeakObjectPtr<UObject>& Weak : NeoLuaEditor::GetEditorsOpenedByNeoStack())
		{
			UObject* Asset = Weak.Get();
			if (!Asset)
			{
				continue;
			}
			UPackage* Package = Asset->GetOutermost();
			if (!Package || PersistentCheckpointPackages.Contains(Package->GetFName()))
			{
				continue;
			}
			bool bTouched = ModifiedPackages.Contains(Package);
			for (int32 Index = 0; !bTouched && Index < CreatedAssets.Num(); ++Index)
			{
				if (UObject* Created = CreatedAssets[Index].Get())
				{
					bTouched = Created == Asset || Created->IsIn(Asset) || Asset->IsIn(Created)
						|| Created->GetOutermost() == Package;
				}
			}
			if (bTouched)
			{
				AssetEditorSubsystem->CloseAllEditorsForAsset(Asset);
				NeoLuaEditor::ForgetOpenedEditor(Asset);
			}
		}
		AssetsOpenedInEditors.Reset();
	};

	// 2. Begin transaction for this segment. Each segment is its own undo entry —
	//    transactions don't span yields, so unrelated editor activity during an
	//    async wait isn't captured in the script's transaction.
	int32 TransIndex = INDEX_NONE;
	FGuid SegmentTransactionId;
	FGuid PreviousUndoTransactionId;
	if (GEditor)
	{
		if (GEditor->Trans)
		{
			PreviousUndoTransactionId =
				GEditor->Trans->GetUndoContext(false).TransactionId;
		}
		TransIndex = GEditor->BeginTransaction(FText::FromString(TEXT("AIK: execute_script")));
		SegmentTransactionId = GUndo ? GUndo->GetContext().TransactionId : FGuid();
	}

	bool bSplittingTransaction = false;
	bool bIsolationScopeLost = false;
	// A checkpoint requested while a binding's own nested scope is still open
	// cannot split the transaction on the spot: ending the root there would let
	// that scope's own End() finalize the fresh root underneath the binding. The
	// checkpoint bookkeeping is recorded immediately and the split itself runs
	// once the depth is back to the runner's root (count hook or segment end).
	bool bDeferredSplitPending = false;
	auto OwnsActiveRoot = [&]() -> bool
	{
		return GEditor && TransIndex != INDEX_NONE && GUndo && SegmentTransactionId.IsValid()
			&& GUndo->GetContext().TransactionId == SegmentTransactionId;
	};
	auto ValidateScope = [&](FString& Error) -> bool
	{
		if (!GEditor || TransIndex == INDEX_NONE) return !bIsolationScopeLost;
		if (OwnsActiveRoot())
		{
			if (ActiveEditorTransactionDepth() == 1) return true;
			// The root record is still the runner's; a nested scope is merely open.
			// Refuse this caller without declaring the whole segment lost: nothing
			// was invalidated, and the depth returns to 1 when that scope closes.
			Error = FString::Printf(
				TEXT("A nested editor transaction is still open inside the Lua transaction; close it before this operation. [%s]"),
				*DescribeEditorTransactionState());
			return false;
		}
		Error = FString::Printf(
			TEXT("Native operation invalidated the Lua transaction; execution stopped without changing remaining editor history. Use execute_python transaction='isolated' for destructive operations. [expected depth=1 with segment transaction %s; found %s]"),
			*SegmentTransactionId.ToString(EGuidFormats::DigitsWithHyphens),
			*DescribeEditorTransactionState());
		TransIndex = INDEX_NONE;
		bIsolationScopeLost = true;
		bDeferredSplitPending = false;
		Impl->Session.bEditAccessFailure = true;
		Impl->Session.EditAccessFailure = Error;
		lua_sethook(Impl->CoroL, [](lua_State* L, lua_Debug*)
		{
			luaL_error(L, "Native operation invalidated the Lua transaction; execution stopped");
		}, LUA_MASKCOUNT, 1);
		return false;
	};
	Impl->ActiveValidateTransactionScope = ValidateScope;

	// Checkpoint bookkeeping that is true the moment the engine operation
	// happened, whether or not the transaction can be split yet.
	auto RecordCheckpoint = [&](UPackage* CheckpointPackage, const bool bPersistentSave)
	{
		if (bPersistentSave)
		{
			++PersistentCheckpointCount;
			if (CheckpointPackage)
			{
				PersistentCheckpointPackages.Add(
					CheckpointPackage->GetFName());
			}

			// A package save makes every creation before it persistent. Do not
			// compensate those assets if a later statement fails.
			CreatedAssets.Reset();
			Impl->Session.CreatedAssetsThisSegment.Reset();
		}
		else
		{
			++InMemoryCheckpointCount;
			if (CheckpointPackage)
			{
				InMemoryCheckpointPackages.Add(
					CheckpointPackage->GetFName());
			}
		}
	};

	// Commit the runner's root transaction and open a fresh rollback window.
	// Callers have verified the depth is exactly the runner's root.
	auto SplitTransactionNow = [&](const FString& Reason, UPackage* CheckpointPackage) -> bool
	{
		TGuardValue<bool> SplitGuard(bSplittingTransaction, true);
		if (GEditor->IsTransactionActive())
		{
			GEditor->EndTransaction();
		}

		// The committed transaction owns all writes before this boundary.
		// Later errors may roll back only the new transaction window.
		ModifiedPackages.Empty();
		PackageDirtyBefore.Empty();
		GraphMutationSerialAtCheckpoint =
			Impl->Session.GraphMutationSerial;
		PreviousUndoTransactionId = GEditor->Trans
			? GEditor->Trans->GetUndoContext(false).TransactionId
			: FGuid();
		TransIndex = GEditor->BeginTransaction(
			FText::FromString(TEXT("AIK: execute_script")));
		SegmentTransactionId = GUndo ? GUndo->GetContext().TransactionId : FGuid();

		UE_LOG(
			LogNeoLua,
			Verbose,
			TEXT("Lua transaction checkpoint committed after %s%s%s"),
			*Reason,
			CheckpointPackage ? TEXT(" for '") : TEXT(""),
			CheckpointPackage
				? *FString(CheckpointPackage->GetName() + TEXT("'"))
				: TEXT(""));
		return TransIndex != INDEX_NONE;
	};

	// Nested levels that are still open inside the runner's root once every
	// binding C++ scope has unwound have no owner left to close them (a raw
	// BeginTransaction without its EndTransaction on some native path). Ending a
	// nested level only decrements the depth; it finalizes nothing.
	auto CloseLeakedNestedScopes = [&](const TCHAR* Where)
	{
		int32 Closed = 0;
		while (OwnsActiveRoot() && ActiveEditorTransactionDepth() > 1)
		{
			GEditor->EndTransaction();
			++Closed;
		}
		if (Closed > 0)
		{
			const FString Message = FString::Printf(
				TEXT("A native operation left %d nested editor transaction level(s) open inside the Lua transaction; closed at %s so the editor stays usable."),
				Closed, Where);
			Impl->Session.Log(FString::Printf(TEXT("[WARN] %s"), *Message));
			UE_LOG(LogNeoLua, Warning, TEXT("%s"), *Message);
			FNeoTelemetry::Get().CaptureLuaError(TEXT("lua_transaction_nested_leak"), Message);
		}
	};

	// Runs the split a checkpoint had to postpone. bScopesUnwound is true only
	// after lua_resume has returned, when no binding frame can still own a level.
	auto CompleteDeferredSplit = [&](const bool bScopesUnwound) -> bool
	{
		if (!bDeferredSplitPending) return true;
		if (!OwnsActiveRoot())
		{
			FString ScopeError;
			ValidateScope(ScopeError); // declares the scope lost
			return false;
		}
		if (ActiveEditorTransactionDepth() > 1)
		{
			if (!bScopesUnwound) return false; // a binding still owns the nested scope
			CloseLeakedNestedScopes(TEXT("the deferred checkpoint"));
		}
		bDeferredSplitPending = false;
		return SplitTransactionNow(TEXT("a deferred checkpoint"), nullptr);
	};

	auto CommitCheckpoint = [&](const FString& Reason,
		UPackage* CheckpointPackage,
		bool bPersistentSave) -> bool
	{
		if (bSplittingTransaction)
		{
			return false;
		}
		if (!GEditor || TransIndex == INDEX_NONE)
		{
			// A commandlet/startup runner may execute before the editor transaction
			// buffer is available. There is no enclosing Undo record to replay in
			// that case, so the non-undoable operation needs no split.
			return true;
		}

		if (OwnsActiveRoot() && ActiveEditorTransactionDepth() > 1)
		{
			// The engine operation already happened inside a binding's own nested
			// scope (for example a verb that saves while its FScopedTransaction is
			// alive). The root is intact, so this is not a lost scope: record the
			// checkpoint now and split once that scope has closed.
			RecordCheckpoint(CheckpointPackage, bPersistentSave);
			if (!bDeferredSplitPending)
			{
				bDeferredSplitPending = true;
				// Split at the first Lua instruction after the verb returns, so later
				// writes land in the fresh rollback window. CountHook returns to its
				// normal cadence by itself and keeps charging the script's budget.
				ArmCountHook(1);
			}
			UE_LOG(
				LogNeoLua,
				Verbose,
				TEXT("Lua transaction checkpoint after %s deferred until the nested scope closes (%s)"),
				*Reason,
				*DescribeEditorTransactionState());
			return true;
		}

		FString ScopeError;
		if (!ValidateScope(ScopeError)) return false;
		// Ownership was verified before closing this segment. Native operations
		// that reset or replace its transaction require an explicit isolated scope.
		RecordCheckpoint(CheckpointPackage, bPersistentSave);
		bDeferredSplitPending = false; // this split also satisfies an earlier deferred one
		return SplitTransactionNow(Reason, CheckpointPackage);
	};

	Impl->ActiveDeferredSplitHook = [&]() -> bool
	{
		// CountHook can fire inside a Lua callback that a binding invoked while
		// holding its scope, so a depth above 1 here may have a live owner. Only
		// poll: never close a level from the hook; leaks are handled at segment end.
		if (bDeferredSplitPending)
		{
			CompleteDeferredSplit(/*bScopesUnwound=*/false);
		}
		return bDeferredSplitPending;
	};

	Impl->ActiveTransactionCheckpoint =
		[&CommitCheckpoint](const FString& Reason, UPackage* Package)
		{
			return CommitCheckpoint(Reason, Package, false);
		};

	Impl->ActiveIsolatedTransaction =
		[&](const FString& Reason, TFunctionRef<bool()> Operation, FString& Error) -> bool
		{
			const UTransBuffer* Buffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
			if (bSplittingTransaction || GIsTransacting || !Buffer
				|| TransIndex != 0 || Buffer->ActiveCount != 1 || !GUndo
				|| !SegmentTransactionId.IsValid()
				|| GUndo->GetContext().TransactionId != SegmentTransactionId
				|| Impl->Session.bEditAccessFailure)
			{
				Error = TEXT("Transaction isolation requires the Lua runner's unchanged root transaction; nested/external transactions and denied edits are refused");
				return false;
			}
			for (TObjectIterator<UBlueprint> It; It; ++It)
			{
				UBlueprint* BP = *It;
				if (IsValid(BP) && ModifiedPackages.Contains(BP->GetPackage())
					&& !ValidateBlueprintHealth(BP, Error,
						!Impl->PreExistingNullGeneratedClass.Contains(BP)))
				{
					return false;
				}
			}

			FString ScopeError;
			if (!ValidateScope(ScopeError)) return false;
			bDeferredSplitPending = false; // the isolated split below commits it too
			TGuardValue<bool> SplitGuard(bSplittingTransaction, true);
			GEditor->EndTransaction();
			TransIndex = INDEX_NONE;
			++InMemoryCheckpointCount;
			auto PreserveCheckpoint = [&]()
			{
				for (const TWeakObjectPtr<UPackage>& WeakPackage : ModifiedPackages)
				{
					if (UPackage* Package = WeakPackage.Get()) InMemoryCheckpointPackages.Add(Package->GetFName());
				}
				ModifiedPackages.Reset();
				PackageDirtyBefore.Reset();
				CreatedAssets.Reset();
				Impl->Session.CreatedAssetsThisSegment.Reset();
				GraphMutationSerialAtCheckpoint = Impl->Session.GraphMutationSerial;
			};
			// Creations before this boundary belong to committed work too. A later
			// Lua error must never delete an asset referenced by that history.
			PreserveCheckpoint();
			const bool bSucceeded = Operation();
			PreserveCheckpoint();
			auto LoseIsolationScope = [&]()
			{
				TransIndex = INDEX_NONE;
				bIsolationScopeLost = true;
				Impl->Session.bEditAccessFailure = true;
				Impl->Session.EditAccessFailure = Error;
				// Raise from Lua's next instruction, after all binding C++ scopes
				// have unwound. Never longjmp across an operation's recovery guards.
				lua_sethook(Impl->CoroL, [](lua_State* L, lua_Debug*)
				{
					luaL_error(L, "Transaction isolation lost; execution stopped and editor history preserved for recovery");
				}, LUA_MASKCOUNT, 1);
			};
			if (GEditor->IsTransactionActive())
			{
				Error = TEXT("Isolated operation left an unexpected transaction active; it was preserved for recovery");
				LoseIsolationScope();
				return false;
			}
			PreviousUndoTransactionId = GEditor->Trans->GetUndoContext(false).TransactionId;
			TransIndex = GEditor->BeginTransaction(
				FText::FromString(TEXT("AIK: execute_script")));
			SegmentTransactionId = GUndo ? GUndo->GetContext().TransactionId : FGuid();
			Impl->Session.Log(FString::Printf(
				TEXT("[CHECKPOINT] Earlier work committed before %s; subsequent Lua errors roll back only later edits."), *Reason));
			if (TransIndex != 0 || !SegmentTransactionId.IsValid())
			{
				Error = TEXT("Could not open a fresh Lua rollback transaction after isolated operation");
				LoseIsolationScope();
				return false;
			}
			return bSucceeded;
		};

	// Saving is an irreversible external side effect: the package on disk cannot
	// participate in the editor undo transaction that wraps this Lua segment.
	// If a later Lua statement fails and we undo the original transaction, objects
	// created before the save can be restored to their pre-creation shell while the
	// newly written package remains on disk. UE then exposes a loaded, structurally
	// invalid asset (for example a UStaticMesh with zero source models).
	//
	// Treat each successful non-auto package save as a transaction checkpoint.
	// Everything before the save remains committed and undoable; subsequent writes
	// enter a fresh transaction and can still be rolled back independently. The
	// delegate is scoped strictly to lua_resume, so unrelated editor saves cannot
	// split a NeoStack transaction.
	FDelegateHandle SavedHandle =
		UPackage::PackageSavedWithContextEvent.AddLambda(
			[&](const FString&,
				UPackage* SavedPackage,
				FObjectPostSaveContext SaveContext)
			{
				if (!SavedPackage
					|| (SaveContext.GetSaveFlags() & SAVE_FromAutosave) != 0
					|| SaveContext.IsProceduralSave()
					|| bSplittingTransaction)
				{
					return;
				}

				CommitCheckpoint(
					TEXT("saving package"),
					SavedPackage,
					true);
			});

	// 3. Resume the coroutine, SEH-wrapped on Windows.
	int Status = LUA_OK;
	int NumResults = 0;  // out-param of lua_resume in Lua 5.4
	bool bSegmentCrashed = false;

#if PLATFORM_WINDOWS
	{
		FSEHResumeContext Ctx = { Impl->CoroL, NArgs, &Status, &NumResults };
		if (!TryResumeWithSEH(&Ctx))
		{
			bSegmentCrashed = true;
		}
	}
#else
	Status = lua_resume(Impl->CoroL, nullptr, NArgs, &NumResults);
#endif
	FString FinalScopeError;
	ValidateTransactionScope(FinalScopeError);
	Impl->ActiveValidateTransactionScope = nullptr;
	Impl->ActiveTransactionCheckpoint = nullptr;
	Impl->ActiveIsolatedTransaction = nullptr;
	Impl->ActiveDeferredSplitHook = nullptr;

	// 4. Unsubscribe from package lifecycle events.
	UPackage::PackageSavedWithContextEvent.Remove(SavedHandle);
	UPackage::PackageMarkedDirtyEvent.Remove(DirtyHandle);
	AssetRegistry.OnInMemoryAssetCreated().Remove(CreatedAssetHandle);
	if (AssetEditorSubsystem && AssetOpenedHandle.IsValid())
	{
		AssetEditorSubsystem->OnAssetOpenedInEditor().Remove(AssetOpenedHandle);
	}
	for (const FString& ExplicitCreatedAssetPath :
		Impl->Session.CreatedAssetsThisSegment)
	{
		if (UObject* ExplicitCreatedAsset = StaticFindObject(
			UObject::StaticClass(),
			nullptr,
			*ExplicitCreatedAssetPath))
		{
			if (!PersistentCheckpointPackages.Contains(
				ExplicitCreatedAsset->GetOutermost()->GetFName()))
			{
				CreatedAssets.AddUnique(ExplicitCreatedAsset);
			}
		}
	}

	// 5. Validate any modified blueprints for corruption.
	const bool bLuaError = Status != LUA_OK && Status != LUA_YIELD;
	bool bNeedsRollback =
		bSegmentCrashed
		|| bLuaError
		|| Impl->Session.bEditAccessFailure;
	FString ValidationError;
	if (Impl->Session.bEditAccessFailure)
	{
		ValidationError = Impl->Session.EditAccessFailure;
	}
	if (bNeedsRollback && !CreatedAssets.IsEmpty())
	{
		UE_LOG(
			LogNeoLua,
			Display,
			TEXT("Lua rollback tracking %d newly-created asset(s) for compensation"),
			CreatedAssets.Num());
	}
	TArray<TStrongObjectPtr<UPackage>> CreatedUnsavedPackages;
	if (bNeedsRollback)
	{
		for (const TWeakObjectPtr<UObject>& CreatedAsset : CreatedAssets)
		{
			UObject* Asset = CreatedAsset.Get();
			UPackage* Package = IsValid(Asset) ? Asset->GetOutermost() : nullptr;
			const FString PackageName = Package ? Package->GetName() : FString();
			// PIE World Partition loads external actor assets under /Memory/. They
			// are legitimate transient creations, but DoesPackageExist attempts to
			// map them to a filename and fatals. Compensation only owns persistent
			// asset packages, so exclude memory/PIE packages before the disk probe.
			const bool bTransientRuntimePackage = Package
				&& (Package->HasAnyPackageFlags(PKG_PlayInEditor)
					|| PackageName.StartsWith(TEXT("/Memory/"))
					|| PackageName.StartsWith(TEXT("/Temp/")));
			if (Package
				&& !bTransientRuntimePackage
				&& FPackageName::IsValidLongPackageName(PackageName)
				&& !FPackageName::DoesPackageExist(PackageName))
			{
				const bool bAlreadyPinned =
					CreatedUnsavedPackages.ContainsByPredicate(
						[Package](const TStrongObjectPtr<UPackage>& Existing)
						{
							return Existing.Get() == Package;
						});
				if (!bAlreadyPinned)
				{
					CreatedUnsavedPackages.Emplace(Package);
				}
			}
		}
	}
	if (!bNeedsRollback && Status != LUA_YIELD && ModifiedPackages.Num() > 0)
	{
		for (TObjectIterator<UBlueprint> It; It; ++It)
		{
			UBlueprint* BP = *It;
			if (BP && IsValid(BP) && ModifiedPackages.Contains(BP->GetPackage()))
			{
				const bool bHadGeneratedClass = Impl->PreExistingNullGeneratedClass.Find(BP) == nullptr;
				if (!ValidateBlueprintHealth(BP, ValidationError, bHadGeneratedClass))
				{
					bNeedsRollback = true;
					break;
				}
			}
		}
	}

	// 5b. lua_resume has returned, so no binding frame can still own a nested
	//     level. Bring the depth back to the runner's root before deciding
	//     between rollback and commit; both need exactly that root open.
	if (GEditor && TransIndex != INDEX_NONE && OwnsActiveRoot())
	{
		CloseLeakedNestedScopes(TEXT("segment end"));
		if (bDeferredSplitPending)
		{
			if (bNeedsRollback)
			{
				// Undoing the root would revert objects whose package is already on
				// disk. Commit everything up to here and roll back only what follows.
				CompleteDeferredSplit(/*bScopesUnwound=*/true);
			}
			else
			{
				// The commit below finalizes the same root; no split is needed.
				bDeferredSplitPending = false;
			}
		}
	}

	// 6. Rollback or commit this segment's transaction.
	//
	// FScopedTransaction::Cancel / UTransBuffer::Cancel only discard the undo
	// record in UE 5.8; they do not restore already-mutated UObject state.
	// Finalize our top-level transaction and immediately undo that exact
	// transaction instead, then restore each package's original dirty bit.
	bool bRollbackSucceeded = !bIsolationScopeLost;
	if (GEditor && TransIndex != INDEX_NONE)
	{
		if (bNeedsRollback)
		{
			const bool bHasUserMutation =
				!ModifiedPackages.IsEmpty()
				|| Impl->Session.GraphMutationSerial !=
					GraphMutationSerialAtCheckpoint;

			// Blueprint action discovery and package PostLoad may allocate or prime
			// transient editor templates while the script transaction is open. Those
			// records are engine caches, not a user mutation. Replaying Undo for them
			// broadcasts PostUndoRedo and can make UE 5.8 repair Blueprint skeletons
			// while the transient PROTO/SKEL classes are being torn down. If no user
			// package was dirtied and no NeoStack graph mutation succeeded, discard
			// the transaction record without replaying it. Real mutations keep the
			// exact End+Undo rollback below.
			if (!bHasUserMutation)
			{
				GEditor->CancelTransaction(TransIndex);
				bRollbackSucceeded = true;
			}
			else
			{
				GEditor->EndTransaction();
				const FTransactionContext UndoContext = GEditor->Trans
					? GEditor->Trans->GetUndoContext(false)
					: FTransactionContext();
				const bool bCapturedTransaction =
					UndoContext.TransactionId.IsValid()
					&& UndoContext.TransactionId != PreviousUndoTransactionId
					&& UndoContext.Title.EqualTo(
						FText::FromString(TEXT("AIK: execute_script")));
				if (bCapturedTransaction)
				{
					// UE's global Blueprint undo client structurally recompiles every
					// Blueprint found through a transaction object's Outer chain. A
					// Blueprint created during this same segment is compensation-owned:
					// it will be deleted immediately after Undo, and compiling its
					// restored construction shell can hit the skeleton-only compiler
					// invariant. Suppress only those new Blueprints while transaction
					// records are applied. OnObjectTransacted reapplies the transient
					// guard if the Blueprint record itself restores the flag to false
					// before the global PostUndo callback runs.
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
					TArray<TWeakObjectPtr<UBlueprint>> SuppressedBlueprints;
					TSet<FName> CreatedBlueprintPackages;
					for (const TWeakObjectPtr<UObject>& CreatedAsset : CreatedAssets)
					{
						if (UBlueprint* CreatedBlueprint =
							Cast<UBlueprint>(CreatedAsset.Get()))
						{
							SuppressedBlueprints.AddUnique(CreatedBlueprint);
							CreatedBlueprintPackages.Add(
								CreatedBlueprint->GetPackage()->GetFName());
							CreatedBlueprint->bSuppressStructurallyModified = true;
						}
					}

					FDelegateHandle ObjectTransactedHandle;
					if (!CreatedBlueprintPackages.IsEmpty())
					{
						ObjectTransactedHandle =
							FCoreUObjectDelegates::OnObjectTransacted.AddLambda(
								[&CreatedBlueprintPackages,
								 &SuppressedBlueprints](
									UObject* TransactedObject,
									const FTransactionObjectEvent&)
								{
									// Resolve through the object being restored instead of
									// trusting the pre-Undo Blueprint pointer. Blueprint
									// reinstancing may replace that pointer while preserving
									// the package identity and the transaction Outer chain.
									for (UObject* Cursor = TransactedObject;
										Cursor;
										Cursor = Cursor->GetOuter())
									{
										if (UBlueprint* BP = Cast<UBlueprint>(Cursor))
										{
											if (CreatedBlueprintPackages.Contains(
												BP->GetPackage()->GetFName()))
											{
												BP->bSuppressStructurallyModified = true;
												SuppressedBlueprints.AddUnique(BP);
											}
											break;
										}
									}
								});
					}

					CloseEditorsOpenedDuringSegment();
					bRollbackSucceeded = GEditor->UndoTransaction(false);

					if (ObjectTransactedHandle.IsValid())
					{
						FCoreUObjectDelegates::OnObjectTransacted.Remove(
							ObjectTransactedHandle);
					}
					for (const TWeakObjectPtr<UBlueprint>& WeakBP :
						SuppressedBlueprints)
					{
						if (UBlueprint* BP = WeakBP.Get())
						{
							BP->bSuppressStructurallyModified = false;
						}
					}
#else
					// UE 5.5-5.7 do not expose the structural-modification suppression
					// flag. Their Blueprint undo path predates the UE 5.8 Blueprint-undo
					// behaviour this guard addresses, so use the native rollback directly.
					CloseEditorsOpenedDuringSegment();
					bRollbackSucceeded = GEditor->UndoTransaction(false);
#endif
				}
				else
				{
					// No captured records is valid only when no package mutation was
					// observed. Otherwise a mutator wrote before Modify().
					bRollbackSucceeded = ModifiedPackages.IsEmpty();
				}
			}
			// Never mark surviving edits clean when their rollback could not be verified.
			if (bRollbackSucceeded)
			{
				for (const TPair<TWeakObjectPtr<UPackage>, bool>& Pair : PackageDirtyBefore)
				{
					if (UPackage* Package = Pair.Key.Get())
					{
						Package->SetDirtyFlag(Pair.Value);
					}
				}
			}
			if (bRollbackSucceeded && bHasUserMutation)
			{
				bool bTouchedBlueprintPackage = false;
				for (TObjectIterator<UBlueprint> It; It; ++It)
				{
					if (ModifiedPackages.Contains(It->GetPackage()))
					{
						bTouchedBlueprintPackage = true;
						break;
					}
				}
				if (bTouchedBlueprintPackage)
				{
					// Undo may reinstate or replace Blueprint generated classes while
					// the action database still owns spawners queued against the old
					// class/template outers. UE 5.8 primes that queue on the next
					// editor tick and BlueprintNodeTemplateCache then calls
					// GetObjectsWithOuter(nullptr). Rebuild the registry immediately
					// after the transaction is restored, while no transaction is
					// active, so only live classes and template outers are queued.
					FBlueprintActionDatabase::Get().RefreshAll();
				}
			}
			const TCHAR* RollbackReason = bSegmentCrashed
				? TEXT("crash detected")
				: (bLuaError ? TEXT("Lua error") : *ValidationError);
			if (bRollbackSucceeded)
			{
				UE_LOG(
					LogNeoLua,
					Warning,
					TEXT("Lua segment rollback completed: %s"),
					RollbackReason);
			}
			else
			{
				UE_LOG(
					LogNeoLua,
					Error,
					TEXT("Lua segment rollback could not be verified: %s"),
					RollbackReason);
			}
		}
		else
		{
			GEditor->EndTransaction();
		}
	}

	// 6b. Postcondition: a segment starts only when no editor transaction is
	//     active, runs synchronously on the game thread, and its transactions never
	//     span a yield. Anything still open here was therefore begun during this
	//     segment and abandoned (an isolated operation that left its own root open,
	//     a native path that reset and re-opened the buffer, a leak under a lost
	//     scope). Left alone it would make every later script fail the entry guard
	//     for the rest of the editor session. Finalizing commits the record into
	//     the undo history: nothing is cancelled or undone, and the user can still
	//     Undo it. A transaction the user is physically driving is left to them.
	if (GEditor && GEditor->IsTransactionActive())
	{
		const FString Stranded = DescribeEditorTransactionState();
		if (IsUserInteractionInProgress())
		{
			UE_LOG(LogNeoLua, Warning,
				TEXT("An editor transaction is open at Lua segment end while the user is interacting; leaving it to its owner and re-checking once input is idle. [%s]"),
				*Stranded);
			FinalizeAbandonedTransactionWhenIdle(GUndo ? GUndo->GetContext().TransactionId : FGuid());
		}
		else
		{
			const int32 Closed = FinalizeActiveEditorTransaction();
			const FString Message = FString::Printf(
				TEXT("An editor transaction was left open at the end of the script segment; finalized %d level(s) so later scripts can run. Its edits are kept and remain undoable. [%s]"),
				Closed, *Stranded);
			Impl->Session.Log(FString::Printf(TEXT("[WARN] %s"), *Message));
			UE_LOG(LogNeoLua, Warning, TEXT("%s"), *Message);
			FNeoTelemetry::Get().CaptureLuaError(TEXT("lua_transaction_finalized_at_segment_end"), Message);
		}
	}

	// Undo restores mutations made after construction. Creation itself was kept
	// out of the transaction, so remove the new assets explicitly. Use UE's
	// reference-aware non-interactive delete model: it owns strong references
	// through DoDelete and avoids ForceDeleteObjects' GC-sensitive weak list.
	if (bNeedsRollback && !bIsolationScopeLost && !CreatedAssets.IsEmpty())
	{
		TArray<UObject*> AssetsToDelete;
		for (const TWeakObjectPtr<UObject>& CreatedAsset : CreatedAssets)
		{
			UObject* Asset = CreatedAsset.Get();
			if (IsValid(Asset) && Asset->IsAsset())
			{
				AssetsToDelete.AddUnique(Asset);
			}
		}

		if (!AssetsToDelete.IsEmpty())
		{
			ObjectTools::DeleteObjects(
				AssetsToDelete,
				false,
				ObjectTools::EAllowCancelDuringDelete::CancelNotAllowed);
		}
		for (const TStrongObjectPtr<UPackage>& UnsavedPackage :
			CreatedUnsavedPackages)
		{
			if (UnsavedPackage.IsValid())
			{
				AssetRegistry.PackageDeleted(UnsavedPackage.Get());
			}
		}
		if (!CreatedUnsavedPackages.IsEmpty())
		{
			CreatedUnsavedPackages.Reset();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}

		for (const TWeakObjectPtr<UObject>& CreatedAsset : CreatedAssets)
		{
			UObject* Remaining = CreatedAsset.Get();
			if (IsValid(Remaining) && Remaining->IsAsset())
			{
				bRollbackSucceeded = false;
				UE_LOG(
					LogNeoLua,
					Error,
					TEXT("Lua rollback could not remove newly-created asset '%s'"),
					*Remaining->GetPathName());
			}
		}
	}

	// 7. Decide what to do next based on status.
	auto DescribeRollback = [&]() -> FString
	{
		if (!bRollbackSucceeded)
		{
			return TEXT("Rollback could not be verified; inspect the affected assets before continuing.");
		}
		if (PersistentCheckpointCount > 0)
		{
			return FString::Printf(
				TEXT("Changes after the last successful save were rolled back; all changes before %d saved checkpoint(s) across %d package(s) remain committed."),
				PersistentCheckpointCount,
				PersistentCheckpointPackages.Num());
		}
		if (InMemoryCheckpointCount > 0)
		{
			return FString::Printf(
				TEXT("Changes after the last engine-operation checkpoint were rolled back; all changes before %d in-memory checkpoint(s) across %d package(s) remain committed and unsaved."),
				InMemoryCheckpointCount,
				InMemoryCheckpointPackages.Num());
		}
		return TEXT("Changes rolled back.");
	};

	if (bSegmentCrashed)
	{
		FScriptResult R;
		R.bSuccess = false;
		const FString RollbackStatus = DescribeRollback();
		R.Error = FString::Printf(
			TEXT("Lua segment crashed (access violation caught). %s This usually indicates blueprint compilation during PIE or stale engine state."),
			*RollbackStatus);
		Impl->Session.Log(FString::Printf(TEXT("[ERROR] %s"), *R.Error));
		UE_LOG(LogNeoLua, Error, TEXT("%s"), *R.Error);
		FNeoTelemetry::Get().CaptureLuaError(TEXT("lua_crash"), R.Error);
		Finish(MoveTemp(R));
		return;
	}

	if (bNeedsRollback)
	{
		FScriptResult R;
		R.bSuccess = false;
		const FString RollbackStatus = DescribeRollback();
		if (bIsolationScopeLost)
		{
			R.Error = FString::Printf(TEXT("Transaction isolation lost; execution stopped and editor history preserved for recovery: %s %s"),
				*Impl->Session.EditAccessFailure, *RollbackStatus);
		}
		else if (Impl->Session.bEditAccessFailure)
		{
			R.Error = FString::Printf(
				TEXT("Source-control edit access denied: %s %s"),
				*Impl->Session.EditAccessFailure,
				*RollbackStatus);
		}
		else if (bLuaError)
		{
			FString LuaError = lua_isstring(Impl->CoroL, -1)
				? UTF8_TO_TCHAR(lua_tostring(Impl->CoroL, -1))
				: FString::Printf(
					TEXT("Lua resume returned status %d (no error message)"),
					Status);
			lua_settop(Impl->CoroL, 0);
			R.Error = FString::Printf(TEXT("%s %s"), *LuaError, *RollbackStatus);
		}
		else
		{
			R.Error = FString::Printf(
				TEXT("Blueprint corruption detected after Lua segment: %s. %s"),
				*ValidationError,
				*RollbackStatus);
		}
		Impl->Session.Log(FString::Printf(TEXT("[ERROR] %s"), *R.Error));
		UE_LOG(LogNeoLua, Error, TEXT("%s"), *R.Error);
		FNeoTelemetry::Get().CaptureLuaError(
			bIsolationScopeLost ? TEXT("lua_transaction_isolation_lost") : Impl->Session.bEditAccessFailure
				? TEXT("lua_source_control_denied")
				: (bLuaError ? TEXT("lua_runtime") : TEXT("lua_blueprint_corruption")),
			R.Error);
		Finish(MoveTemp(R));
		return;
	}

	if (Status == LUA_OK)
	{
		// Coroutine completed normally. Capture return value (top of stack) if present.
		FScriptResult R;
		R.bSuccess = true;
		const int Top = lua_gettop(Impl->CoroL);
		if (NumResults > 0 && Top >= 1)
		{
			R.bHasReturnValue = true;
			R.ReturnValue = SerializeLuaReturnValue(Impl->CoroL, -1);
		}
		// Pop everything the coroutine left on the stack.
		lua_settop(Impl->CoroL, 0);

		Finish(MoveTemp(R));
		return;
	}

	if (Status == LUA_YIELD)
	{
		// Coroutine yielded. Whatever the script left on the stack at the yield point
		// is irrelevant to us — when it resumes, we'll push fresh values via FireAwait.
		lua_settop(Impl->CoroL, 0);

		// If no awaits are pending (e.g., script called bare coroutine.yield()), the
		// coroutine will hang forever. Log a warning but otherwise leave it — the
		// outer Cancel() path will clean up if the parent tool is cancelled.
		if (Impl->PendingAwaits.IsEmpty())
		{
			UE_LOG(LogNeoLua, Warning,
				TEXT("Lua coroutine yielded with no pending await. Script will hang until cancelled."));
		}
		return;
	}

	checkNoEntry();
}

// ──────────────────────────────────────────────────────────────────────────────
// Finish — fire OnComplete exactly once
// ──────────────────────────────────────────────────────────────────────────────

void FNeoLuaState::Finish(FScriptResult Result)
{
	using namespace NeoLuaStatePrivate;
	check(IsInGameThread());

	if (Impl->bFinished)
	{
		return;
	}
	Impl->bFinished = true;

	// Clear the extra-space self-pointer so any stale binding lookup post-finish
	// returns null. The lua_State itself dies with sol::state.
	if (Impl->MainL) { SetExtraSpacePtr(Impl->MainL, nullptr); Impl->MainL = nullptr; }
	if (Impl->CoroL) { SetExtraSpacePtr(Impl->CoroL, nullptr); Impl->CoroL = nullptr; }

	// Finalize all graphs that were mutated during script execution.
	// Only safe if we're not in a crashed/cancelled state — finalizing a
	// half-mutated graph could compound the damage.
	if (Result.bSuccess)
	{
		// Nodes added without explicit coordinates: position them from the
		// final wiring (all connects have run) before the graphs finalize.
		NeoAutoPlace::PlaceAutoNodes(Impl->Session.AutoPlacedNodes);
		for (auto& Pair : Impl->Session.DirtyGraphs)
		{
			UEdGraph* Graph = Pair.Key.Get();
			UObject* Asset = Pair.Value.Get();
			if (Graph && Asset)
			{
				LuaGraphFinalizer::FinalizeGraph(Graph, Asset);
			}
		}
	}

	Result.Trace = MoveTemp(Impl->Session.Trace);
	Result.Images = MoveTemp(Impl->Session.Images);

	FCompletionCallback Cb = MoveTemp(Impl->OnComplete);
	if (Cb)
	{
		Cb(MoveTemp(Result));
	}
}

// ──────────────────────────────────────────────────────────────────────────────
// Await registration / firing (Cancel() drops every pending token in bulk)
// ──────────────────────────────────────────────────────────────────────────────

FGuid FNeoLuaState::RegisterAwait()
{
	check(IsInGameThread());
	const FGuid Token = FGuid::NewGuid();
	Impl->PendingAwaits.Add(Token);
	return Token;
}

void FNeoLuaState::FireAwait(const FGuid& Token, TFunction<int(lua_State*)>&& PushFn)
{
	// CRITICAL: always defer the resume via the core ticker, even when the caller is
	// already on the game thread. Reason: a provider's continuation can fire
	// SYNCHRONOUSLY inside the binding's KickOff (e.g., default GetBalance/CancelJob
	// impls that immediately invoke their callback, or our own auth pre-flight that
	// fails fast). If we resumed inline, the chain would be:
	//
	//   AwaitAsync → KickOff → Continuation → FireAwait → ResumeSegment → lua_resume
	//
	// ...all before AwaitAsync's own lua_yield() has executed. lua_resume on a
	// non-suspended coroutine would crash or fail. Deferring forces the resume to
	// a fresh game-thread tick, after lua_yield has long-jumped out and the
	// coroutine is properly in the suspended state. A task-graph callback is not
	// sufficient: engine builds waiting for game-thread tasks deadlock inside it.
	TWeakPtr<FNeoLuaState> Weak = AsWeak();
	FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackLua.Resume"), 0.0f,
		[Weak, Token, PushFn = MoveTemp(PushFn)](float) mutable
	{
		if (!IsInGameThread()) return true;
		TSharedPtr<FNeoLuaState> Pinned = Weak.Pin();
		if (!Pinned) return false;

		if (Pinned->Impl->bFinished || Pinned->Impl->bCancelled)
		{
			return false;
		}

		if (!Pinned->Impl->PendingAwaits.Contains(Token))
		{
			// Already cancelled or fired — silently drop.
			return false;
		}
		// A nested editor pump must not resume before the binding has yielded,
		// nor consume the token while named-thread tasks are being processed.
		if (Pinned->Impl->bSegmentRunning ||
			FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread)) return true;
		Pinned->Impl->PendingAwaits.Remove(Token);

		// Push the values onto the coroutine's stack, then resume.
		const int NArgs = PushFn(Pinned->Impl->CoroL);
		Pinned->ResumeSegment(NArgs);
		return false;
	});
}

// ──────────────────────────────────────────────────────────────────────────────
// Synchronous convenience for trusted internal scripts (no async bindings expected)
// ──────────────────────────────────────────────────────────────────────────────

void FNeoLuaState::ArmCountHook(const int32 Count)
{
	Impl->CountHookArmedCount = FMath::Max(1, Count);
	lua_sethook(Impl->CoroL, &FNeoLuaState::CountHook, LUA_MASKCOUNT, Impl->CountHookArmedCount);
}

void FNeoLuaState::CountHook(lua_State* L, lua_Debug*)
{
	FNeoLuaState* Self = NeoLuaStatePrivate::GetExtraSpacePtr(L);
	if (!Self || !Self->Impl.IsValid())
	{
		return;
	}
	// Charge what actually ran. Re-arming at a deferral drops at most one cadence
	// of instructions from the account, so the limit is exact to within that.
	Self->Impl->InstructionBudget -= Self->Impl->CountHookArmedCount;
	if (Self->Impl->InstructionBudget <= 0)
	{
		// Keep firing on every instruction: a callback that a binding protects
		// must not be able to swallow the error and resume the loop.
		Self->ArmCountHook(1);
		luaL_error(L, "Script exceeded instruction limit (possible infinite loop)");
		return;
	}
	const bool bSplitStillPending =
		Self->Impl->ActiveDeferredSplitHook && Self->Impl->ActiveDeferredSplitHook();
	// The split may have declared the scope lost and installed its error hook.
	if (lua_gethook(L) == &FNeoLuaState::CountHook)
	{
		// A poll that found the verb's scope still open (the hook fired inside a
		// callback the verb invoked) must look again on the very next instruction.
		// Going back to the normal cadence here would let up to a cadence of Lua
		// run after the verb returns before the split: those writes would land in
		// the already-saved record and be committed instead of rolled back. The
		// budget is charged per instruction meanwhile, so the limit stays exact.
		Self->ArmCountHook(bSplitStillPending ? 1 : NeoLuaStatePrivate::CountHookCadence);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void FNeoLuaState::SetUserInteractionProbeForTests(TFunction<bool()> Probe)
{
	NeoLuaStatePrivate::UserInteractionProbeForTests = MoveTemp(Probe);
}
#endif

int32 FNeoLuaState::FinalizeStrandedEditorTransaction(FString& OutDescription)
{
	using namespace NeoLuaStatePrivate;
	check(IsInGameThread());
	OutDescription = DescribeEditorTransactionState();
	if (!GEditor || !GEditor->IsTransactionActive())
	{
		return 0;
	}
	if (IsUserInteractionInProgress())
	{
		OutDescription += TEXT("; not finalized because an editor interaction is in progress");
		return 0;
	}
	return FinalizeActiveEditorTransaction();
}

FScriptResult FNeoLuaState::ExecuteSyncBlocking(const FString& Script)
{
	check(IsInGameThread());

	const TSharedRef<FNeoLuaState> Runner = MakeShared<FNeoLuaState>();
	// Trusted synchronous consumers cannot yield to a ticker. Bindings that may
	// wait on the engine must enforce their own execution-context preflight.
	Runner->Impl->bSynchronousExecution = true;

	FScriptResult Captured;
	bool bDone = false;

	Runner->Execute(Script, [&Captured, &bDone](FScriptResult R)
	{
		Captured = MoveTemp(R);
		bDone = true;
	});

	if (!bDone)
	{
		// Script yielded but the caller doesn't support async — cancel and return
		// an error. Internal scripts run by ExecuteSyncBlocking aren't supposed
		// to call any async bindings (generate_image, etc.); if one slipped in,
		// the caller needs to migrate to the async Execute API.
		UE_LOG(LogNeoLua, Error,
			TEXT("ExecuteSyncBlocking: script yielded; cancelling. Sync helper does not support async bindings."));
		Runner->Cancel();
		// Cancel runs Finish synchronously, which fires OnComplete and sets bDone=true.
		check(bDone);
	}

	return Captured;
}
