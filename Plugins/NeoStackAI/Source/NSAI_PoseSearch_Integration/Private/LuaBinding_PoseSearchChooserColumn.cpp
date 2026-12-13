// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Chooser "Pose Match" column (FPoseSearchColumn) support. The column itself is
// added and bound through the generic Chooser binding (add_column("PoseSearch"),
// bind_column_input, configure_column, set_row_result auto-population). This
// file adds what needs PoseSearch types: the row/column databases, the output
// parameters and the interrupt-mode input, and a full column readback.
//
// Engine differences (source-verified):
//   UE 5.8: one chooser-owned UPoseSearchDatabase per row (FPoseSearchColumnRow,
//           SwitchDatabase, GetDatabase, GetNumRows).
//   UE 5.7: one private InternalDatabase per column; schema via SetDatabaseSchema,
//           row assets via GetDatabaseAsset.
//   UE 5.6: row data only (no database API) - only the generic column path applies.

#ifndef WITH_NSAI_POSESEARCH_INTEGRATION
#define WITH_NSAI_POSESEARCH_INTEGRATION 0
#endif
#ifndef WITH_NSAI_POSESEARCH_CHOOSER
#define WITH_NSAI_POSESEARCH_CHOOSER 0
#endif

#include "PoseSearchChooserColumnBinding.h"
#include "Runtime/Launch/Resources/Version.h"

// Docs are visible on every engine/plugin combination so help("pose_search_column_info")
// works even where the verbs answer with a structured "unsupported" error.
static TArray<FLuaFunctionDoc> PoseSearchChooserColumnDocs = {
	{
		TEXT("pose_search_column_supported()"),
		TEXT("Capability probe for Chooser Pose Match column authoring: {supported, engine_version, min_version='5.7', reason?}. On UE 5.6 (rows-only FPoseSearchColumn, PoseSearchChooserColumn.h:48-100) or without the Chooser plugin, supported=false and the pose_search_column_* verbs return {ok=false, error='unsupported: ...'} instead of being absent."),
		TEXT("local cap = pose_search_column_supported(); if not cap.supported then print(cap.reason) end")
	},
	{
		TEXT("pose_search_column_info(chooser_path, column)"),
		TEXT("Read a Chooser Pose Match column (FPoseSearchColumn; UE 5.7+ with PoseSearch): settings, input binding, output bindings (start_time, mirror, force_blend_to, cost, interrupt_mode), per-row database + animation asset, and the chooser-owned databases (per_row_databases is true on UE 5.8). Add the column with ct:add_column('PoseSearch', { binding = { context = i, root = true } }) on a PoseHistoryReference struct context. UE 5.6: returns {ok=false, error='unsupported: ...', min_version='5.7'}."),
		TEXT("local info = pose_search_column_info('/Game/Anim/CH_Locomotion', 2); print(info.rows[1].database, info.rows[1].anim_asset)")
	},
	{
		TEXT("pose_search_column_set_database(chooser_path, row, column, opts)"),
		TEXT("UE 5.8: assign the row's motion-matching database exactly like the column editor: opts.schema=<PoseSearchSchema path> creates a chooser-owned database (opts.name optional; brute-force search), opts.database=<nested name> reuses one, opts.database=false clears. UE 5.7: the column owns one internal database; opts.schema assigns its schema. The row's result animation (set_row_result) is mapped automatically. UE 5.6: returns {ok=false, error='unsupported: ...', min_version='5.7'}."),
		TEXT("pose_search_column_set_database(path, 1, 2, { schema = '/Game/Anim/PSS_Locomotion', name = 'LocomotionDb' })")
	},
	{
		TEXT("pose_search_column_bind_output(chooser_path, column, which, binding)"),
		TEXT("Bind one of the column's parameters to a context property: start_time / cost (float outputs), mirror / force_blend_to (bool outputs), interrupt_mode (enum input). Output bindings need a Write or ReadWrite context; type mismatches are refused. UE 5.6: returns {ok=false, error='unsupported: ...', min_version='5.7'}."),
		TEXT("pose_search_column_bind_output(path, 2, 'start_time', { context = 2, property = 'StartTime' })")
	}
};

