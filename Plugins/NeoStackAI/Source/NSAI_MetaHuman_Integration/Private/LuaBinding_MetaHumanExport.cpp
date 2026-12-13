#ifndef WITH_NSAI_METAHUMAN_INTEGRATION
#define WITH_NSAI_METAHUMAN_INTEGRATION 0
#endif
#if WITH_NSAI_METAHUMAN_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// MetaHuman Creator export verbs over
// UMetaHumanCharacterExportBlueprintLibrary (UE 5.8 only):
//   MetaHuman/MetaHumanCharacter/Source/MetaHumanCharacterEditor/Public/MetaHumanCharacterExportBlueprintLibrary.h:196-240
//   Private/MetaHumanCharacterExportBlueprintLibrary.cpp:39-84 (DCC), :181-330 (DNA),
//   :428-555 (geometry), :785-895 (materials), :898-1024 (posed DNA)
// All five library functions return void and report failures through
// FMessageLog(UE::MetaHuman::MessageLogName) (MetaHumanSDKEditor.h:10, value "MetaHuman"
// in MetaHumanSDKEditor.cpp:22), so this binding re-validates the same
// preconditions up front and captures the message-log delta around each call.
//
// Relationship to existing verbs (not duplicated here):
//   metahuman_build            - Creator assembly/build pipeline (DCC/UEFN/Cinematic/Optimized)
//   metahuman_import_face_dna  - DNA import direction (export_dna is the inverse)
//   metahuman_create_combined_mesh - subsystem combined mesh; export_geometry{full_body=true}
//                                    is the 5.8 library path producing _Head/_Body/_FullBody

#include "MetaHumanExtensionBinding.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"
#include "Lua/LuaSubsystem.h"
#include "Misc/EngineVersionComparison.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

#ifndef NSAI_HAS_METAHUMAN_EXPORT_LIBRARY
#define NSAI_HAS_METAHUMAN_EXPORT_LIBRARY 0
#endif

#if NSAI_HAS_METAHUMAN_EXPORT_LIBRARY && !defined(NSAI_METAHUMAN_DISABLED) && (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8))
#define NSAI_METAHUMAN_EXPORT_VERBS 1
#else
#define NSAI_METAHUMAN_EXPORT_VERBS 0
#endif

#if !defined(NSAI_METAHUMAN_DISABLED) && (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7))
#define NSAI_METAHUMAN_EXPORT_READINESS 1
#else
#define NSAI_METAHUMAN_EXPORT_READINESS 0
#endif

// ============================================================================
// DOCS (always visible so help("metahuman_export_dcc") works)
// ============================================================================

static TArray<FLuaFunctionDoc> MetaHumanExportDocs = {
	{ TEXT("metahuman_export_readiness(asset)"), TEXT("Aggregate the export preconditions of a MetaHumanCharacter: rigging_state, has_face_dna, has_body_dna, has_high_res_textures, is_editing, dcc_ready, dna_head_ready, geometry_ready, materials_ready, export_library_available (UE 5.8). Read-only."), TEXT("table or nil") },
	{ TEXT("metahuman_export_dcc(asset, params)"), TEXT("UE 5.8 only. Export a DCC package (UMetaHumanCharacterExportBlueprintLibrary::ExportDCC). params: external_path (required folder on disk), bake_makeup (default false), compress_zip (default false), archive_name (default: character name). Requires rigging_state 'Rigged' (metahuman_auto_rig) and high-resolution textures (metahuman_request_textures); refused before the engine call otherwise. Engine-side errors are captured from the MetaHuman message log."), TEXT("{ok=true, path, archive_name} or {ok=false, error, code}") },
	{ TEXT("metahuman_export_dna(asset, params)"), TEXT("UE 5.8 only. Export head/body DNA (ExportDNA). params: project_path (/Game/... for UDNA assets) and/or external_path (folder for .dna files; at least one), head (default true, needs face DNA), body (default true), overwrite (default true). Reports probed assets <Name>_Head/<Name>_Body and files <Name>_Head.dna/<Name>_Body.dna."), TEXT("{ok=true, assets={...}, files={...}} or {ok=false, error, code}") },
	{ TEXT("metahuman_export_geometry(asset, params?)"), TEXT("UE 5.8 only. Export skeletal meshes (ExportGeometry). params: project_path (default /Game/MetaHumans), head (default true), body (default true), full_body (default false), overwrite (default true). Opens an editing session on the character first (library requires editor data); close it with metahuman_close_editing. See metahuman_create_combined_mesh for the subsystem combined-mesh path."), TEXT("{ok=true, assets={...}} or {ok=false, error, code}") },
	{ TEXT("metahuman_export_materials(asset, params?)"), TEXT("UE 5.8 only. Export MIC assets (ExportMaterials). params: project_path (default /Game/MetaHumans), apply_as_overrides (default true; mutates the character inside one transaction). Requires high-resolution textures."), TEXT("{ok=true, folder} or {ok=false, error, code}") },
	{ TEXT("metahuman_export_posed_dna(asset, params)"), TEXT("UE 5.8 only. Export the combined posed DNA stored by a prior conform (ExportPosedDNA). params: project_path and/or external_path (at least one), target_mesh_key={body_mesh=, head_mesh=, combined_mesh=} (soft object paths used at conform time), asset_name (default <Name>_Posed), overwrite (default true). Refused with a hint to run metahuman_conform_body / ConformToTargetMeshes when no posed state exists for the key."), TEXT("{ok=true, asset, file} or {ok=false, error, code}") },
};

