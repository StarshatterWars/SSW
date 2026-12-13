// Copyright 2026 Betide Studio. All Rights Reserved.

#include "EpicAgentSkillBridge.h"

#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "NSAIEpicToolsetsSettings.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Factories/BlueprintFactory.h"
#include "IAssetTools.h"
#include "Internationalization/Regex.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "NeoStackAIModule.h"

namespace NSAIEpicSkills
{
	namespace
	{
		const TCHAR* AgentSkillClassPath = TEXT("/Script/ToolsetRegistry.AgentSkill");
		const TCHAR* RegistrySettingsClassPath = TEXT("/Script/ToolsetRegistry.ToolsetRegistrySettings");
		const FName DescriptionName(TEXT("Description"));
		const FName InstructionsName(TEXT("Instructions"));
		const FName GeneratePromptName(TEXT("GeneratePrompt"));
		const FName ReturnValueName(TEXT("ReturnValue"));

		FStrProperty* FindStringProperty(const UClass* Class, const FName Name)
		{
			return Class ? CastField<FStrProperty>(Class->FindPropertyByName(Name)) : nullptr;
		}

		FString NormaliseFolder(FString Folder)
		{
			Folder.TrimStartAndEndInline();
			Folder.ReplaceInline(TEXT("\\"), TEXT("/"));
			while (Folder.Len() > 1 && Folder.EndsWith(TEXT("/")))
			{
				Folder.LeftChopInline(1);
			}
			return Folder;
		}

		bool IsCompilerArtefact(const UClass* Class)
		{
			if (!Class)
			{
				return true;
			}
			if (Class->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				return true;
			}
			const FString Name = Class->GetName();
			return Name.StartsWith(TEXT("SKEL_")) || Name.StartsWith(TEXT("REINST_")) || Name.StartsWith(TEXT("TRASHCLASS_"))
				|| Name.StartsWith(TEXT("PLACEHOLDER-CLASS"));
		}

		/**
		 * True for a Blueprint-backed skill class whose asset has been deleted but
		 * not yet garbage collected. The non-force engine delete only clears
		 * RF_Public | RF_Standalone and unregisters the asset
		 * (ObjectTools.cpp:3526-3533); the Blueprint, its generated class and CDO
		 * stay at their object path until nothing references them, and an undo
		 * record of an earlier configure() keeps them alive. UObject::IsAsset()
		 * (Obj.cpp:2760-2763) is the engine's contract for "still an asset", the
		 * same test core delete_asset uses (LuaBinding_Explore.cpp:286-299).
		 * DeleteSkillBlueprint also renames the ghost into the transient package,
		 * which the outer-package check catches.
		 */
		bool IsDeletedGhost(const UClass* SkillClass)
		{
			if (!SkillClass || SkillClass->HasAnyClassFlags(CLASS_Native))
			{
				return false;
			}
			if (SkillClass->GetOutermost() == GetTransientPackage() && !SkillClass->HasAnyFlags(RF_Transient))
			{
				// Python-generated classes are RF_Transient in their own package; a
				// non-transient class in /Engine/Transient is a trashed Blueprint class.
				return true;
			}
			if (const UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(SkillClass))
			{
				return !IsValid(Blueprint) || !Blueprint->IsAsset() || Blueprint->GetOutermost() == GetTransientPackage();
			}
			return false;
		}

		/** Splits /Pkg/Name.Object into the long package name. */
		FString PackageNameOfPath(const FString& Path)
		{
			FString PackageName = Path;
			int32 DotIndex = INDEX_NONE;
			if (PackageName.FindLastChar(TEXT('.'), DotIndex))
			{
				PackageName.LeftInline(DotIndex);
			}
			return PackageName;
		}

		/** LoadObject only when a package can be found on disk (or is a script package), so a deleted path does not log load failures. */
		UClass* LoadSkillClassIfPackageExists(const FString& ObjectPath)
		{
			const FString PackageName = PackageNameOfPath(ObjectPath);
			if (PackageName.StartsWith(TEXT("/Script/")) || (FPackageName::IsValidLongPackageName(PackageName) && FPackageName::DoesPackageExist(PackageName)))
			{
				return LoadObject<UClass>(nullptr, *ObjectPath);
			}
			return nullptr;
		}