#if WITH_NSAI_POSESEARCH_INTEGRATION && WITH_NSAI_POSESEARCH_CHOOSER

#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
#define NSAI_PSC_ROW_DATABASES 1
#else
#define NSAI_PSC_ROW_DATABASES 0
#endif

#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"
#include "NSAIChooserBindingApi.h"

#include "BoolColumn.h"
#include "Chooser.h"
#include "ChooserPropertyAccess.h"
#include "EnumColumn.h"
#include "FloatRangeColumn.h"
#include "IChooserColumn.h"
#include "IObjectChooser.h"
#include "PoseSearch/Chooser/PoseSearchChooserColumn.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	struct FResolvedPoseSearchColumn
	{
		UChooserTable* CT = nullptr;
		FPoseSearchColumn* Column = nullptr;
		int32 ColIdx = INDEX_NONE;
	};

	bool ResolvePoseSearchColumn(FLuaSessionData& Session, const TCHAR* Op, const std::string& Path, int ColumnIndex, FResolvedPoseSearchColumn& Out)
	{
		const FString FPath = NeoLuaStr::ToFString(Path);
		UChooserTable* CT = NeoLuaAsset::Resolve<UChooserTable>(FPath);
		if (!CT)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> chooser table not found: %s"), Op, *FPath));
			return false;
		}
		const int32 ColIdx = ColumnIndex - 1;
		if (!CT->ColumnsStructs.IsValidIndex(ColIdx) || !CT->ColumnsStructs[ColIdx].IsValid())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> column %d out of range or empty; valid columns are 1..%d (run list(\"columns\"))"), Op, ColumnIndex, CT->ColumnsStructs.Num()));
			return false;
		}
		FPoseSearchColumn* Column = CT->ColumnsStructs[ColIdx].GetMutablePtr<FPoseSearchColumn>();
		if (!Column)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> column %d is %s, not a PoseSearch column; use ct:add_column(\"PoseSearch\") first"),
				Op, ColumnIndex, *GetNameSafe(CT->ColumnsStructs[ColIdx].GetScriptStruct())));
			return false;
		}
		Out.CT = CT;
		Out.Column = Column;
		Out.ColIdx = ColIdx;
		return true;
	}

	int32 ColumnRowCount(const UChooserTable* CT, const FPoseSearchColumn& Column)
	{
#if NSAI_PSC_ROW_DATABASES
		return Column.GetNumRows();
#else
		return CT ? CT->ResultsStructs.Num() : 0;
#endif
	}

	UObject* GetRowResultObject(const UChooserTable* CT, int32 RowIdx)
	{
#if WITH_EDITOR
		if (CT && CT->ResultsStructs.IsValidIndex(RowIdx))
		{
			if (const FObjectChooserBase* Result = CT->ResultsStructs[RowIdx].GetPtr<FObjectChooserBase>())
			{
				return Result->GetReferencedObject();
			}
		}
#endif
		return nullptr;
	}

	sol::table DescribeDatabase(sol::state_view& Lua, const UPoseSearchDatabase* Database)
	{
		sol::table T = Lua.create_table();
		if (!Database)
		{
			T["valid"] = false;
			return T;
		}
		T["valid"] = true;
		T["name"] = TCHAR_TO_UTF8(*Database->GetName());
		T["path"] = TCHAR_TO_UTF8(*Database->GetPathName());
		T["schema"] = Database->Schema ? TCHAR_TO_UTF8(*Database->Schema->GetPathName()) : "";
		T["num_animation_assets"] = Database->GetNumAnimationAssets();
		T["pose_search_mode"] = TCHAR_TO_UTF8(*StaticEnum<EPoseSearchMode>()->GetNameStringByValue(static_cast<int64>(Database->PoseSearchMode)));
		T["nested_in_chooser"] = Cast<UChooserTable>(Database->GetOuter()) != nullptr;
		return T;
	}