// ============================================================================
// Shared helpers (Creator present, UE 5.7+)
// ============================================================================

#if NSAI_METAHUMAN_EXPORT_READINESS

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"

namespace
{
	UMetaHumanCharacter* ResolveExportCharacter(const sol::object& AssetObj, FLuaSessionData& Session, const TCHAR* Verb)
	{
		UMetaHumanCharacter* MHC = nullptr;
		if (AssetObj.is<std::string>())
		{
			MHC = NeoLuaAsset::ResolveWithRegistry<UMetaHumanCharacter>(NeoLuaStr::ToFString(AssetObj.as<std::string>()));
		}
		else if (AssetObj.is<sol::table>())
		{
			sol::optional<std::string> PathOpt = AssetObj.as<sol::table>()["path"];
			if (PathOpt.has_value())
			{
				MHC = NeoLuaAsset::ResolveWithRegistry<UMetaHumanCharacter>(NeoLuaStr::ToFStringOpt(PathOpt));
			}
		}
		else if (AssetObj.is<UObject*>())
		{
			MHC = Cast<UMetaHumanCharacter>(AssetObj.as<UObject*>());
		}
		if (!MHC)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> could not resolve a MetaHumanCharacter asset"), Verb));
		}
		return MHC;
	}

	const TCHAR* RigStateName(EMetaHumanCharacterRigState State)
	{
		switch (State)
		{
		case EMetaHumanCharacterRigState::Unrigged: return TEXT("Unrigged");
		case EMetaHumanCharacterRigState::RigPending: return TEXT("RigPending");
		case EMetaHumanCharacterRigState::Rigged: return TEXT("Rigged");
		default: return TEXT("Unknown");
		}
	}

	sol::table ExportFail(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Error, const TCHAR* Code)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
		sol::table T = Lua.create_table();
		T["ok"] = false;
		T["error"] = TCHAR_TO_UTF8(*Error);
		T["code"] = TCHAR_TO_UTF8(Code);
		return T;
	}

	bool ReadExportBool(const sol::object& O, const FString& Key, bool& Out, FString& Err)
	{
		if (!O.is<bool>())
		{
			Err = FString::Printf(TEXT("'%s' must be a boolean"), *Key);
			return false;
		}
		Out = O.as<bool>();
		return true;
	}

	bool ReadExportString(const sol::object& O, const FString& Key, FString& Out, FString& Err)
	{
		if (!O.is<std::string>())
		{
			Err = FString::Printf(TEXT("'%s' must be a string"), *Key);
			return false;
		}
		Out = NeoLuaStr::ToFString(O.as<std::string>());
		return true;
	}

	/** Same registration rule as EnsureMHCharacterRegistered in LuaBinding_MetaHuman.cpp. */
	bool EnsureExportCharacterRegistered(UMetaHumanCharacterEditorSubsystem* Subsystem, UMetaHumanCharacter* MHC, FLuaSessionData& Session, const TCHAR* Verb)
	{
		if (!Subsystem || !MHC)
		{
			return false;
		}
		if (Subsystem->IsObjectAddedForEditing(MHC))
		{
			return true;
		}
		if (!Subsystem->TryAddObjectToEdit(MHC))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> could not register MetaHuman '%s' for editing"), Verb, *MHC->GetName()));
			return false;
		}
		Session.Log(FString::Printf(TEXT("[INFO] %s -> registered MetaHuman '%s' for editing (close with metahuman_close_editing)"), Verb, *MHC->GetName()));
		return true;
	}
}

#endif // NSAI_METAHUMAN_EXPORT_READINESS

// ============================================================================
// UE 5.8 export library binding
// ============================================================================

#if NSAI_METAHUMAN_EXPORT_VERBS

#include "Editor.h"
#include "HAL/FileManager.h"
#include "IMessageLogListing.h"
#include "Logging/TokenizedMessage.h"
#include "MessageLogModule.h"
#include "MetaHumanCharacterExportBlueprintLibrary.h"
#include "MetaHumanCharacterTargetKeyPoints.h"
#include "MetaHumanSDKEditor.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "UObject/SoftObjectPath.h"

namespace
{
	/**
	 * Captures the MetaHuman message-log delta around a library call. The listing
	 * is created on demand by FMessageLogModule::GetLogListing (MessageLogModule.h:57);
	 * GetFilteredMessages (IMessageLogListing.h:47) is the only public readback.
	 */
	struct FMetaHumanMessageLogCapture
	{
		TSharedPtr<IMessageLogListing> Listing;
		int32 Before = 0;