		FString CallGeneratePrompt(UObject* CDO, const FString& Instructions)
		{
			if (!CDO)
			{
				return Instructions;
			}
			UFunction* Function = CDO->FindFunction(GeneratePromptName);
			if (!Function)
			{
				return Instructions;
			}
			FStrProperty* InputProperty = CastField<FStrProperty>(Function->FindPropertyByName(TEXT("InitialInstructions")));
			FStrProperty* ReturnProperty = CastField<FStrProperty>(Function->FindPropertyByName(ReturnValueName));
			if (!InputProperty || !ReturnProperty)
			{
				return Instructions;
			}
			FStructOnScope Params(Function);
			InputProperty->SetPropertyValue_InContainer(Params.GetStructMemory(), Instructions);
			CDO->ProcessEvent(Function, Params.GetStructMemory());
			return ReturnProperty->GetPropertyValue_InContainer(Params.GetStructMemory());
		}

		bool ReadRecord(UClass* SkillClass, FSkillRecord& Out, FSkillError& OutError)
		{
			UObject* CDO = SkillClass ? SkillClass->GetDefaultObject() : nullptr;
			if (!CDO)
			{
				OutError.Set(TEXT("no_cdo"), FString::Printf(TEXT("%s has no class default object."), SkillClass ? *SkillClass->GetPathName() : TEXT("<null>")));
				return false;
			}
			FStrProperty* DescriptionProperty = FindStringProperty(SkillClass, DescriptionName);
			FStrProperty* InstructionsProperty = FindStringProperty(SkillClass, InstructionsName);
			if (!DescriptionProperty || !InstructionsProperty)
			{
				OutError.Set(TEXT("reflection_contract_changed"),
					TEXT("UE AgentSkill reflection contract changed: Description or Instructions property not found."));
				return false;
			}
			Out.Path = SkillClass->GetPathName();
			Out.ClassName = SkillClass->GetName();
			Out.PackageName = SkillClass->GetPackage() ? SkillClass->GetPackage()->GetName() : FString();
			Out.Description = DescriptionProperty->GetPropertyValue_InContainer(CDO);
			Out.Instructions = InstructionsProperty->GetPropertyValue_InContainer(CDO);
			Out.Prompt = CallGeneratePrompt(CDO, Out.Instructions);
			Out.Kind = ClassifyKind(SkillClass);
			const UNSAIEpicToolsetsSettings* Settings = GetDefault<UNSAIEpicToolsetsSettings>();
			Out.bWritable = Out.Kind == TEXT("blueprint")
				&& Settings && Settings->bAllowSkillWriteThrough
				&& Settings->IsSkillFolderAllowed(FPackageName::GetLongPackagePath(Out.PackageName));
			return true;
		}

		void ApplyHiddenFlags(FSkillRecord& Record, const TArray<FString>& Blocked, const TArray<FString>& Allowed)
		{
			Record.bHiddenByEpic = false;
			Record.HiddenReason.Empty();
			if (!IsSkillPathAllowedByEpic(Record.Path, Blocked, Allowed))
			{
				Record.bHiddenByEpic = true;
				Record.HiddenReason = TEXT("filtered");
			}
			else if (Record.Description.IsEmpty())
			{
				Record.bHiddenByEpic = true;
				Record.HiddenReason = TEXT("empty_description");
			}
		}

		UClass* LoadSkillClass(const FString& InPath, UClass* AgentSkillClass, FSkillError& OutError)
		{
			FString Path = InPath;
			Path.TrimStartAndEndInline();
			if (Path.IsEmpty())
			{
				OutError.Set(TEXT("invalid_path"), TEXT("A skill class path is required, e.g. /Game/Skills/MySkill.MySkill_C."));
				return nullptr;
			}
			UClass* SkillClass = FindObject<UClass>(nullptr, *Path);
			if (!SkillClass)
			{
				SkillClass = LoadSkillClassIfPackageExists(Path);
			}
			if (!SkillClass && !Path.EndsWith(TEXT("_C")))
			{
				// Accept the Blueprint asset path (/Game/Skills/MySkill or /Game/Skills/MySkill.MySkill).
				const FString PackageName = PackageNameOfPath(Path);
				const FString ClassPath = FString::Printf(TEXT("%s.%s_C"), *PackageName, *FPackageName::GetShortName(PackageName));
				SkillClass = FindObject<UClass>(nullptr, *ClassPath);
				if (!SkillClass)
				{
					SkillClass = LoadSkillClassIfPackageExists(ClassPath);
				}
			}
			if (!SkillClass)
			{
				OutError.Set(TEXT("not_found"), FString::Printf(TEXT("%s is not an AgentSkill asset."), *Path));
				return nullptr;
			}
			if (IsDeletedGhost(SkillClass))
			{
				OutError.Set(TEXT("not_found"), FString::Printf(
					TEXT("%s was deleted; its Blueprint is no longer an asset and only lingers in memory until garbage collection."), *Path));
				return nullptr;
			}
			if (!SkillClass->IsChildOf(AgentSkillClass))
			{
				OutError.Set(TEXT("not_a_skill"), FString::Printf(TEXT("%s is not a UAgentSkill subclass."), *Path));
				return nullptr;
			}
			return SkillClass;
		}