#if NSAI_PSC_ROW_DATABASES
	/** RowValues is private on FPoseSearchColumn; read it through reflection (same data the details panel shows). */
	const FPoseSearchColumnRow* GetPoseSearchRow(const FPoseSearchColumn& Column, int32 RowIdx)
	{
		const FArrayProperty* RowValuesProp = FindFProperty<FArrayProperty>(FPoseSearchColumn::StaticStruct(), TEXT("RowValues"));
		if (!RowValuesProp)
		{
			return nullptr;
		}
		FScriptArrayHelper Helper(RowValuesProp, RowValuesProp->ContainerPtrToValuePtr<void>(const_cast<FPoseSearchColumn*>(&Column)));
		if (!Helper.IsValidIndex(RowIdx))
		{
			return nullptr;
		}
		return reinterpret_cast<const FPoseSearchColumnRow*>(Helper.GetRawPtr(RowIdx));
	}

	const UPoseSearchDatabase* RowDatabase(const FPoseSearchColumn& Column, int32 RowIdx)
	{
		return Column.GetDatabase(RowIdx);
	}

	const UObject* RowAnimAsset(const FPoseSearchColumn& Column, int32 RowIdx)
	{
		const FPoseSearchColumnRow* Row = GetPoseSearchRow(Column, RowIdx);
		return Row ? Row->Data.AnimAsset.Get() : nullptr;
	}
#else
	/** UE 5.7: one private InternalDatabase per column, read through reflection. */
	const UPoseSearchDatabase* ColumnInternalDatabase(const FPoseSearchColumn& Column)
	{
		const FObjectProperty* Prop = FindFProperty<FObjectProperty>(FPoseSearchColumn::StaticStruct(), TEXT("InternalDatabase"));
		return Prop ? Cast<UPoseSearchDatabase>(Prop->GetObjectPropertyValue_InContainer(&Column)) : nullptr;
	}

	const UPoseSearchDatabase* RowDatabase(const FPoseSearchColumn& Column, int32 /*RowIdx*/)
	{
		return ColumnInternalDatabase(Column);
	}

	const UObject* RowAnimAsset(const FPoseSearchColumn& Column, int32 RowIdx)
	{
		return Column.GetDatabaseAsset(RowIdx);
	}