		FMetaHumanMessageLogCapture()
		{
			if (FModuleManager::Get().IsModuleLoaded(TEXT("MessageLog")) || FModuleManager::Get().LoadModule(TEXT("MessageLog")))
			{
				FMessageLogModule& MessageLogModule = FModuleManager::GetModuleChecked<FMessageLogModule>(TEXT("MessageLog"));
				Listing = MessageLogModule.GetLogListing(UE::MetaHuman::MessageLogName);
				Before = Listing->GetFilteredMessages().Num();
			}
		}

		/** Error/warning texts appended since construction, most severe first. */
		TArray<FString> NewMessages(bool bErrorsOnly) const
		{
			TArray<FString> Out;
			if (!Listing.IsValid())
			{
				return Out;
			}
			const TArray<TSharedRef<FTokenizedMessage>>& Messages = Listing->GetFilteredMessages();
			for (int32 Index = Before; Index < Messages.Num(); ++Index)
			{
				const TSharedRef<FTokenizedMessage>& Message = Messages[Index];
				const EMessageSeverity::Type Severity = Message->GetSeverity();
				if (Severity == EMessageSeverity::Error || (!bErrorsOnly && Severity == EMessageSeverity::Warning))
				{
					Out.Add(Message->ToText().ToString());
				}
			}
			return Out;
		}

		bool Available() const { return Listing.IsValid(); }
	};

	sol::table StringArray(sol::state_view& Lua, const TArray<FString>& Items)
	{
		sol::table T = Lua.create_table();
		int32 Index = 1;
		for (const FString& Item : Items)
		{
			T[Index++] = TCHAR_TO_UTF8(*Item);
		}
		return T;
	}

	/** Finishes a library call: engine errors become a structured failure. */
	sol::object FinishLibraryCall(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb,
		const FMetaHumanMessageLogCapture& Capture, sol::table Success)
	{
		const TArray<FString> Errors = Capture.NewMessages(/*bErrorsOnly=*/ true);
		if (Errors.Num() > 0)
		{
			sol::table T = ExportFail(Lua, Session, Verb, FString::Printf(TEXT("engine reported %d error(s): %s"), Errors.Num(), *FString::Join(Errors, TEXT(" | "))), TEXT("EngineFailed"));
			T["engine_errors"] = StringArray(Lua, Errors);
			return T;
		}
		const TArray<FString> Warnings = Capture.NewMessages(/*bErrorsOnly=*/ false);
		if (Warnings.Num() > 0)
		{
			Success["engine_warnings"] = StringArray(Lua, Warnings);
		}
		Success["message_log_captured"] = Capture.Available();
		Success["ok"] = true;
		Session.Log(FString::Printf(TEXT("[OK] %s"), Verb));
		return Success;
	}

	bool ValidExternalPath(const FString& Path)
	{
		return !Path.IsEmpty() && FPaths::ValidatePath(Path);
	}

	FString ProbeAsset(const FString& PackagePath, const FString& AssetName)
	{
		const FString ObjectPath = FString::Printf(TEXT("%s/%s.%s"), *PackagePath, *AssetName, *AssetName);
		if (UObject* Found = NeoLuaAsset::ResolveWithRegistry<UObject>(ObjectPath))
		{
			return Found->GetPathName();
		}
		return FString();
	}

	FString ProbeFile(const FString& Folder, const FString& FileName)
	{
		const FString FilePath = FPaths::Combine(Folder, FileName);
		return IFileManager::Get().FileExists(*FilePath) ? FilePath : FString();
	}

	void AddProbe(sol::state_view& Lua, sol::table& Into, const TCHAR* Key, const FString& Found)
	{
		if (!Found.IsEmpty())
		{
			Into[TCHAR_TO_UTF8(Key)] = TCHAR_TO_UTF8(*Found);
		}
	}
}