		bool CheckEditableClass(UClass* SkillClass, FSkillError& OutError)
		{
			// Mirrors AgentSkill.cpp:156-162: native and transient (Python) classes have no
			// saveable asset backing, so a CDO edit would be lost on reload.
			if (SkillClass->HasAnyClassFlags(CLASS_Native) || SkillClass->HasAnyFlags(RF_Transient))
			{
				OutError.Set(TEXT("not_editable"), FString::Printf(
					TEXT("%s cannot be changed because it is not backed by a saveable asset (kind=%s). Edit the source script or code that defines it."),
					*SkillClass->GetPathName(), *ClassifyKind(SkillClass)));
				return false;
			}
			if (!UBlueprint::GetBlueprintFromClass(SkillClass))
			{
				OutError.Set(TEXT("not_editable"), FString::Printf(TEXT("%s has no Blueprint asset."), *SkillClass->GetPathName()));
				return false;
			}
			return true;
		}

		bool CheckWritePolicyForClass(UClass* SkillClass, FSkillError& OutError)
		{
			if (!IsWriteThroughEnabled())
			{
				OutError.Set(TEXT("write_through_disabled"),
					TEXT("AgentSkill write-through is disabled. Enable 'Allow AgentSkill write-through' in Editor Preferences > Plugins > NeoStack Epic Toolsets (or epic_toolsets_settings({allow_skill_write_through=true})) first."));
				return false;
			}
			const UNSAIEpicToolsetsSettings* Settings = GetDefault<UNSAIEpicToolsetsSettings>();
			const FString Folder = FPackageName::GetLongPackagePath(SkillClass->GetPackage()->GetName());
			if (!Settings || !Settings->IsSkillFolderAllowed(Folder))
			{
				OutError.Set(TEXT("folder_not_allowed"), FString::Printf(
					TEXT("%s is outside the allowed skill write folders (%s)."),
					*Folder, Settings ? *FString::Join(Settings->GetNormalisedSkillWriteFolders(), TEXT(", ")) : TEXT("")));
				return false;
			}
			return true;
		}

		void WriteCDOValues(UClass* SkillClass, const TOptional<FString>& Description, const TOptional<FString>& Instructions)
		{
			UObject* CDO = SkillClass->GetDefaultObject();
			FStrProperty* DescriptionProperty = FindStringProperty(SkillClass, DescriptionName);
			FStrProperty* InstructionsProperty = FindStringProperty(SkillClass, InstructionsName);
			// UClass::CreateDefaultObject allocates the CDO with RF_Public |
			// RF_ClassDefaultObject | RF_ArchetypeObject only (Class.cpp:5091) and
			// SaveToTransactionBuffer requires RF_Transactional (UObjectGlobals.cpp:3215).
			// The property editor gets the flag from PreEditChange(FEditPropertyChain&)
			// (Obj.cpp:586-594); we call the FProperty* overload, so set it here or the
			// Modify() below records nothing and Undo cannot restore the text.
			CDO->SetFlags(RF_Transactional);
			CDO->Modify();
			if (Description.IsSet() && DescriptionProperty)
			{
				CDO->PreEditChange(DescriptionProperty);
				DescriptionProperty->SetPropertyValue_InContainer(CDO, Description.GetValue());
				FPropertyChangedEvent Event(DescriptionProperty, EPropertyChangeType::ValueSet);
				CDO->PostEditChangeProperty(Event);
			}
			if (Instructions.IsSet() && InstructionsProperty)
			{
				CDO->PreEditChange(InstructionsProperty);
				InstructionsProperty->SetPropertyValue_InContainer(CDO, Instructions.GetValue());
				FPropertyChangedEvent Event(InstructionsProperty, EPropertyChangeType::ValueSet);
				CDO->PostEditChangeProperty(Event);
			}
			if (UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(SkillClass))
			{
				Blueprint->Modify();
			}
			if (UPackage* Package = SkillClass->GetPackage())
			{
				Package->MarkPackageDirty();
			}
		}