#endif

	sol::table DescribeRow(sol::state_view& Lua, const UChooserTable* CT, const FPoseSearchColumn& Column, int32 RowIdx)
	{
		sol::table R = Lua.create_table();
		R["row"] = RowIdx + 1;
		if (const UPoseSearchDatabase* Database = RowDatabase(Column, RowIdx))
		{
			R["database"] = TCHAR_TO_UTF8(*Database->GetName());
			R["database_info"] = DescribeDatabase(Lua, Database);
		}
		if (const UObject* AnimAsset = RowAnimAsset(Column, RowIdx))
		{
			R["anim_asset"] = TCHAR_TO_UTF8(*AnimAsset->GetPathName());
		}
		if (UObject* ResultObject = GetRowResultObject(CT, RowIdx))
		{
			R["result_object"] = TCHAR_TO_UTF8(*ResultObject->GetPathName());
		}
		return R;
	}

	struct FPoseSearchParameterSlot
	{
		const TCHAR* Key;
		FInstancedStruct FPoseSearchColumn::* Member;
		const UScriptStruct* ParameterType;
		bool bIsOutput;
	};

	TArray<FPoseSearchParameterSlot> ParameterSlots()
	{
		return {
			{ TEXT("start_time"), &FPoseSearchColumn::OutputStartTime, FFloatContextProperty::StaticStruct(), true },
			{ TEXT("mirror"), &FPoseSearchColumn::OutputMirror, FBoolContextProperty::StaticStruct(), true },
			{ TEXT("force_blend_to"), &FPoseSearchColumn::OutputForceBlendTo, FBoolContextProperty::StaticStruct(), true },
			{ TEXT("cost"), &FPoseSearchColumn::OutputCost, FFloatContextProperty::StaticStruct(), true },
			{ TEXT("interrupt_mode"), &FPoseSearchColumn::InterruptMode, FEnumContextProperty::StaticStruct(), false },
		};
	}

	FString SlotKeys()
	{
		TArray<FString> Keys;
		for (const FPoseSearchParameterSlot& Slot : ParameterSlots())
		{
			Keys.Add(Slot.Key);
		}
		return FString::Join(Keys, TEXT(", "));
	}

	sol::table DescribeColumn(sol::state_view& Lua, const FResolvedPoseSearchColumn& Resolved)
	{
		const UChooserTable* CT = Resolved.CT;
		const FPoseSearchColumn& Column = *Resolved.Column;
		const int32 RowCount = ColumnRowCount(CT, Column);
		sol::table R = Lua.create_table();
		R["column"] = Resolved.ColIdx + 1;
		R["type"] = "PoseSearchColumn";
		R["row_count"] = RowCount;
		R["per_row_databases"] = NSAI_PSC_ROW_DATABASES != 0;
#if NSAI_PSC_ROW_DATABASES
		R["pose_reselect_history"] = Column.PoseReselectHistory;
		R["max_number_of_results"] = Column.MaxNumberOfResults;
#endif

		sol::table Input = Lua.create_table();
		NSAIChooserBindingApi::DescribeParameterBinding(Input, Column.InputValue);
		R["input"] = Input;

		sol::table Outputs = Lua.create_table();
		for (const FPoseSearchParameterSlot& Slot : ParameterSlots())
		{
			sol::table Entry = Lua.create_table();
			NSAIChooserBindingApi::DescribeParameterBinding(Entry, Column.*Slot.Member);
			Entry["is_output"] = Slot.bIsOutput;
			Outputs[TCHAR_TO_UTF8(Slot.Key)] = Entry;
		}
		R["outputs"] = Outputs;

		sol::table Rows = Lua.create_table();
		for (int32 RowIdx = 0; RowIdx < RowCount; ++RowIdx)
		{
			Rows[RowIdx + 1] = DescribeRow(Lua, CT, Column, RowIdx);
		}
		R["rows"] = Rows;

		sol::table Nested = Lua.create_table();
		int32 NestedIndex = 1;
#if NSAI_PSC_ROW_DATABASES
		if (const UChooserTable* Root = CT->GetRootChooser())
		{
			for (const TObjectPtr<UObject>& Object : Root->NestedObjects)
			{
				if (const UPoseSearchDatabase* Database = Cast<UPoseSearchDatabase>(Object.Get()))
				{
					Nested[NestedIndex++] = DescribeDatabase(Lua, Database);
				}
			}
		}
#else
		if (const UPoseSearchDatabase* Database = ColumnInternalDatabase(Column))
		{
			Nested[NestedIndex++] = DescribeDatabase(Lua, Database);
		}
#endif
		R["nested_databases"] = Nested;
		return R;
	}

#if NSAI_PSC_ROW_DATABASES
	UPoseSearchDatabase* FindNestedDatabase(UChooserTable* Root, const FString& NameOrPath)
	{
		if (!Root)
		{
			return nullptr;
		}
		for (const TObjectPtr<UObject>& Object : Root->NestedObjects)
		{
			UPoseSearchDatabase* Database = Cast<UPoseSearchDatabase>(Object.Get());
			if (Database && (Database->GetName().Equals(NameOrPath, ESearchCase::IgnoreCase) || Database->GetPathName().Equals(NameOrPath, ESearchCase::IgnoreCase)))
			{
				return Database;
			}
		}
		return nullptr;
	}