static void BindMetaHumanExportVerbs(sol::state& Lua, FLuaSessionData& Session)
{
	// ---- metahuman_export_dcc(asset, params) ----
	Lua.set_function("metahuman_export_dcc", [&Session](sol::object AssetObj, sol::object ParamsObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_export_dcc");
		UMetaHumanCharacter* MHC = ResolveExportCharacter(AssetObj, Session, Verb);
		if (!MHC)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("could not resolve a MetaHumanCharacter asset"), TEXT("InvalidAsset"));
		}
		if (!ParamsObj.is<sol::table>())
		{
			return ExportFail(LuaView, Session, Verb, TEXT("params must be a table with external_path"), TEXT("Rejected"));
		}

		FMetaHumanDCCExportParams Params;
		FString Err;
		for (const auto& Pair : ParamsObj.as<sol::table>())
		{
			if (!Pair.first.is<std::string>())
			{
				return ExportFail(LuaView, Session, Verb, TEXT("params keys must be strings"), TEXT("Rejected"));
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			bool B = false;
			FString Str;
			if (Key == TEXT("external_path")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.ExternalPath = Str; }
			else if (Key == TEXT("bake_makeup")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bBakeMakeUp = B; }
			else if (Key == TEXT("compress_zip")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bCompressInZipFile = B; }
			else if (Key == TEXT("archive_name")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.ArchiveName = Str; }
			else return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("unknown param '%s'"), *Key), TEXT("Rejected"));
		}

		// Same preconditions as MetaHumanCharacterExportBlueprintLibrary.cpp:53-75, checked first
		// so the engine never opens the Message Log for a predictable refusal.
		if (!ValidExternalPath(Params.ExternalPath))
		{
			return ExportFail(LuaView, Session, Verb, TEXT("'external_path' is required and must be a valid folder path"), TEXT("Rejected"));
		}
		UMetaHumanCharacterEditorSubsystem* Subsystem = NeoLuaSubsystem::GetEditor<UMetaHumanCharacterEditorSubsystem>();
		if (!Subsystem)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("MetaHumanCharacterEditorSubsystem not available"), TEXT("Unsupported"));
		}
		const EMetaHumanCharacterRigState RigState = Subsystem->GetRiggingState(MHC);
		if (RigState != EMetaHumanCharacterRigState::Rigged)
		{
			return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("character is %s; run metahuman_auto_rig(asset) and wait for 'Rigged' before exporting"), RigStateName(RigState)), TEXT("NotRigged"));
		}
		if (!MHC->HasHighResolutionTextures())
		{
			return ExportFail(LuaView, Session, Verb, TEXT("character has no high-resolution textures; run metahuman_request_textures(asset) first"), TEXT("NoTextures"));
		}

		FMetaHumanMessageLogCapture Capture;
		UMetaHumanCharacterExportBlueprintLibrary::ExportDCC(MHC, Params);

		sol::table Result = LuaView.create_table();
		Result["path"] = TCHAR_TO_UTF8(*Params.ExternalPath);
		Result["archive_name"] = TCHAR_TO_UTF8(*(Params.ArchiveName.IsEmpty() ? MHC->GetName() : Params.ArchiveName));
		Result["compress_zip"] = Params.bCompressInZipFile;
		return FinishLibraryCall(LuaView, Session, Verb, Capture, Result);
	});

	// ---- metahuman_export_dna(asset, params) ----
	Lua.set_function("metahuman_export_dna", [&Session](sol::object AssetObj, sol::object ParamsObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_export_dna");
		UMetaHumanCharacter* MHC = ResolveExportCharacter(AssetObj, Session, Verb);
		if (!MHC)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("could not resolve a MetaHumanCharacter asset"), TEXT("InvalidAsset"));
		}
		if (!ParamsObj.is<sol::table>())
		{
			return ExportFail(LuaView, Session, Verb, TEXT("params must be a table with project_path and/or external_path"), TEXT("Rejected"));
		}

		FMetaHumanDNAExportParams Params;
		FString Err;
		for (const auto& Pair : ParamsObj.as<sol::table>())
		{
			if (!Pair.first.is<std::string>())
			{
				return ExportFail(LuaView, Session, Verb, TEXT("params keys must be strings"), TEXT("Rejected"));
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			bool B = false;
			FString Str;
			if (Key == TEXT("project_path")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.ProjectPath = Str; }
			else if (Key == TEXT("external_path")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.ExternalPath = Str; }
			else if (Key == TEXT("head")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bDNAHead = B; }
			else if (Key == TEXT("body")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bDNABody = B; }
			else if (Key == TEXT("overwrite")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bOverwriteExistingAssets = B; }
			else return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("unknown param '%s'"), *Key), TEXT("Rejected"));
		}

		// MetaHumanCharacterExportBlueprintLibrary.cpp:191-214
		const bool bValidProject = FPackageName::IsValidLongPackageName(Params.ProjectPath);
		const bool bValidExternal = ValidExternalPath(Params.ExternalPath);
		if (!Params.ProjectPath.IsEmpty() && !bValidProject)
		{
			return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("'project_path' must be a long package path such as /Game/MetaHumans (got %s)"), *Params.ProjectPath), TEXT("Rejected"));
		}
		if (!bValidProject && !bValidExternal)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("at least one of 'project_path' (/Game/...) or 'external_path' (folder on disk) is required"), TEXT("Rejected"));
		}
		if (!Params.bDNAHead && !Params.bDNABody)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("nothing to export: head and body are both false"), TEXT("Rejected"));
		}
		if (Params.bDNAHead && !MHC->HasFaceDNA())
		{
			return ExportFail(LuaView, Session, Verb, TEXT("character has no face DNA; run metahuman_auto_rig(asset) or pass head=false"), TEXT("NoFaceDNA"));
		}
		if (bValidProject && !Session.EnsurePackageNameEditable(Params.ProjectPath / (MHC->GetName() + TEXT("_Head")), Verb))
		{
			return ExportFail(LuaView, Session, Verb, Session.EditAccessFailure, TEXT("NotEditable"));
		}

		FMetaHumanMessageLogCapture Capture;
		UMetaHumanCharacterExportBlueprintLibrary::ExportDNA(MHC, Params);

		const FString Name = MHC->GetName();
		sol::table Result = LuaView.create_table();
		sol::table Assets = LuaView.create_table();
		sol::table Files = LuaView.create_table();
		if (bValidProject)
		{
			if (Params.bDNAHead) AddProbe(LuaView, Assets, TEXT("head"), ProbeAsset(Params.ProjectPath, Name + TEXT("_Head")));
			if (Params.bDNABody) AddProbe(LuaView, Assets, TEXT("body"), ProbeAsset(Params.ProjectPath, Name + TEXT("_Body")));
			Result["project_path"] = TCHAR_TO_UTF8(*Params.ProjectPath);
		}
		if (bValidExternal)
		{
			if (Params.bDNAHead) AddProbe(LuaView, Files, TEXT("head"), ProbeFile(Params.ExternalPath, Name + TEXT("_Head.dna")));
			if (Params.bDNABody) AddProbe(LuaView, Files, TEXT("body"), ProbeFile(Params.ExternalPath, Name + TEXT("_Body.dna")));
			Result["external_path"] = TCHAR_TO_UTF8(*Params.ExternalPath);
		}
		Result["assets"] = Assets;
		Result["files"] = Files;
		Result["probe_note"] = "assets/files are probed by the default <Name>_Head/<Name>_Body names; overwrite=false may have produced unique names";
		return FinishLibraryCall(LuaView, Session, Verb, Capture, Result);
	});

	// ---- metahuman_export_geometry(asset, params?) ----
	Lua.set_function("metahuman_export_geometry", [&Session](sol::object AssetObj, sol::optional<sol::table> ParamsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_export_geometry");
		UMetaHumanCharacter* MHC = ResolveExportCharacter(AssetObj, Session, Verb);
		if (!MHC)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("could not resolve a MetaHumanCharacter asset"), TEXT("InvalidAsset"));
		}

		FMetaHumanGeometryExportParams Params;
		FString Err;
		if (ParamsOpt.has_value())
		{
			for (const auto& Pair : ParamsOpt.value())
			{
				if (!Pair.first.is<std::string>())
				{
					return ExportFail(LuaView, Session, Verb, TEXT("params keys must be strings"), TEXT("Rejected"));
				}
				const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
				bool B = false;
				FString Str;
				if (Key == TEXT("project_path")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.ProjectPath = Str; }
				else if (Key == TEXT("head")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bHeadSkeletalMesh = B; }
				else if (Key == TEXT("body")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bBodySkeletalMesh = B; }
				else if (Key == TEXT("full_body")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bFullBodySkeletalMesh = B; }
				else if (Key == TEXT("overwrite")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bOverwriteExistingAssets = B; }
				else return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("unknown param '%s'"), *Key), TEXT("Rejected"));
			}
		}

		// MetaHumanCharacterExportBlueprintLibrary.cpp:437-453
		if (!FPackageName::IsValidLongPackageName(Params.ProjectPath))
		{
			return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("'project_path' must be a long package path such as /Game/MetaHumans (got %s)"), *Params.ProjectPath), TEXT("Rejected"));
		}
		if (!Params.bHeadSkeletalMesh && !Params.bBodySkeletalMesh && !Params.bFullBodySkeletalMesh)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("nothing to export: head, body and full_body are all false"), TEXT("Rejected"));
		}
		if (!MHC->IsCharacterValid())
		{
			return ExportFail(LuaView, Session, Verb, TEXT("character is not valid (IsCharacterValid() false)"), TEXT("InvalidAsset"));
		}
		UMetaHumanCharacterEditorSubsystem* Subsystem = NeoLuaSubsystem::GetEditor<UMetaHumanCharacterEditorSubsystem>();
		if (!Subsystem)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("MetaHumanCharacterEditorSubsystem not available"), TEXT("Unsupported"));
		}
		// Cheap refusal first: TryAddObjectToEdit creates editor data, loads DNA and
		// builds a preview, so a non-editable target must not leave a session behind.
		if (!Session.EnsurePackageNameEditable(Params.ProjectPath / (MHC->GetName() + TEXT("_Head")), Verb))
		{
			return ExportFail(LuaView, Session, Verb, Session.EditAccessFailure, TEXT("NotEditable"));
		}
		if (!EnsureExportCharacterRegistered(Subsystem, MHC, Session, Verb))
		{
			return ExportFail(LuaView, Session, Verb, TEXT("could not open the character for editing (TryAddObjectToEdit failed); ExportGeometry requires editor data"), TEXT("NotEditing"));
		}

		FMetaHumanMessageLogCapture Capture;
		UMetaHumanCharacterExportBlueprintLibrary::ExportGeometry(MHC, Params);

		const FString Name = MHC->GetName();
		sol::table Result = LuaView.create_table();
		sol::table Assets = LuaView.create_table();
		if (Params.bHeadSkeletalMesh) AddProbe(LuaView, Assets, TEXT("head"), ProbeAsset(Params.ProjectPath, Name + TEXT("_Head")));
		if (Params.bBodySkeletalMesh) AddProbe(LuaView, Assets, TEXT("body"), ProbeAsset(Params.ProjectPath, Name + TEXT("_Body")));
		if (Params.bFullBodySkeletalMesh) AddProbe(LuaView, Assets, TEXT("full_body"), ProbeAsset(Params.ProjectPath, Name + TEXT("_FullBody")));
		Result["assets"] = Assets;
		Result["project_path"] = TCHAR_TO_UTF8(*Params.ProjectPath);
		Result["is_editing"] = Subsystem->IsObjectAddedForEditing(MHC);
		return FinishLibraryCall(LuaView, Session, Verb, Capture, Result);
	});

	// ---- metahuman_export_materials(asset, params?) ----
	Lua.set_function("metahuman_export_materials", [&Session](sol::object AssetObj, sol::optional<sol::table> ParamsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_export_materials");
		UMetaHumanCharacter* MHC = ResolveExportCharacter(AssetObj, Session, Verb);
		if (!MHC)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("could not resolve a MetaHumanCharacter asset"), TEXT("InvalidAsset"));
		}

		FMetaHumanMaterialsExportParams Params;
		FString Err;
		if (ParamsOpt.has_value())
		{
			for (const auto& Pair : ParamsOpt.value())
			{
				if (!Pair.first.is<std::string>())
				{
					return ExportFail(LuaView, Session, Verb, TEXT("params keys must be strings"), TEXT("Rejected"));
				}
				const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
				bool B = false;
				FString Str;
				if (Key == TEXT("project_path")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.ProjectPath = Str; }
				else if (Key == TEXT("apply_as_overrides")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bApplyAsOverrides = B; }
				else return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("unknown param '%s'"), *Key), TEXT("Rejected"));
			}
		}

		// MetaHumanCharacterExportBlueprintLibrary.cpp:794-806
		if (!FPackageName::IsValidLongPackageName(Params.ProjectPath))
		{
			return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("'project_path' must be a long package path such as /Game/MetaHumans (got %s)"), *Params.ProjectPath), TEXT("Rejected"));
		}
		if (!MHC->HasHighResolutionTextures())
		{
			return ExportFail(LuaView, Session, Verb, TEXT("character has no high-resolution textures; run metahuman_request_textures(asset) first"), TEXT("NoTextures"));
		}
		if (Params.bApplyAsOverrides && !Session.EnsureAssetEditable(MHC, Verb))
		{
			return ExportFail(LuaView, Session, Verb, Session.EditAccessFailure, TEXT("NotEditable"));
		}

		const FString Folder = Params.ProjectPath / FString::Printf(TEXT("%s_MaterialsExport"), *MHC->GetName());
		FMetaHumanMessageLogCapture Capture;
		if (Params.bApplyAsOverrides)
		{
			// The library writes material overrides onto the character asset; keep it
			// undoable, and never record a partial override set as a successful undo
			// step. Cancel only a transaction this verb opened.
			const bool bOwnTransaction = GEditor && !GEditor->IsTransactionActive();
			FScopedTransaction Transaction(FText::FromString(TEXT("NeoStack MetaHuman Export Materials")));
			MHC->Modify();
			UMetaHumanCharacterExportBlueprintLibrary::ExportMaterials(MHC, Params);
			if (bOwnTransaction && Capture.NewMessages(/*bErrorsOnly=*/ true).Num() > 0)
			{
				Transaction.Cancel();
			}
		}
		else
		{
			UMetaHumanCharacterExportBlueprintLibrary::ExportMaterials(MHC, Params);
		}

		sol::table Result = LuaView.create_table();
		Result["folder"] = TCHAR_TO_UTF8(*Folder);
		Result["applied_as_overrides"] = Params.bApplyAsOverrides;
		return FinishLibraryCall(LuaView, Session, Verb, Capture, Result);
	});

	// ---- metahuman_export_posed_dna(asset, params) ----
	Lua.set_function("metahuman_export_posed_dna", [&Session](sol::object AssetObj, sol::object ParamsObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_export_posed_dna");
		UMetaHumanCharacter* MHC = ResolveExportCharacter(AssetObj, Session, Verb);
		if (!MHC)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("could not resolve a MetaHumanCharacter asset"), TEXT("InvalidAsset"));
		}
		if (!ParamsObj.is<sol::table>())
		{
			return ExportFail(LuaView, Session, Verb, TEXT("params must be a table with target_mesh_key and project_path/external_path"), TEXT("Rejected"));
		}

		FMetaHumanPosedDNAExportParams Params;
		FString Err;
		bool bHasKey = false;
		for (const auto& Pair : ParamsObj.as<sol::table>())
		{
			if (!Pair.first.is<std::string>())
			{
				return ExportFail(LuaView, Session, Verb, TEXT("params keys must be strings"), TEXT("Rejected"));
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			bool B = false;
			FString Str;
			if (Key == TEXT("project_path")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.ProjectPath = Str; }
			else if (Key == TEXT("external_path")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.ExternalPath = Str; }
			else if (Key == TEXT("asset_name")) { if (!ReadExportString(Pair.second, Key, Str, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.AssetName = Str; }
			else if (Key == TEXT("overwrite")) { if (!ReadExportBool(Pair.second, Key, B, Err)) return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected")); Params.bOverwriteExistingAssets = B; }
			else if (Key == TEXT("target_mesh_key"))
			{
				if (!Pair.second.is<sol::table>())
				{
					return ExportFail(LuaView, Session, Verb, TEXT("'target_mesh_key' must be a table {body_mesh=, head_mesh=, combined_mesh=}"), TEXT("Rejected"));
				}
				for (const auto& KeyPair : Pair.second.as<sol::table>())
				{
					if (!KeyPair.first.is<std::string>())
					{
						return ExportFail(LuaView, Session, Verb, TEXT("'target_mesh_key' keys must be strings"), TEXT("Rejected"));
					}
					const FString SubKey = NeoLuaStr::ToFString(KeyPair.first.as<std::string>());
					if (!ReadExportString(KeyPair.second, TEXT("target_mesh_key.") + SubKey, Str, Err))
					{
						return ExportFail(LuaView, Session, Verb, Err, TEXT("Rejected"));
					}
					const FSoftObjectPath SoftPath(NeoLuaAsset::ToObjectPath(Str));
					if (SubKey == TEXT("body_mesh")) Params.TargetMeshKey.BodyMesh = TSoftObjectPtr<UObject>(SoftPath);
					else if (SubKey == TEXT("head_mesh")) Params.TargetMeshKey.HeadMesh = TSoftObjectPtr<UObject>(SoftPath);
					else if (SubKey == TEXT("combined_mesh")) Params.TargetMeshKey.CombinedMesh = TSoftObjectPtr<UObject>(SoftPath);
					else return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("unknown target_mesh_key field '%s' (expected body_mesh, head_mesh, combined_mesh)"), *SubKey), TEXT("Rejected"));
					bHasKey = true;
				}
			}
			else return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("unknown param '%s'"), *Key), TEXT("Rejected"));
		}

		// MetaHumanCharacterExportBlueprintLibrary.cpp:907-924
		const bool bValidProject = FPackageName::IsValidLongPackageName(Params.ProjectPath);
		const bool bValidExternal = ValidExternalPath(Params.ExternalPath);
		if (!Params.ProjectPath.IsEmpty() && !bValidProject)
		{
			return ExportFail(LuaView, Session, Verb, FString::Printf(TEXT("'project_path' must be a long package path such as /Game/MetaHumans (got %s)"), *Params.ProjectPath), TEXT("Rejected"));
		}
		if (!bValidProject && !bValidExternal)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("at least one of 'project_path' (/Game/...) or 'external_path' (folder on disk) is required"), TEXT("Rejected"));
		}
		if (!bHasKey)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("'target_mesh_key' is required (the key used at conform time)"), TEXT("Rejected"));
		}
		if (MHC->GetBodyTargetPoseStateData(Params.TargetMeshKey).GetSize() == 0)
		{
			return ExportFail(LuaView, Session, Verb, TEXT("no posed state stored for this target_mesh_key; run metahuman_conform_body(asset, body_mesh) / UMetaHumanCharacterEditorSubsystem::ConformToTargetMeshes with the same key first"), TEXT("NoPosedState"));
		}
		const FString PosedName = Params.AssetName.IsEmpty() ? FString::Printf(TEXT("%s_Posed"), *MHC->GetName()) : Params.AssetName;
		if (bValidProject && !Session.EnsurePackageNameEditable(Params.ProjectPath / PosedName, Verb))
		{
			return ExportFail(LuaView, Session, Verb, Session.EditAccessFailure, TEXT("NotEditable"));
		}

		FMetaHumanMessageLogCapture Capture;
		UMetaHumanCharacterExportBlueprintLibrary::ExportPosedDNA(MHC, Params);

		sol::table Result = LuaView.create_table();
		Result["asset_name"] = TCHAR_TO_UTF8(*PosedName);
		if (bValidProject)
		{
			AddProbe(LuaView, Result, TEXT("asset"), ProbeAsset(Params.ProjectPath, PosedName));
		}
		if (bValidExternal)
		{
			AddProbe(LuaView, Result, TEXT("file"), ProbeFile(Params.ExternalPath, PosedName + TEXT(".dna")));
		}
		return FinishLibraryCall(LuaView, Session, Verb, Capture, Result);
	});
}