		/**
		 * Deletes a skill Blueprint through the regular non-force engine path.
		 * UEditorAssetLibrary::DeleteLoadedAssets resolves to ForceDeleteObjects
		 * (EditorAssetSubsystem.cpp:792), which runs GC while dismantling the
		 * generated class; and both ForceDeleteObjects (ObjectTools.cpp:2538-2547)
		 * and DeleteSingleObject (ObjectTools.cpp:3500-3504) call
		 * GEditor->ResetTransaction when the undo buffer is the only referencer,
		 * which UE 5.8 turns into a cancel of every active transaction. So this
		 * refuses while any transaction is open; Lua callers reach it through
		 * RunIsolated (segment transaction closed first), matching core delete_asset
		 * (LuaBinding_Explore.cpp:195-206, 253-270).
		 */
		bool DeleteSkillBlueprint(UBlueprint* Blueprint, FSkillError& OutError)
		{
			if (GEditor && GEditor->IsTransactionActive())
			{
				OutError.Set(TEXT("transaction_active"), FString::Printf(
					TEXT("%s cannot be deleted while an editor transaction is active; asset deletion resets the undo buffer. Retry after the current editor action completes."),
					*Blueprint->GetPathName()));
				return false;
			}
			const FString PackageName = Blueprint->GetPackage() ? Blueprint->GetPackage()->GetName() : FString();
			// A never-saved package only goes through PackagesToUnload in
			// CleanupAfterSuccessfulDelete and would leave its in-memory asset
			// registry row behind; keep it alive across the delete and publish the
			// removal ourselves (same shape as core delete_asset).
			TStrongObjectPtr<UPackage> UnsavedPackage;
			if (!PackageName.IsEmpty() && !FPackageName::DoesPackageExist(PackageName))
			{
				UnsavedPackage.Reset(Blueprint->GetPackage());
			}
			const FString BlueprintPath = Blueprint->GetPathName();
			const FString BlueprintName = Blueprint->GetName();
			// CleanupAfterSuccessfulDelete collects garbage; only touch the object
			// afterwards through a weak pointer.
			TWeakObjectPtr<UBlueprint> WeakBlueprint(Blueprint);
			TArray<UObject*> ObjectsToDelete;
			ObjectsToDelete.Add(Blueprint);
			const int32 Deleted = ObjectTools::DeleteObjects(ObjectsToDelete, /*bShowConfirmation*/ false,
				ObjectTools::EAllowCancelDuringDelete::CancelNotAllowed);
			if (Deleted != 1)
			{
				OutError.Set(TEXT("delete_failed"), FString::Printf(TEXT("Unable to delete %s (engine delete returned %d)."), *BlueprintPath, Deleted));
				return false;
			}
			// DeleteSingleObject only clears RF_Public | RF_Standalone and unregisters
			// the asset (ObjectTools.cpp:3526-3533). While anything references the
			// CDO (an undo record of an earlier configure() does) the Blueprint and
			// its generated class survive garbage collection at their original
			// object path, so FindObject would keep resolving the deleted skill.
			// Move the shell into the transient package under a TRASH_ name;
			// UBlueprint::Rename moves GeneratedClass / SkeletonGeneratedClass with
			// it (Blueprint.cpp:521-628, the asset-rename path), which is what
			// FKismetCompilerUtilities::ConsignToOblivion does on every recompile
			// (KismetCompilerMisc.cpp:503-536). No MarkAsGarbage: undo records
			// still reference the CDO and must keep resolving it.
			if (UBlueprint* Ghost = WeakBlueprint.Get())
			{
				if (Ghost->GetOutermost() != GetTransientPackage())
				{
					const FName TrashName = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), FName(*FString::Printf(TEXT("TRASH_%s"), *BlueprintName)));
					Ghost->ClearFlags(RF_Standalone | RF_Public);
					if (!Ghost->Rename(*TrashName.ToString(), GetTransientPackage(), REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional))
					{
						UE_LOG(LogNeoStackAI, Warning, TEXT("EpicSkills: deleted skill %s could not be moved to the transient package; list/get hide it through IsAsset()"), *BlueprintPath);
					}
				}
			}
			if (UnsavedPackage.IsValid() && FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
			{
				FAssetRegistryModule::GetRegistry().PackageDeleted(UnsavedPackage.Get());
				UnsavedPackage.Reset();
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			}
			return true;
		}
	}

	bool IsAvailable(FString* OutReason)
	{
		FString Error;
		const bool bAvailable = ResolveAgentSkillClass(Error) != nullptr;
		if (OutReason)
		{
			*OutReason = bAvailable ? FString() : Error;
		}
		return bAvailable;
	}

	UClass* ResolveAgentSkillClass(FString& OutError)
	{
		UClass* SkillClass = FindObject<UClass>(nullptr, AgentSkillClassPath);
		if (!SkillClass)
		{
			// Load by name only; NeoStack has no link-time dependency on the NoRedist module.
			FModuleManager::Get().LoadModule(TEXT("ToolsetRegistry"));
			SkillClass = LoadObject<UClass>(nullptr, AgentSkillClassPath);
		}
		if (!SkillClass)
		{
			OutError = TEXT("UE ToolsetRegistry is unavailable: /Script/ToolsetRegistry.AgentSkill did not resolve. Enable the experimental ToolsetRegistry plugin (UE 5.8+) and restart the editor.");
		}
		return SkillClass;
	}

	FString ClassifyKind(const UClass* SkillClass)
	{
		if (!SkillClass)
		{
			return TEXT("unknown");
		}
		if (SkillClass->HasAnyClassFlags(CLASS_Native))
		{
			return TEXT("native");
		}
		if (SkillClass->HasAnyFlags(RF_Transient))
		{
			const FString PackageName = SkillClass->GetPackage() ? SkillClass->GetPackage()->GetName() : FString();
			// PyUtil::GetGeneratedTypeOuterAndName places Python classes in "<...>/Python/<module>_PY".
			if (PackageName.EndsWith(TEXT("_PY")) || PackageName.Contains(TEXT("/Python/")))
			{
				return TEXT("python");
			}
			return TEXT("transient");
		}
		if (SkillClass->GetClass()->IsChildOf(UBlueprintGeneratedClass::StaticClass()) || UBlueprint::GetBlueprintFromClass(SkillClass))
		{
			return TEXT("blueprint");
		}
		return TEXT("unknown");
	}

	bool MatchesEpicPattern(const FString& Value, const FString& Pattern)
	{
		// NamePatternFilter.cpp: "/regex/" is a regular expression, anything else is a
		// case-insensitive substring ("(?i)\Q...\E").
		if (Pattern.Len() > 2 && Pattern.StartsWith(TEXT("/")) && Pattern.EndsWith(TEXT("/")))
		{
			FRegexPattern Regex(Pattern.Mid(1, Pattern.Len() - 2));
			FRegexMatcher Matcher(Regex, Value);
			return Matcher.FindNext();
		}
		return !Pattern.IsEmpty() && Value.Contains(Pattern, ESearchCase::IgnoreCase);
	}

	bool IsSkillPathAllowedByEpic(const FString& Path, const TArray<FString>& Blocked, const TArray<FString>& Allowed)
	{
		for (const FString& Pattern : Blocked)
		{
			if (MatchesEpicPattern(Path, Pattern))
			{
				return false;
			}
		}
		for (const FString& Pattern : Allowed)
		{
			if (MatchesEpicPattern(Path, Pattern))
			{
				return true;
			}
		}
		return Allowed.IsEmpty();
	}

	void ReadEpicSkillFilters(TArray<FString>& OutBlocked, TArray<FString>& OutAllowed)
	{
		OutBlocked.Reset();
		OutAllowed.Reset();
		UClass* SettingsClass = FindObject<UClass>(nullptr, RegistrySettingsClassPath);
		if (!SettingsClass)
		{
			SettingsClass = LoadObject<UClass>(nullptr, RegistrySettingsClassPath);
		}
		UObject* CDO = SettingsClass ? SettingsClass->GetDefaultObject() : nullptr;
		if (!CDO)
		{
			return;
		}
		auto ReadArray = [CDO, SettingsClass](const TCHAR* Name, TArray<FString>& Out)
		{
			FArrayProperty* ArrayProperty = CastField<FArrayProperty>(SettingsClass->FindPropertyByName(Name));
			FStrProperty* Inner = ArrayProperty ? CastField<FStrProperty>(ArrayProperty->Inner) : nullptr;
			if (!ArrayProperty || !Inner)
			{
				return;
			}
			FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(CDO));
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				Out.Add(Inner->GetPropertyValue(Helper.GetRawPtr(Index)));
			}
		};
		ReadArray(TEXT("AgentSkillBlockedNames"), OutBlocked);
		ReadArray(TEXT("AgentSkillAllowedNames"), OutAllowed);
	}

	bool ListSkills(const FListOptions& Options, TArray<FSkillRecord>& OutSkills, FSkillError& OutError)
	{
		OutSkills.Reset();
		FString ResolveError;
		UClass* AgentSkillClass = ResolveAgentSkillClass(ResolveError);
		if (!AgentSkillClass)
		{
			OutError.Set(TEXT("unavailable"), ResolveError);
			return false;
		}

		TArray<FString> Blocked;
		TArray<FString> Allowed;
		ReadEpicSkillFilters(Blocked, Allowed);

		TSet<FString> SeenPaths;
		TArray<UClass*> Classes;

		// Asset registry: Blueprint generated classes (unloaded assets included) and natives.
		if (Options.bLoadUnloaded && FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
		{
			IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
			TSet<FTopLevelAssetPath> Derived;
			Registry.GetDerivedClassNames({ FTopLevelAssetPath(AgentSkillClass) }, {}, Derived);
			for (const FTopLevelAssetPath& ClassPath : Derived)
			{
				const FString PathString = ClassPath.ToString();
				if (PathString == AgentSkillClassPath)
				{
					continue;
				}
				UClass* Loaded = FindObject<UClass>(nullptr, *PathString);
				if (!Loaded)
				{
					Loaded = LoadSkillClassIfPackageExists(PathString);
				}
				if (!Loaded)
				{
					UE_LOG(LogNeoStackAI, Warning, TEXT("EpicSkills: unable to load agent skill class %s"), *PathString);
					continue;
				}
				if (!IsCompilerArtefact(Loaded) && !IsDeletedGhost(Loaded) && !SeenPaths.Contains(Loaded->GetPathName()))
				{
					SeenPaths.Add(Loaded->GetPathName());
					Classes.Add(Loaded);
				}
			}
		}

		// Loaded classes (native + Python transient uclasses + already loaded Blueprints).
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Candidate = *It;
			if (Candidate == AgentSkillClass || !Candidate->IsChildOf(AgentSkillClass) || IsCompilerArtefact(Candidate) || IsDeletedGhost(Candidate))
			{
				continue;
			}
			if (!SeenPaths.Contains(Candidate->GetPathName()))
			{
				SeenPaths.Add(Candidate->GetPathName());
				Classes.Add(Candidate);
			}
		}

		Classes.Sort([](const UClass& A, const UClass& B) { return A.GetPathName() < B.GetPathName(); });
		for (UClass* SkillClass : Classes)
		{
			FSkillRecord Record;
			FSkillError ReadError;
			if (!ReadRecord(SkillClass, Record, ReadError))
			{
				continue;
			}
			ApplyHiddenFlags(Record, Blocked, Allowed);
			if (Record.bHiddenByEpic && !Options.bIncludeHidden)
			{
				continue;
			}
			OutSkills.Add(MoveTemp(Record));
		}
		return true;
	}

	bool GetSkill(const FString& Path, FSkillRecord& OutSkill, FSkillError& OutError)
	{
		FString ResolveError;
		UClass* AgentSkillClass = ResolveAgentSkillClass(ResolveError);
		if (!AgentSkillClass)
		{
			OutError.Set(TEXT("unavailable"), ResolveError);
			return false;
		}
		UClass* SkillClass = LoadSkillClass(Path, AgentSkillClass, OutError);
		if (!SkillClass || !ReadRecord(SkillClass, OutSkill, OutError))
		{
			return false;
		}
		TArray<FString> Blocked;
		TArray<FString> Allowed;
		ReadEpicSkillFilters(Blocked, Allowed);
		ApplyHiddenFlags(OutSkill, Blocked, Allowed);
		return true;
	}

	bool IsWriteThroughEnabled()
	{
		const UNSAIEpicToolsetsSettings* Settings = GetDefault<UNSAIEpicToolsetsSettings>();
		return Settings && Settings->bAllowSkillWriteThrough;
	}

	bool ValidateCreateArgs(const FCreateSkillArgs& Args, FSkillError& OutError)
	{
		if (!IsWriteThroughEnabled())
		{
			OutError.Set(TEXT("write_through_disabled"),
				TEXT("AgentSkill write-through is disabled. Enable 'Allow AgentSkill write-through' in Editor Preferences > Plugins > NeoStack Epic Toolsets (or epic_toolsets_settings({allow_skill_write_through=true})) first."));
			return false;
		}
		FString Name = Args.Name;
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty())
		{
			// AgentSkill.cpp:92-96
			OutError.Set(TEXT("invalid_name"), TEXT("Cannot create a skill with no name."));
			return false;
		}
		FText Reason;
		if (!FName::IsValidXName(Name, INVALID_OBJECTNAME_CHARACTERS, &Reason) || Name.Contains(TEXT("/")) || Name.Contains(TEXT(".")))
		{
			OutError.Set(TEXT("invalid_name"), FString::Printf(TEXT("'%s' is not a valid asset name: %s"), *Name, *Reason.ToString()));
			return false;
		}
		const FString Folder = NormaliseFolder(Args.Folder);
		if (Folder.IsEmpty() || Folder[0] != TEXT('/'))
		{
			// AgentSkill.cpp:98-103
			OutError.Set(TEXT("invalid_folder"), FString::Printf(TEXT("%s is not a valid folder path; it must start with '/' (e.g. /Game/Skills)."), *Args.Folder));
			return false;
		}
		if (!FPackageName::IsValidLongPackageName(Folder + TEXT("/") + Name))
		{
			OutError.Set(TEXT("invalid_folder"), FString::Printf(TEXT("%s/%s is not a valid long package name (unknown mount point?)."), *Folder, *Name));
			return false;
		}
		const UNSAIEpicToolsetsSettings* Settings = GetDefault<UNSAIEpicToolsetsSettings>();
		if (!Settings || !Settings->IsSkillFolderAllowed(Folder))
		{
			OutError.Set(TEXT("folder_not_allowed"), FString::Printf(
				TEXT("%s is outside the allowed skill write folders (%s)."),
				*Folder, Settings ? *FString::Join(Settings->GetNormalisedSkillWriteFolders(), TEXT(", ")) : TEXT("")));
			return false;
		}
		const FString PackageName = Folder + TEXT("/") + Name;
		// An in-memory package is only "taken" while it still holds a live asset:
		// after a non-force delete the (unloaded, empty) package object lingers
		// until garbage collection and must not block re-creating the skill.
		UPackage* ExistingPackage = FindPackage(nullptr, *PackageName);
		const UObject* ExistingAsset = ExistingPackage ? StaticFindObjectFast(UObject::StaticClass(), ExistingPackage, FName(*Name)) : nullptr;
		if ((ExistingAsset && IsValid(ExistingAsset) && ExistingAsset->IsAsset()) || FPackageName::DoesPackageExist(PackageName))
		{
			OutError.Set(TEXT("asset_exists"), FString::Printf(TEXT("An asset already exists at %s."), *PackageName));
			return false;
		}
		return true;
	}

	bool CreateSkill(const FCreateSkillArgs& Args, FString& OutPath, FSkillError& OutError)
	{
		OutPath.Reset();
		if (!ValidateCreateArgs(Args, OutError))
		{
			return false;
		}
		FString ResolveError;
		UClass* AgentSkillClass = ResolveAgentSkillClass(ResolveError);
		if (!AgentSkillClass)
		{
			OutError.Set(TEXT("unavailable"), ResolveError);
			return false;
		}
		FString Name = Args.Name;
		Name.TrimStartAndEndInline();
		const FString Folder = NormaliseFolder(Args.Folder);

		// AgentSkill.cpp:106-121: UBlueprintFactory with UAgentSkill as parent through IAssetTools.
		UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
		Factory->ParentClass = AgentSkillClass;
		Factory->bSkipClassPicker = true;
		IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
		UBlueprint* SkillBlueprint = Cast<UBlueprint>(AssetTools.CreateAsset(
			Name, Folder, UBlueprint::StaticClass(), Factory, FName(TEXT("NeoStackEpicSkills"))));
		if (!SkillBlueprint)
		{
			OutError.Set(TEXT("create_failed"), FString::Printf(TEXT("Unable to create AgentSkill Blueprint %s in %s."), *Name, *Folder));
			return false;
		}
		UClass* GeneratedClass = SkillBlueprint->GeneratedClass;
		if (!GeneratedClass || !FindStringProperty(GeneratedClass, DescriptionName) || !FindStringProperty(GeneratedClass, InstructionsName))
		{
			// Epic deletes the half-made asset here (AgentSkill.cpp:112-117). We may be
			// inside the Lua segment transaction, where deletion is unsafe (see
			// DeleteSkillBlueprint); in that case leave the asset in place and hand its
			// path back so the caller registers it for segment rollback.
			FSkillError CleanupError;
			const bool bRemoved = DeleteSkillBlueprint(SkillBlueprint, CleanupError);
			if (!bRemoved)
			{
				OutPath = SkillBlueprint->GetPathName();
			}
			OutError.Set(TEXT("reflection_contract_changed"), FString::Printf(
				TEXT("Created Blueprint has no generated class with Description/Instructions; %s"),
				bRemoved ? TEXT("asset removed.") : *FString::Printf(TEXT("asset left at %s for rollback (%s)."), *SkillBlueprint->GetPathName(), *CleanupError.Message)));
			return false;
		}

		{
			// Nested inside the Lua segment transaction when called from Lua; never cancelled.
			FScopedTransaction Transaction(NSLOCTEXT("NeoStack", "EpicSkillCreate", "Create Epic AgentSkill"));
			WriteCDOValues(GeneratedClass, Args.Description, Args.Instructions);
		}

		if (Args.bSave && !UEditorAssetLibrary::SaveLoadedAsset(SkillBlueprint, /*bOnlyIfIsDirty*/ false))
		{
			OutError.Set(TEXT("save_failed"), FString::Printf(TEXT("AgentSkill %s was created but could not be saved."), *GeneratedClass->GetPathName()));
			OutPath = GeneratedClass->GetPathName();
			return false;
		}
		OutPath = GeneratedClass->GetPathName();
		return true;
	}

	bool UpdateSkill(const FString& Path, const FUpdateSkillArgs& Args, FSkillRecord& OutSkill, FSkillError& OutError)
	{
		FString ResolveError;
		UClass* AgentSkillClass = ResolveAgentSkillClass(ResolveError);
		if (!AgentSkillClass)
		{
			OutError.Set(TEXT("unavailable"), ResolveError);
			return false;
		}
		UClass* SkillClass = LoadSkillClass(Path, AgentSkillClass, OutError);
		if (!SkillClass || !CheckEditableClass(SkillClass, OutError) || !CheckWritePolicyForClass(SkillClass, OutError))
		{
			return false;
		}
		if (!Args.Description.IsSet() && !Args.Instructions.IsSet())
		{
			OutError.Set(TEXT("nothing_to_change"), TEXT("configure() needs at least one of description or instructions."));
			return false;
		}
		UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(SkillClass);
		{
			FScopedTransaction Transaction(NSLOCTEXT("NeoStack", "EpicSkillUpdate", "Update Epic AgentSkill"));
			WriteCDOValues(SkillClass, Args.Description, Args.Instructions);
		}
		if (Args.bSave && Blueprint && !UEditorAssetLibrary::SaveLoadedAsset(Blueprint, /*bOnlyIfIsDirty*/ false))
		{
			OutError.Set(TEXT("save_failed"), FString::Printf(TEXT("AgentSkill %s was updated in memory but could not be saved."), *SkillClass->GetPathName()));
			return false;
		}
		return ReadRecord(SkillClass, OutSkill, OutError);
	}

	namespace
	{
		UBlueprint* ResolveDeletableSkill(const FString& Path, bool bForce, FSkillError& OutError)
		{
			FString ResolveError;
			UClass* AgentSkillClass = ResolveAgentSkillClass(ResolveError);
			if (!AgentSkillClass)
			{
				OutError.Set(TEXT("unavailable"), ResolveError);
				return nullptr;
			}
			UClass* SkillClass = LoadSkillClass(Path, AgentSkillClass, OutError);
			if (!SkillClass || !CheckEditableClass(SkillClass, OutError))
			{
				return nullptr;
			}
			if (!bForce && !CheckWritePolicyForClass(SkillClass, OutError))
			{
				return nullptr;
			}
			UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(SkillClass);
			if (!Blueprint)
			{
				OutError.Set(TEXT("not_editable"), FString::Printf(TEXT("%s has no Blueprint asset."), *SkillClass->GetPathName()));
				return nullptr;
			}
			return Blueprint;
		}
	}

	bool PreflightDeleteSkill(const FString& Path, bool bForce, FSkillError& OutError)
	{
		return ResolveDeletableSkill(Path, bForce, OutError) != nullptr;
	}

	bool DeleteSkill(const FString& Path, bool bForce, FSkillError& OutError)
	{
		UBlueprint* Blueprint = ResolveDeletableSkill(Path, bForce, OutError);
		if (!Blueprint)
		{
			return false;
		}
		return DeleteSkillBlueprint(Blueprint, OutError);
	}
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