#endif

	void BindPoseSearchChooserColumn(sol::state& Lua, FLuaSessionData& Session)
	{
		// ---- pose_search_column_info(chooser_path, column) ----
		Lua.set_function("pose_search_column_info", [&Session](const std::string& Path, int ColumnIndex, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			FResolvedPoseSearchColumn Resolved;
			if (!ResolvePoseSearchColumn(Session, TEXT("pose_search_column_info"), Path, ColumnIndex, Resolved))
			{
				return sol::lua_nil;
			}
			Session.Log(FString::Printf(TEXT("[OK] pose_search_column_info(%d) -> %d rows"), ColumnIndex, ColumnRowCount(Resolved.CT, *Resolved.Column)));
			return DescribeColumn(LuaView, Resolved);
		});

		// ---- pose_search_column_set_database(chooser_path, row, column, opts) ----
		Lua.set_function("pose_search_column_set_database", [&Session](const std::string& Path, int RowIndex, int ColumnIndex, sol::table Opts, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const TCHAR* Op = TEXT("pose_search_column_set_database");
			FResolvedPoseSearchColumn Resolved;
			if (!ResolvePoseSearchColumn(Session, Op, Path, ColumnIndex, Resolved))
			{
				return sol::lua_nil;
			}
			UChooserTable* CT = Resolved.CT;
			FPoseSearchColumn* Column = Resolved.Column;
			const int32 RowCount = ColumnRowCount(CT, *Column);
			const int32 RowIdx = RowIndex - 1;
			if (RowIdx < 0 || RowIdx >= RowCount)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> row %d out of range; the column has %d rows (add_rows first)"), Op, RowIndex, RowCount));
				return sol::lua_nil;
			}
			sol::object DatabaseObj = Opts["database"];
			sol::object SchemaObj = Opts["schema"];
			FString Action;
			const UPoseSearchDatabase* Target = nullptr;

#if NSAI_PSC_ROW_DATABASES
			UChooserTable* Root = CT->GetRootChooser();
			UPoseSearchDatabase* MutableTarget = nullptr;
			if (DatabaseObj.is<bool>() && !DatabaseObj.as<bool>())
			{
				Action = TEXT("cleared");
			}
			else if (DatabaseObj.is<std::string>())
			{
				const FString Wanted = NeoLuaStr::ToFString(DatabaseObj.as<std::string>());
				MutableTarget = FindNestedDatabase(Root, Wanted);
				if (!MutableTarget)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> no chooser-owned database named '%s'; see pose_search_column_info().nested_databases or pass schema=<path> to create one"), Op, *Wanted));
					return sol::lua_nil;
				}
				Action = TEXT("reused");
			}
			else if (SchemaObj.is<std::string>())
			{
				const FString SchemaPath = NeoLuaStr::ToFString(SchemaObj.as<std::string>());
				UPoseSearchSchema* Schema = NeoLuaAsset::Resolve<UPoseSearchSchema>(SchemaPath);
				if (!Schema)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> PoseSearchSchema not found: %s"), Op, *SchemaPath));
					return sol::lua_nil;
				}
				const std::string NameStr = Opts.get_or<std::string>("name", "PoseSearchDatabase");
				FName Name(*NeoLuaStr::ToFString(NameStr));
				if (Name.IsNone() || FindObject<UObject>(Root, *Name.ToString()))
				{
					Name = MakeUniqueObjectName(Root, UPoseSearchDatabase::StaticClass(), Name.IsNone() ? FName(TEXT("PoseSearchDatabase")) : Name);
				}
				// Same construction as the PoseSearch column editor's "New" action: owned by the root
				// chooser, transactional, brute-force search (KD-tree frequently fails in chooser columns).
				Root->Modify();
				MutableTarget = NewObject<UPoseSearchDatabase>(Root, UPoseSearchDatabase::StaticClass(), Name, RF_Transactional);
				MutableTarget->Schema = Schema;
				MutableTarget->PoseSearchMode = EPoseSearchMode::BruteForce;
				Root->AddNestedObject(MutableTarget);
				Action = TEXT("created");
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> pass schema=<PoseSearchSchema path> (creates a chooser-owned database), database=<nested database name> (reuse), or database=false (clear)"), Op));
				return sol::lua_nil;
			}
			CT->Modify();
			Column->SwitchDatabase(MutableTarget, RowIdx);
			Root->PostEditChange();
			Target = MutableTarget;
#else
			// UE 5.7: the column owns a single internal database; only its schema is assignable.
			if (DatabaseObj.is<bool>() && !DatabaseObj.as<bool>())
			{
				CT->Modify();
				Column->SetDatabaseSchema(nullptr);
				Action = TEXT("cleared");
			}
			else if (SchemaObj.is<std::string>())
			{
				const FString SchemaPath = NeoLuaStr::ToFString(SchemaObj.as<std::string>());
				const UPoseSearchSchema* Schema = NeoLuaAsset::Resolve<UPoseSearchSchema>(SchemaPath);
				if (!Schema)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> PoseSearchSchema not found: %s"), Op, *SchemaPath));
					return sol::lua_nil;
				}
				CT->Modify();
				Column->SetDatabaseSchema(Schema);
				Action = TEXT("schema_assigned");
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> UE 5.7 columns own one internal database: pass schema=<PoseSearchSchema path> or database=false (per-row databases need UE 5.8)"), Op));
				return sol::lua_nil;
			}
			CT->PostEditChange();
			Target = ColumnInternalDatabase(*Column);