#else // !NSAI_METAHUMAN_EXPORT_VERBS

static void BindMetaHumanExportVerbs(sol::state& Lua, FLuaSessionData& Session)
{
	static const char* UnsupportedMessage =
		"unsupported: MetaHuman Creator export verbs require UE 5.8 (UMetaHumanCharacterExportBlueprintLibrary) with the MetaHumanCharacter plugin compiled into NSAI_MetaHuman_Integration";

	auto Unsupported = [&Session](const char* Verb, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), UTF8_TO_TCHAR(Verb), UTF8_TO_TCHAR(UnsupportedMessage)));
		sol::table T = LuaView.create_table();
		T["ok"] = false;
		T["error"] = UnsupportedMessage;
		T["code"] = "Unsupported";
		T["supported"] = false;
		T["min_version"] = "5.8";
		return T;
	};

	Lua.set_function("metahuman_export_dcc", [Unsupported](sol::object, sol::object, sol::this_state S) -> sol::object { return Unsupported("metahuman_export_dcc", S); });
	Lua.set_function("metahuman_export_dna", [Unsupported](sol::object, sol::object, sol::this_state S) -> sol::object { return Unsupported("metahuman_export_dna", S); });
	Lua.set_function("metahuman_export_geometry", [Unsupported](sol::object, sol::optional<sol::table>, sol::this_state S) -> sol::object { return Unsupported("metahuman_export_geometry", S); });
	Lua.set_function("metahuman_export_materials", [Unsupported](sol::object, sol::optional<sol::table>, sol::this_state S) -> sol::object { return Unsupported("metahuman_export_materials", S); });
	Lua.set_function("metahuman_export_posed_dna", [Unsupported](sol::object, sol::object, sol::this_state S) -> sol::object { return Unsupported("metahuman_export_posed_dna", S); });
}