#endif
			CT->MarkPackageDirty();

			sol::table Result = LuaView.create_table();
			Result["row"] = RowIndex;
			Result["column"] = ColumnIndex;
			Result["action"] = TCHAR_TO_UTF8(*Action);
			Result["database"] = DescribeDatabase(LuaView, Target);
			Result["row_info"] = DescribeRow(LuaView, CT, *Column, RowIdx);
			Session.Log(FString::Printf(TEXT("[OK] %s(row=%d, column=%d) -> %s %s"), Op, RowIndex, ColumnIndex, *Action, Target ? *Target->GetName() : TEXT("(none)")));
			return Result;
		});

		// ---- pose_search_column_bind_output(chooser_path, column, which, binding) ----
		Lua.set_function("pose_search_column_bind_output", [&Session](const std::string& Path, int ColumnIndex, const std::string& Which, sol::table Binding, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const TCHAR* Op = TEXT("pose_search_column_bind_output");
			FResolvedPoseSearchColumn Resolved;
			if (!ResolvePoseSearchColumn(Session, Op, Path, ColumnIndex, Resolved))
			{
				return sol::lua_nil;
			}
			const FString WhichStr = NeoLuaStr::ToFString(Which);
			TArray<FPoseSearchParameterSlot> Slots = ParameterSlots();
			const FPoseSearchParameterSlot* Slot = nullptr;
			for (const FPoseSearchParameterSlot& Candidate : Slots)
			{
				if (WhichStr.Equals(Candidate.Key, ESearchCase::IgnoreCase))
				{
					Slot = &Candidate;
					break;
				}
			}
			if (!Slot)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> unknown parameter '%s'. Valid: %s"), Op, *WhichStr, *SlotKeys()));
				return sol::lua_nil;
			}
			FNSAIChooserBindingRequest Spec;
			FString Error;
			if (!NSAIChooserBindingApi::ParseSpec(Binding, Spec, Error))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s(%s) -> %s"), Op, *WhichStr, *Error));
				return sol::lua_nil;
			}
			UChooserTable* CT = Resolved.CT;
			FPoseSearchColumn* Column = Resolved.Column;
			CT->Modify();
			if (!NSAIChooserBindingApi::ApplyParameterBinding(Column->*Slot->Member, Slot->ParameterType, CT, Spec, Slot->bIsOutput, Error))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s(%s) -> %s"), Op, *WhichStr, *Error));
				return sol::lua_nil;
			}
			Column->Compile(CT, true);
			CT->MarkPackageDirty();

			sol::table Result = LuaView.create_table();
			NSAIChooserBindingApi::DescribeParameterBinding(Result, Column->*Slot->Member);
			Result["parameter"] = TCHAR_TO_UTF8(Slot->Key);
			Result["is_output"] = Slot->bIsOutput;
			Session.Log(FString::Printf(TEXT("[OK] %s(%s) -> context %d%s"), Op, *WhichStr, Spec.ContextIndex + 1, Spec.bRoot ? TEXT(" (root)") : TEXT("")));
			return Result;
		});
	}
}

namespace
{
	// Capability probe shared by both branches. bSupported is a compile-time
	// fact of this module build (engine version + Chooser plugin availability).
	void BindPoseSearchColumnSupportedProbe(sol::state& Lua, const bool bSupported, const TCHAR* Reason)
	{
		const FString EngineVersion = FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION);
		const FString ReasonString = Reason ? FString(Reason) : FString();
		Lua.set_function("pose_search_column_supported",
			[bSupported, EngineVersion, ReasonString](sol::this_state S) -> sol::table
		{
			sol::state_view LuaView(S);
			sol::table Result = LuaView.create_table();
			Result["ok"] = true;
			Result["supported"] = bSupported;
			Result["engine_version"] = TCHAR_TO_UTF8(*EngineVersion);
			Result["min_version"] = "5.7";
			if (!bSupported)
			{
				Result["reason"] = TCHAR_TO_UTF8(*ReasonString);
			}
			return Result;
		});
	}
}

namespace NSAIPoseSearchExtension
{
	void BindPoseSearchChooserColumnLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindPoseSearchChooserColumn(Lua, Session);
		BindPoseSearchColumnSupportedProbe(Lua, true, nullptr);
	}

	const TArray<FLuaFunctionDoc>& GetPoseSearchChooserColumnDocs()
	{
		return PoseSearchChooserColumnDocs;
	}
}

#elif WITH_NSAI_POSESEARCH_INTEGRATION // && !WITH_NSAI_POSESEARCH_CHOOSER

// PoseSearch is available but the Chooser Pose Match column API is not
// (UE 5.6 exposes FPoseSearchColumn::RowValues only - no InternalDatabase and
// no per-row Database, PoseSearchChooserColumn.h:48-100 - or the Chooser
// plugin is absent). Bind stubs that answer with a structured "unsupported"
// error instead of leaving the globals undefined.

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	const TCHAR* PoseSearchColumnUnsupportedReason()
	{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 7
		return TEXT("unsupported: Chooser Pose Match column authoring needs UE 5.7+ (UE 5.6 FPoseSearchColumn exposes rows only, no database API)");
#else
		return TEXT("unsupported: Chooser Pose Match column authoring needs the Chooser plugin (WITH_NSAI_POSESEARCH_CHOOSER=0 in this build)");
#endif
	}

	sol::table MakePoseSearchColumnUnsupported(sol::state_view Lua, FLuaSessionData& Session, const TCHAR* Verb)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = false;
		Result["supported"] = false;
		Result["min_version"] = "5.7";
		Result["error"] = TCHAR_TO_UTF8(PoseSearchColumnUnsupportedReason());
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, PoseSearchColumnUnsupportedReason()));
		return Result;
	}

	void BindPoseSearchChooserColumnStubs(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("pose_search_column_info",
			[&Session](sol::variadic_args, sol::this_state S) -> sol::table
		{
			return MakePoseSearchColumnUnsupported(sol::state_view(S), Session, TEXT("pose_search_column_info"));
		});
		Lua.set_function("pose_search_column_set_database",
			[&Session](sol::variadic_args, sol::this_state S) -> sol::table
		{
			return MakePoseSearchColumnUnsupported(sol::state_view(S), Session, TEXT("pose_search_column_set_database"));
		});
		Lua.set_function("pose_search_column_bind_output",
			[&Session](sol::variadic_args, sol::this_state S) -> sol::table
		{
			return MakePoseSearchColumnUnsupported(sol::state_view(S), Session, TEXT("pose_search_column_bind_output"));
		});
		const FString EngineVersion = FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION);
		const FString ReasonString = PoseSearchColumnUnsupportedReason();
		Lua.set_function("pose_search_column_supported",
			[EngineVersion, ReasonString](sol::this_state S) -> sol::table
		{
			sol::state_view LuaView(S);
			sol::table Result = LuaView.create_table();
			Result["ok"] = true;
			Result["supported"] = false;
			Result["engine_version"] = TCHAR_TO_UTF8(*EngineVersion);
			Result["min_version"] = "5.7";
			Result["reason"] = TCHAR_TO_UTF8(*ReasonString);
			return Result;
		});
	}
}

namespace NSAIPoseSearchExtension
{
	void BindPoseSearchChooserColumnLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindPoseSearchChooserColumnStubs(Lua, Session);
	}

	const TArray<FLuaFunctionDoc>& GetPoseSearchChooserColumnDocs()
	{
		return PoseSearchChooserColumnDocs;
	}
}

#else // !WITH_NSAI_POSESEARCH_INTEGRATION (module is an empty stub; nothing binds)

namespace NSAIPoseSearchExtension
{
	void BindPoseSearchChooserColumnLua(sol::state& /*Lua*/, FLuaSessionData& /*Session*/)
	{
	}

	const TArray<FLuaFunctionDoc>& GetPoseSearchChooserColumnDocs()
	{
		return PoseSearchChooserColumnDocs;
	}
}

#endif