#endif // NSAI_METAHUMAN_EXPORT_VERBS

// ============================================================================
// Readiness (Creator present, UE 5.7+)
// ============================================================================

static void BindMetaHumanExportReadiness(sol::state& Lua, FLuaSessionData& Session)
{
#if NSAI_METAHUMAN_EXPORT_READINESS
	Lua.set_function("metahuman_export_readiness", [&Session](sol::object AssetObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UMetaHumanCharacter* MHC = ResolveExportCharacter(AssetObj, Session, TEXT("metahuman_export_readiness"));
		if (!MHC)
		{
			return sol::lua_nil;
		}
		UMetaHumanCharacterEditorSubsystem* Subsystem = NeoLuaSubsystem::GetEditor<UMetaHumanCharacterEditorSubsystem>();

		sol::table T = LuaView.create_table();
		T["name"] = TCHAR_TO_UTF8(*MHC->GetName());
		T["path"] = TCHAR_TO_UTF8(*MHC->GetPathName());
		T["is_valid"] = MHC->IsCharacterValid();
		const bool bHasFaceDNA = MHC->HasFaceDNA();
		const bool bHasBodyDNA = MHC->HasBodyDNA();
		const bool bHighRes = MHC->HasHighResolutionTextures();
		T["has_face_dna"] = bHasFaceDNA;
		T["has_body_dna"] = bHasBodyDNA;
		T["has_high_res_textures"] = bHighRes;
		T["has_synthesized_textures"] = MHC->HasSynthesizedTextures();
		bool bRigged = false;
		if (Subsystem)
		{
			const EMetaHumanCharacterRigState RigState = Subsystem->GetRiggingState(MHC);
			bRigged = RigState == EMetaHumanCharacterRigState::Rigged;
			T["rigging_state"] = TCHAR_TO_UTF8(RigStateName(RigState));
			T["is_editing"] = Subsystem->IsObjectAddedForEditing(MHC);
		}
		else
		{
			T["rigging_state"] = "Unknown";
			T["is_editing"] = false;
		}
		T["dcc_ready"] = bRigged && bHighRes;
		T["dna_head_ready"] = bHasFaceDNA;
		T["dna_body_ready"] = true;
		T["geometry_ready"] = MHC->IsCharacterValid();
		T["materials_ready"] = bHighRes;
		T["export_library_available"] = NSAI_METAHUMAN_EXPORT_VERBS != 0;
		T["engine_version"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION));
		T["min_version"] = "5.8";
		if (!(NSAI_METAHUMAN_EXPORT_VERBS != 0))
		{
			T["unsupported_reason"] = "export verbs require UE 5.8 (UMetaHumanCharacterExportBlueprintLibrary)";
		}
		return T;
	});
#else
	Lua.set_function("metahuman_export_readiness", [&Session](sol::object, sol::this_state S) -> sol::object
	{
		Session.Log(TEXT("[FAIL] metahuman_export_readiness -> unsupported: MetaHuman Creator (UE 5.7+) not compiled into NSAI_MetaHuman_Integration"));
		return sol::lua_nil;
	});
#endif
}

namespace NSAIMetaHumanExtension
{
	const TArray<FLuaFunctionDoc>& GetMetaHumanExportLuaDocs()
	{
		return MetaHumanExportDocs;
	}

	void BindMetaHumanExportLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindMetaHumanExportReadiness(Lua, Session);
		BindMetaHumanExportVerbs(Lua, Session);
	}
}

#endif // WITH_NSAI_METAHUMAN_INTEGRATION
