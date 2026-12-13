#ifndef WITH_NSAI_PCG_INTEGRATION
#define WITH_NSAI_PCG_INTEGRATION 0
#endif
#if WITH_NSAI_PCG_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Typed PCG interop node helpers. Every interop class (PCGGeometryScriptInterop,
// PCGExternalDataInterop, PCGPythonInteropEditor, PCGMeshPartitionInterop) is addressed
// by /Script class path through reflection so NSAI_PCG_Integration keeps PCG as its only
// hard link dependency. Nodes are spawned through the core add_node global (schema
// action by display title, see NSAIPCGNodeSpawn) and their options are staged on a
// transient probe of the settings class before the graph is touched.

#include "PCGInteropsBinding.h"
#include "NSAIPCGNodeSpawn.h"

#include "Lua/LuaActorResolver.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaStr.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/EngineVersionComparison.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "PCGSubgraph.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	// ------------------------------------------------------------------------
	// Kind registry
	// ------------------------------------------------------------------------

	struct FKindDef
	{
		FString Kind;
		FString Title;
		FString ClassPath;
		FString Plugin;
		/** Minimum 5.x minor version that ships the node. */
		int32 MinMinor = 5;
		FString Description;
		/** Subgraph preset path (biome_core kinds). */
		FString PresetGraph;
	};

	constexpr int32 EngineMinor = ENGINE_MINOR_VERSION;
	constexpr int32 EngineMajor = ENGINE_MAJOR_VERSION;

	bool EngineAtLeast(int32 Minor)
	{
		return EngineMajor > 5 || (EngineMajor == 5 && EngineMinor >= Minor);
	}

	const TArray<FKindDef>& Kinds()
	{
		static TArray<FKindDef> Defs = []()
		{
			TArray<FKindDef> K;
			K.Add({ TEXT("mesh_sampler"), TEXT("Mesh Sampler"), TEXT("/Script/PCGGeometryScriptInterop.PCGMeshSamplerSettings"), TEXT("PCGGeometryScriptInterop"), 5,
				TEXT("Sample points on a static/skeletal mesh (one per triangle/vertex or Poisson). Options: mesh, from_input, input_attribute, method, lod_type, lod_index, voxelize, voxel_size.") });
			if (EngineAtLeast(8))
			{
				K.Add({ TEXT("mesh_to_dynamic_mesh"), TEXT("Mesh To Dynamic Mesh Element"), TEXT("/Script/PCGGeometryScriptInterop.PCGMeshToDynamicMeshSettings"), TEXT("PCGGeometryScriptInterop"), 5,
					TEXT("Convert a static/skeletal mesh asset into PCG dynamic mesh data. Options: mesh, extract_materials, lod_type, lod_index.") });
			}
			else
			{
				K.Add({ TEXT("mesh_to_dynamic_mesh"), TEXT("Static Mesh To Dynamic Mesh Element"), TEXT("/Script/PCGGeometryScriptInterop.PCGStaticMeshToDynamicMeshSettings"), TEXT("PCGGeometryScriptInterop"), 5,
					TEXT("Convert a static mesh asset into PCG dynamic mesh data. Options: mesh, extract_materials, lod_type, lod_index.") });
			}
			K.Add({ TEXT("get_dynamic_mesh_data"), TEXT("Get Dynamic Mesh Data"), TEXT("/Script/PCGGeometryScriptInterop.PCGGetDynamicMeshDataSettings"), TEXT("PCGGeometryScriptInterop"), 5,
				TEXT("Read dynamic mesh data from actors (Get Actor Data selector). Options: actor_filter, actor_selection, actor_tag, actor_class, select_multiple.") });
			K.Add({ TEXT("spawn_dynamic_mesh"), TEXT("Spawn Dynamic Mesh"), TEXT("/Script/PCGGeometryScriptInterop.PCGSpawnDynamicMeshSettings"), TEXT("PCGGeometryScriptInterop"), 5,
				TEXT("Spawn a managed DynamicMeshComponent per input dynamic mesh. Options: target_actor, post_process_functions.") });
			K.Add({ TEXT("save_dynamic_mesh_to_asset"), TEXT("Save Dynamic Mesh To Asset"), TEXT("/Script/PCGGeometryScriptInterop.PCGSaveDynamicMeshToAssetSettings"), TEXT("PCGGeometryScriptInterop"), 5,
				TEXT("Write dynamic mesh data to a static mesh asset. Options: asset_name, asset_path, export_materials, open_save_dialog.") });
			K.Add({ TEXT("append_meshes_from_points"), TEXT("Append Meshes From Points"), TEXT("/Script/PCGGeometryScriptInterop.PCGAppendMeshesFromPointsSettings"), TEXT("PCGGeometryScriptInterop"), 5,
				TEXT("Append a mesh at every point transform into one dynamic mesh. Options: mode, mesh, mesh_attribute, extract_materials.") });
			K.Add({ TEXT("load_data_table"), TEXT("Load Data Table"), TEXT("/Script/PCG.PCGLoadDataTableSettings"), TEXT("PCG"), 5,
				TEXT("Load rows of a DataTable as points or attribute sets (CSV import path: CSV -> DataTable -> this node). Options: data_table, output_type, attribute_mapping.") });
			K.Add({ TEXT("load_alembic"), TEXT("Load Alembic"), TEXT("/Script/PCGExternalDataInterop.PCGLoadAlembicSettings"), TEXT("PCGExternalDataInterop"), 5,
				TEXT("Load an .abc point cache as points. Options: file, setup, scale, rotation, flip_handedness, attribute_mapping.") });
			K.Add({ TEXT("execute_python"), TEXT("Execute Python Script"), TEXT("/Script/PCGPythonInteropEditor.PCGExecutePythonScriptSettings"), TEXT("PCGPythonInterop"), 7,
				TEXT("Escape hatch: run a Python script inline or from a file during generation (editor only). Options: script, file.") });
			K.Add({ TEXT("subgraph"), TEXT("Subgraph"), TEXT("/Script/PCG.PCGSubgraphSettings"), TEXT("PCG"), 5,
				TEXT("Subgraph node. Options: graph (PCGGraph or PCGGraphInstance path).") });
			K.Add({ TEXT("biome_core"), TEXT("Subgraph"), TEXT("/Script/PCG.PCGSubgraphSettings"), TEXT("PCGBiomeCore"), 5,
				TEXT("Preset: Subgraph node bound to /PCGBiomeCore/BiomeCore (world-wide biome pipeline; reads Biome Definition/Asset/Generator data assets)."), TEXT("/PCGBiomeCore/BiomeCore.BiomeCore") });
			K.Add({ TEXT("biome_core_local"), TEXT("Subgraph"), TEXT("/Script/PCG.PCGSubgraphSettings"), TEXT("PCGBiomeCore"), 5,
				TEXT("Preset: Subgraph node bound to /PCGBiomeCore/LocalBiomeCore (component-local biome pipeline)."), TEXT("/PCGBiomeCore/LocalBiomeCore.LocalBiomeCore") });
			K.Add({ TEXT("mesh_partition_query"), TEXT("Mesh Partition Query"), TEXT("/Script/PCGMeshPartitionInterop.PCGQuerySettings"), TEXT("PCGMeshPartitionInterop"), 8,
				TEXT("Query a Mesh Partition terrain as surface data. Options: terrain, query_type (Base|Intermediate|IntermediateLayer|Final), layer, sub_priority, inclusive, channels.") });
			K.Add({ TEXT("mesh_partition_write"), TEXT("MeshPartition Write"), TEXT("/Script/PCGMeshPartitionInterop.PCGWriteSettings"), TEXT("PCGMeshPartitionInterop"), 8,
				TEXT("Spawn a managed SimpleWrite modifier that moves terrain vertices. Options: terrain, type, priority, channels, source_attribute, write_positions, destination_attribute, constrain_to_bounds.") });
			K.Add({ TEXT("projection_spawner"), TEXT("Mesh Partition Projection Instance Spawner"), TEXT("/Script/PCGMeshPartitionInterop.PCGProjectionSpawnerSettings"), TEXT("PCGMeshPartitionInterop"), 8,
				TEXT("Project dynamic meshes onto a Mesh Partition terrain as managed modifiers. Options: terrain, type, priority, blend_mode.") });
			K.Add({ TEXT("get_mesh_terrain_section_actor"), TEXT("Get Mesh Terrain Section Actor"), TEXT("/Script/PCGMeshPartitionInterop.PCGGetMeshTerrainSectionActorSettings"), TEXT("PCGMeshPartitionInterop"), 8,
				TEXT("Emit the section actor reference of Mesh Terrain section data. Options: attribute.") });
			return K;
		}();
		return Defs;
	}

	const FKindDef* FindKind(const FString& Kind)
	{
		for (const FKindDef& Def : Kinds())
		{
			if (Def.Kind.Equals(Kind, ESearchCase::IgnoreCase))
			{
				return &Def;
			}
		}
		return nullptr;
	}

	FString KindNames()
	{
		TArray<FString> Names;
		for (const FKindDef& Def : Kinds())
		{
			Names.Add(Def.Kind);
		}
		return FString::Join(Names, TEXT(", "));
	}

	bool IsPluginEnabled(const FString& PluginName)
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
		return Plugin.IsValid() && Plugin->IsEnabled();
	}

	bool IsPluginInstalled(const FString& PluginName)
	{
		return IPluginManager::Get().FindPlugin(PluginName).IsValid();
	}

	UClass* FindSettingsClass(const FString& ClassPath)
	{
		UClass* Class = FindObject<UClass>(nullptr, *ClassPath);
		if (!Class)
		{
			Class = LoadObject<UClass>(nullptr, *ClassPath);
		}
		return Class;
	}

	struct FAvailability
	{
		bool bAvailable = false;
		bool bPluginEnabled = false;
		UClass* Class = nullptr;
		FString Reason;
	};

	FAvailability CheckKind(const FKindDef& Def)
	{
		FAvailability A;
		if (!EngineAtLeast(Def.MinMinor))
		{
			A.Reason = FString::Printf(TEXT("requires UE 5.%d+ (this engine is %d.%d)"), Def.MinMinor, EngineMajor, EngineMinor);
			return A;
		}
		if (!IsPluginInstalled(Def.Plugin))
		{
			A.Reason = FString::Printf(TEXT("plugin %s is not installed in this engine"), *Def.Plugin);
			return A;
		}
		A.bPluginEnabled = IsPluginEnabled(Def.Plugin);
		if (!A.bPluginEnabled)
		{
			A.Reason = FString::Printf(TEXT("plugin %s not enabled"), *Def.Plugin);
			return A;
		}
		A.Class = FindSettingsClass(Def.ClassPath);
		if (!A.Class)
		{
			A.Reason = FString::Printf(TEXT("settings class %s not found (module not loaded?)"), *Def.ClassPath);
			return A;
		}
		if (!Def.PresetGraph.IsEmpty() && !NeoLuaAsset::Resolve<UPCGGraphInterface>(Def.PresetGraph))
		{
			A.Reason = FString::Printf(TEXT("preset graph %s not found"), *Def.PresetGraph);
			return A;
		}
		A.bAvailable = true;
		return A;
	}

	// ------------------------------------------------------------------------
	// Lua value -> ImportText conversions
	// ------------------------------------------------------------------------

	bool LuaToVectorText(const sol::object& Obj, FString& Out)
	{
		if (Obj.is<std::string>())
		{
			Out = NeoLuaStr::ToFString(Obj.as<std::string>());
			return Out.StartsWith(TEXT("("));
		}
		if (!Obj.is<sol::table>())
		{
			return false;
		}
		sol::table T = Obj.as<sol::table>();
		sol::object X = T["x"], Y = T["y"], Z = T["z"];
		if (!X.is<double>() && !Y.is<double>() && !Z.is<double>())
		{
			return false;
		}
		const double DX = X.is<double>() ? X.as<double>() : 0.0;
		const double DY = Y.is<double>() ? Y.as<double>() : 0.0;
		const double DZ = Z.is<double>() ? Z.as<double>() : 0.0;
		if (!FMath::IsFinite(DX) || !FMath::IsFinite(DY) || !FMath::IsFinite(DZ))
		{
			return false;
		}
		Out = FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"), *FString::SanitizeFloat(DX), *FString::SanitizeFloat(DY), *FString::SanitizeFloat(DZ));
		return true;
	}

	FString QuoteText(const FString& In)
	{
		return FString::Printf(TEXT("\"%s\""), *In.ReplaceCharWithEscapedChar());
	}

	/**
	 * Attribute/property selector text. Accepts full struct text "(Selection=...)",
	 * "$Position"-style property selectors, or a bare attribute name.
	 * Plain "$Position" is rejected by ImportText; the struct form is accepted.
	 */
	FString SelectorText(const FString& In)
	{
		FString S = In.TrimStartAndEnd();
		if (S.StartsWith(TEXT("(")))
		{
			return S;
		}
		if (S.StartsWith(TEXT("$")))
		{
			return FString::Printf(TEXT("(Selection=Property,PropertyName=%s)"), *QuoteText(S.Mid(1)));
		}
		return FString::Printf(TEXT("(Selection=Attribute,AttributeName=%s)"), *QuoteText(S));
	}

	bool LuaToNameArrayText(const sol::object& Obj, FString& Out)
	{
		if (Obj.is<std::string>())
		{
			Out = NeoLuaStr::ToFString(Obj.as<std::string>());
			if (!Out.StartsWith(TEXT("(")))
			{
				Out = FString::Printf(TEXT("(%s)"), *QuoteText(Out));
			}
			return true;
		}
		if (!Obj.is<sol::table>())
		{
			return false;
		}
		TArray<FString> Items;
		sol::table Table = Obj.as<sol::table>();
		for (auto& kv : Table)
		{
			if (!kv.second.is<std::string>())
			{
				return false;
			}
			Items.Add(QuoteText(NeoLuaStr::ToFString(kv.second.as<std::string>())));
		}
		Out = FString::Printf(TEXT("(%s)"), *FString::Join(Items, TEXT(",")));
		return true;
	}

	/** { Column = "$Position", Other = "Attr" } -> (("Column",(Selection=...)),("Other",(...))) */
	bool LuaToSelectorMapText(const sol::object& Obj, FString& Out)
	{
		if (!Obj.is<sol::table>())
		{
			return false;
		}
		TArray<FString> Entries;
		sol::table Table = Obj.as<sol::table>();
		for (auto& kv : Table)
		{
			if (!kv.first.is<std::string>() || !kv.second.is<std::string>())
			{
				return false;
			}
			Entries.Add(FString::Printf(TEXT("(%s,%s)"),
				*QuoteText(NeoLuaStr::ToFString(kv.first.as<std::string>())),
				*SelectorText(NeoLuaStr::ToFString(kv.second.as<std::string>()))));
		}
		Out = FString::Printf(TEXT("(%s)"), *FString::Join(Entries, TEXT(",")));
		return true;
	}

	bool LuaScalarToText(const sol::object& Obj, FString& Out)
	{
		if (Obj.is<std::string>())
		{
			Out = NeoLuaStr::ToFString(Obj.as<std::string>());
			return true;
		}
		if (Obj.is<bool>())
		{
			Out = Obj.as<bool>() ? TEXT("True") : TEXT("False");
			return true;
		}
		if (Obj.is<double>())
		{
			const double V = Obj.as<double>();
			if (!FMath::IsFinite(V))
			{
				return false;
			}
			Out = FMath::IsNearlyEqual(V, FMath::RoundToDouble(V)) ? FString::Printf(TEXT("%lld"), static_cast<int64>(V)) : FString::SanitizeFloat(V);
			return true;
		}
		if (Obj.is<sol::table>())
		{
			return LuaToVectorText(Obj, Out);
		}
		return false;
	}

	FString EnumValueNames(const FProperty* P)
	{
		const UEnum* Enum = nullptr;
		if (const FEnumProperty* EP = CastField<FEnumProperty>(P))
		{
			Enum = EP->GetEnum();
		}
		else if (const FByteProperty* BP = CastField<FByteProperty>(P))
		{
			Enum = BP->Enum;
		}
		if (!Enum)
		{
			return FString();
		}
		TArray<FString> Names;
		for (int32 i = 0; i < Enum->NumEnums() - 1; ++i)
		{
#if WITH_EDITORONLY_DATA
			if (Enum->HasMetaData(TEXT("Hidden"), i))
			{
				continue;
			}
#endif
			Names.Add(Enum->GetNameStringByIndex(i));
		}
		return FString::Join(Names, TEXT("|"));
	}

	// ------------------------------------------------------------------------
	// Option staging
	// ------------------------------------------------------------------------

	struct FStagedEdit
	{
		FString Property;
		FString Text;
	};

	struct FStagedNode
	{
		TArray<FStagedEdit> Edits;
		UPCGGraphInterface* Subgraph = nullptr;
		FString Title;
		FString Comment;
		sol::optional<bool> Enabled;
		double X = 0.0;
		double Y = 0.0;
		FString FromHandle;
		FString FromPin;
	};

	enum class EOpt : uint8
	{
		Scalar,      // bool / number / string / vector table, imported as-is
		Enum,        // string name validated by the probe (valid names listed on failure)
		Vector,      // {x,y,z}
		SoftAsset,   // asset path (existence validated)
		SoftActor,   // actor path or label (existence validated)
		Selector,    // attribute/property selector
		NameArray,   // {"A","B"}
		SelectorMap, // {Column="$Position"}
		FilePath,    // FFilePath struct
	};

	struct FOptionSpec
	{
		const TCHAR* Key;
		const TCHAR* Property;
		EOpt Type;
	};

	/** Engine-private inline properties (UPROPERTY() without an edit specifier) that the node's own details UI writes directly. */
	bool IsUnexposedStagedProperty(const UClass* Class, const FString& Property)
	{
		return Property == TEXT("InlineScript") && Class && Class->GetName().Contains(TEXT("PCGExecutePythonScript"));
	}

	/** Writes one staged edit to Owner: the exposure-checked path for ordinary properties, a direct string write for the allow-listed private ones. */
	bool WriteStagedEdit(FProperty* P, UObject* Owner, const FStagedEdit& Edit, FString& OutError)
	{
		void* Value = P->ContainerPtrToValuePtr<void>(Owner);
		if (IsUnexposedStagedProperty(Owner->GetClass(), Edit.Property))
		{
			// PCGExecutePythonScript.h:97-99 keeps InlineScript as a private UPROPERTY() edited by its
			// custom details panel; PropertyAccessUtil refuses it (AccessProtected), so the string is written directly.
			if (FStrProperty* SP = CastField<FStrProperty>(P))
			{
				SP->SetPropertyValue(Value, Edit.Text);
				return true;
			}
			OutError = FString::Printf(TEXT("%s is not a string property on this engine version"), *Edit.Property);
			return false;
		}
		return NeoLuaProperty::SetPropertyValueFromStringSafe(P, Value, Owner, Edit.Text, OutError);
	}

	void AddEdit(FStagedNode& Staged, const FString& Property, const FString& Text)
	{
		for (FStagedEdit& E : Staged.Edits)
		{
			if (E.Property == Property)
			{
				E.Text = Text;
				return;
			}
		}
		Staged.Edits.Add({ Property, Text });
	}

	bool ConvertOption(const FOptionSpec& Spec, const sol::object& Value, FString& OutText, FString& OutError)
	{
		switch (Spec.Type)
		{
		case EOpt::Vector:
			if (!LuaToVectorText(Value, OutText)) { OutError = FString::Printf(TEXT("'%s' expects {x=,y=,z=}"), Spec.Key); return false; }
			return true;
		case EOpt::SoftAsset:
		{
			if (!Value.is<std::string>()) { OutError = FString::Printf(TEXT("'%s' expects an asset path"), Spec.Key); return false; }
			const FString Path = NeoLuaStr::ToFString(Value.as<std::string>());
			UObject* Asset = NeoLuaAsset::Resolve<UObject>(Path);
			if (!Asset) { OutError = FString::Printf(TEXT("'%s': asset not found: %s"), Spec.Key, *Path); return false; }
			OutText = Asset->GetPathName();
			return true;
		}
		case EOpt::SoftActor:
		{
			if (!Value.is<std::string>()) { OutError = FString::Printf(TEXT("'%s' expects an actor path or label"), Spec.Key); return false; }
			const FString Id = NeoLuaStr::ToFString(Value.as<std::string>());
			AActor* Actor = FindObject<AActor>(nullptr, *Id);
			if (!Actor && GEditor && GEditor->GetEditorWorldContext().World())
			{
				Actor = NeoLuaActor::FindByNameOrLabel(GEditor->GetEditorWorldContext().World(), Id);
			}
			if (!Actor) { OutError = FString::Printf(TEXT("'%s': actor not found: %s"), Spec.Key, *Id); return false; }
			OutText = Actor->GetPathName();
			return true;
		}
		case EOpt::Selector:
			if (!Value.is<std::string>()) { OutError = FString::Printf(TEXT("'%s' expects a selector string ($Position, AttributeName or (Selection=...))"), Spec.Key); return false; }
			OutText = SelectorText(NeoLuaStr::ToFString(Value.as<std::string>()));
			return true;
		case EOpt::NameArray:
			if (!LuaToNameArrayText(Value, OutText)) { OutError = FString::Printf(TEXT("'%s' expects a list of names"), Spec.Key); return false; }
			return true;
		case EOpt::SelectorMap:
			if (!LuaToSelectorMapText(Value, OutText)) { OutError = FString::Printf(TEXT("'%s' expects { Column = \"$Position\" | \"AttributeName\" }"), Spec.Key); return false; }
			return true;
		case EOpt::FilePath:
			if (!Value.is<std::string>()) { OutError = FString::Printf(TEXT("'%s' expects a file path"), Spec.Key); return false; }
			OutText = FString::Printf(TEXT("(FilePath=%s)"), *QuoteText(NeoLuaStr::ToFString(Value.as<std::string>())));
			return true;
		case EOpt::Enum:
			if (!Value.is<std::string>()) { OutError = FString::Printf(TEXT("'%s' expects an enum name"), Spec.Key); return false; }
			OutText = NeoLuaStr::ToFString(Value.as<std::string>());
			return true;
		case EOpt::Scalar:
		default:
			if (!LuaScalarToText(Value, OutText)) { OutError = FString::Printf(TEXT("'%s' expects a boolean, finite number, string or {x,y,z}"), Spec.Key); return false; }
			return true;
		}
	}

	/** Property name for the mesh reference: 5.8 renamed StaticMesh -> Mesh (PCGMeshSampler.h:180 UE_DEPRECATED(5.8)). */
	FString MeshPropertyName(UClass* Class)
	{
		if (NeoLuaProperty::FindPropertyByName(Class, TEXT("Mesh")))
		{
			return TEXT("Mesh");
		}
		return TEXT("StaticMesh");
	}

	const TSet<FString>& ReservedKeys()
	{
		static TSet<FString> Keys = { TEXT("type"), TEXT("x"), TEXT("y"), TEXT("from_handle"), TEXT("from_pin"), TEXT("title"), TEXT("comment"), TEXT("enabled") };
		return Keys;
	}

	/** Reads a terrain actor's definition layer names through reflection (no MeshPartition link). */
	bool ReadTerrainLayers(AActor* Terrain, TArray<FString>& OutLayers, FString& OutError)
	{
		if (!Terrain)
		{
			OutError = TEXT("terrain actor required");
			return false;
		}
		UClass* MeshPartitionClass = FindObject<UClass>(nullptr, TEXT("/Script/MeshPartition.MeshPartition"));
		if (!MeshPartitionClass)
		{
			OutError = TEXT("the MeshPartition plugin is not loaded (UE 5.8+ with MeshPartition enabled)");
			return false;
		}
		if (!Terrain->GetClass()->IsChildOf(MeshPartitionClass))
		{
			OutError = FString::Printf(TEXT("%s is a %s, not a Mesh Partition terrain"), *Terrain->GetActorLabel(), *Terrain->GetClass()->GetName());
			return false;
		}
		const FObjectPropertyBase* DefProp = CastField<FObjectPropertyBase>(Terrain->GetClass()->FindPropertyByName(TEXT("MegaMeshDefinition")));
		UObject* Definition = DefProp ? DefProp->GetObjectPropertyValue_InContainer(Terrain) : nullptr;
		if (!Definition)
		{
			OutError = FString::Printf(TEXT("%s has no Mesh Partition definition"), *Terrain->GetActorLabel());
			return false;
		}
		const FArrayProperty* Layers = CastField<FArrayProperty>(Definition->GetClass()->FindPropertyByName(TEXT("ModifierTypePriorities")));
		const FNameProperty* Inner = Layers ? CastField<FNameProperty>(Layers->Inner) : nullptr;
		if (!Layers || !Inner)
		{
			OutError = TEXT("definition has no ModifierTypePriorities (engine contract changed)");
			return false;
		}
		FScriptArrayHelper Helper(Layers, Layers->ContainerPtrToValuePtr<void>(Definition));
		for (int32 i = 0; i < Helper.Num(); ++i)
		{
			OutLayers.Add(Inner->GetPropertyValue(Helper.GetRawPtr(i)).ToString());
		}
		return true;
	}

	AActor* ResolveActor(const FString& Id)
	{
		if (Id.IsEmpty())
		{
			return nullptr;
		}
		if (AActor* Direct = FindObject<AActor>(nullptr, *Id))
		{
			return Direct;
		}
		if (GEditor && GEditor->GetEditorWorldContext().World())
		{
			return NeoLuaActor::FindByNameOrLabel(GEditor->GetEditorWorldContext().World(), Id);
		}
		return nullptr;
	}

	/**
	 * Translates the typed options of one kind into reflected edits. Unknown keys that name a
	 * reflected property on the settings class pass through (same as configure("node")); anything
	 * else refuses the whole call.
	 */
	bool StageKindOptions(const FKindDef& Def, UClass* Class, const sol::table& Params, FStagedNode& Staged, FString& OutError)
	{
		TSet<FString> Consumed;
		auto Get = [&Params, &Consumed](const TCHAR* Key) -> sol::object
		{
			sol::object O = Params[TCHAR_TO_UTF8(Key)];
			if (O.valid() && !O.is<sol::lua_nil_t>())
			{
				Consumed.Add(Key);
				return O;
			}
			return sol::object();
		};
		auto Has = [](const sol::object& O) { return O.valid() && !O.is<sol::lua_nil_t>(); };
		auto Apply = [&](const FOptionSpec& Spec) -> bool
		{
			sol::object V = Get(Spec.Key);
			if (!Has(V))
			{
				return true;
			}
			FString Text;
			if (!ConvertOption(Spec, V, Text, OutError))
			{
				return false;
			}
			AddEdit(Staged, Spec.Property, Text);
			return true;
		};

		const FString MeshProp = MeshPropertyName(Class);
		const FString K = Def.Kind;

		if (K == TEXT("mesh_sampler"))
		{
			const FOptionSpec Specs[] = {
				{ TEXT("mesh"), *MeshProp, EOpt::SoftAsset },
				{ TEXT("from_input"), TEXT("bExtractMeshFromInput"), EOpt::Scalar },
				{ TEXT("input_attribute"), TEXT("InputSource"), EOpt::Selector },
				{ TEXT("method"), TEXT("SamplingMethod"), EOpt::Enum },
				{ TEXT("lod_type"), TEXT("RequestedLODType"), EOpt::Enum },
				{ TEXT("lod_index"), TEXT("RequestedLODIndex"), EOpt::Scalar },
				{ TEXT("voxelize"), TEXT("bVoxelize"), EOpt::Scalar },
				{ TEXT("voxel_size"), TEXT("VoxelSize"), EOpt::Scalar },
			};
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}
		else if (K == TEXT("mesh_to_dynamic_mesh"))
		{
			const FOptionSpec Specs[] = {
				{ TEXT("mesh"), *MeshProp, EOpt::SoftAsset },
				{ TEXT("extract_materials"), TEXT("bExtractMaterials"), EOpt::Scalar },
				{ TEXT("lod_type"), TEXT("RequestedLODType"), EOpt::Enum },
				{ TEXT("lod_index"), TEXT("RequestedLODIndex"), EOpt::Scalar },
			};
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}
		else if (K == TEXT("get_dynamic_mesh_data"))
		{
			// FPCGActorSelectorSettings (PCGActorSelector.h:218-267) composed as struct text; only given keys are written.
			TArray<FString> Fields;
			if (sol::object V = Get(TEXT("actor_filter")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'actor_filter' expects an EPCGActorFilter name (Self|Parent|Root|AllWorldActors|Original)"); return false; }
				Fields.Add(FString::Printf(TEXT("ActorFilter=%s"), *NeoLuaStr::ToFString(V.as<std::string>())));
			}
			if (sol::object V = Get(TEXT("actor_selection")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'actor_selection' expects an EPCGActorSelection name (ByTag|ByClass|ByName|ByPath|Unknown)"); return false; }
				Fields.Add(FString::Printf(TEXT("ActorSelection=%s"), *NeoLuaStr::ToFString(V.as<std::string>())));
			}
			if (sol::object V = Get(TEXT("actor_tag")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'actor_tag' expects a tag name"); return false; }
				Fields.Add(FString::Printf(TEXT("ActorSelectionTag=%s"), *QuoteText(NeoLuaStr::ToFString(V.as<std::string>()))));
			}
			if (sol::object V = Get(TEXT("actor_class")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'actor_class' expects a class path"); return false; }
				const FString ClassPath = NeoLuaStr::ToFString(V.as<std::string>());
				UClass* ActorClass = FindObject<UClass>(nullptr, *ClassPath);
				if (!ActorClass) { ActorClass = LoadObject<UClass>(nullptr, *ClassPath); }
				if (!ActorClass || !ActorClass->IsChildOf(AActor::StaticClass())) { OutError = FString::Printf(TEXT("'actor_class': not an actor class: %s"), *ClassPath); return false; }
				Fields.Add(FString::Printf(TEXT("ActorSelectionClass=%s"), *QuoteText(ActorClass->GetPathName())));
			}
			if (sol::object V = Get(TEXT("select_multiple")); Has(V))
			{
				if (!V.is<bool>()) { OutError = TEXT("'select_multiple' expects a boolean"); return false; }
				Fields.Add(FString::Printf(TEXT("bSelectMultiple=%s"), V.as<bool>() ? TEXT("True") : TEXT("False")));
			}
			if (Fields.Num() > 0)
			{
				AddEdit(Staged, TEXT("ActorSelector"), FString::Printf(TEXT("(%s)"), *FString::Join(Fields, TEXT(","))));
			}
		}
		else if (K == TEXT("spawn_dynamic_mesh"))
		{
			const FOptionSpec Specs[] = {
				{ TEXT("target_actor"), TEXT("TargetActor"), EOpt::SoftActor },
				{ TEXT("post_process_functions"), TEXT("PostProcessFunctionNames"), EOpt::NameArray },
			};
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}
		else if (K == TEXT("save_dynamic_mesh_to_asset"))
		{
			// FPCGAssetExporterParameters (PCGAssetExporter.h:21-33): bOpenSaveDialog, AssetName, AssetPath, bSaveOnExportEnded.
			TArray<FString> Fields;
			if (sol::object V = Get(TEXT("asset_name")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'asset_name' expects a string"); return false; }
				Fields.Add(FString::Printf(TEXT("AssetName=%s"), *QuoteText(NeoLuaStr::ToFString(V.as<std::string>()))));
			}
			if (sol::object V = Get(TEXT("asset_path")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'asset_path' expects a /Game/... folder"); return false; }
				const FString P = NeoLuaStr::ToFString(V.as<std::string>());
				if (!P.StartsWith(TEXT("/"))) { OutError = TEXT("'asset_path' must be a package folder such as /Game/Generated"); return false; }
				Fields.Add(FString::Printf(TEXT("AssetPath=%s"), *QuoteText(P)));
			}
			if (sol::object V = Get(TEXT("open_save_dialog")); Has(V))
			{
				if (!V.is<bool>()) { OutError = TEXT("'open_save_dialog' expects a boolean"); return false; }
				Fields.Add(FString::Printf(TEXT("bOpenSaveDialog=%s"), V.as<bool>() ? TEXT("True") : TEXT("False")));
			}
			else if (Fields.Num() > 0)
			{
				// Headless default: never block generation on the engine's save dialog.
				Fields.Add(TEXT("bOpenSaveDialog=False"));
			}
			if (Fields.Num() > 0)
			{
				AddEdit(Staged, TEXT("ExportParams"), FString::Printf(TEXT("(%s)"), *FString::Join(Fields, TEXT(","))));
			}
			const FOptionSpec Specs[] = { { TEXT("export_materials"), TEXT("bExportMaterialsFromDynamicMesh"), EOpt::Scalar } };
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}
		else if (K == TEXT("append_meshes_from_points"))
		{
			const FOptionSpec Specs[] = {
				{ TEXT("mode"), TEXT("Mode"), EOpt::Enum },
				{ TEXT("mesh"), *MeshProp, EOpt::SoftAsset },
				{ TEXT("mesh_attribute"), TEXT("MeshAttribute"), EOpt::Selector },
				{ TEXT("extract_materials"), TEXT("bExtractMaterials"), EOpt::Scalar },
			};
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}
		else if (K == TEXT("load_data_table"))
		{
			const FOptionSpec Specs[] = {
				{ TEXT("data_table"), TEXT("DataTable"), EOpt::SoftAsset },
				{ TEXT("output_type"), TEXT("OutputType"), EOpt::Enum },
				{ TEXT("attribute_mapping"), TEXT("AttributeMapping"), EOpt::SelectorMap },
				{ TEXT("synchronous"), TEXT("bSynchronousLoad"), EOpt::Scalar },
			};
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}
		else if (K == TEXT("load_alembic"))
		{
			const FOptionSpec Specs[] = {
				{ TEXT("file"), TEXT("AlembicFilePath"), EOpt::FilePath },
				{ TEXT("setup"), TEXT("Setup"), EOpt::Enum },
				{ TEXT("scale"), TEXT("ConversionScale"), EOpt::Vector },
				{ TEXT("rotation"), TEXT("ConversionRotation"), EOpt::Vector },
				{ TEXT("flip_handedness"), TEXT("bConversionFlipHandedness"), EOpt::Scalar },
				{ TEXT("attribute_mapping"), TEXT("AttributeMapping"), EOpt::SelectorMap },
			};
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}
		else if (K == TEXT("execute_python"))
		{
			sol::object Script = Get(TEXT("script"));
			sol::object File = Get(TEXT("file"));
			if (Has(Script) && Has(File)) { OutError = TEXT("pass either 'script' (inline) or 'file', not both"); return false; }
			if (Has(Script))
			{
				if (!Script.is<std::string>()) { OutError = TEXT("'script' expects Python source text"); return false; }
				AddEdit(Staged, TEXT("ScriptInputMethod"), TEXT("Input"));
				AddEdit(Staged, TEXT("InlineScript"), NeoLuaStr::ToFString(Script.as<std::string>()));
			}
			if (Has(File))
			{
				if (!File.is<std::string>()) { OutError = TEXT("'file' expects a .py path"); return false; }
				AddEdit(Staged, TEXT("ScriptInputMethod"), TEXT("File"));
				AddEdit(Staged, TEXT("ScriptPath"), FString::Printf(TEXT("(FilePath=%s)"), *QuoteText(NeoLuaStr::ToFString(File.as<std::string>()))));
			}
		}
		else if (K == TEXT("subgraph") || K == TEXT("biome_core") || K == TEXT("biome_core_local"))
		{
			FString GraphPath = Def.PresetGraph;
			if (sol::object V = Get(TEXT("graph")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'graph' expects a PCGGraph/PCGGraphInstance asset path"); return false; }
				GraphPath = NeoLuaStr::ToFString(V.as<std::string>());
			}
			if (GraphPath.IsEmpty()) { OutError = TEXT("'graph' is required for a subgraph node"); return false; }
			Staged.Subgraph = NeoLuaAsset::Resolve<UPCGGraphInterface>(GraphPath);
			if (!Staged.Subgraph) { OutError = FString::Printf(TEXT("subgraph not found: %s"), *GraphPath); return false; }
		}
		else if (K == TEXT("mesh_partition_query"))
		{
			// MeshPartition::FPCGQueryParams (PCGMeshPartitionData.h:20-93) composed as struct text on QueryParams.
			TArray<FString> Fields;
			AActor* Terrain = nullptr;
			if (sol::object V = Get(TEXT("terrain")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'terrain' expects a Mesh Partition actor path or label"); return false; }
				Terrain = ResolveActor(NeoLuaStr::ToFString(V.as<std::string>()));
				if (!Terrain) { OutError = FString::Printf(TEXT("terrain actor not found: %s"), *NeoLuaStr::ToFString(V.as<std::string>())); return false; }
				Fields.Add(FString::Printf(TEXT("MegaMeshOverride=%s"), *QuoteText(Terrain->GetPathName())));
			}
			if (sol::object V = Get(TEXT("query_type")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'query_type' expects Base|Intermediate|IntermediateLayer|Final"); return false; }
				Fields.Add(FString::Printf(TEXT("QueryType=%s"), *NeoLuaStr::ToFString(V.as<std::string>())));
			}
			if (sol::object V = Get(TEXT("layer")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'layer' expects a modifier layer name from the terrain definition"); return false; }
				const FString Layer = NeoLuaStr::ToFString(V.as<std::string>());
				if (Terrain)
				{
					TArray<FString> Layers; FString LayerError;
					if (!ReadTerrainLayers(Terrain, Layers, LayerError)) { OutError = LayerError; return false; }
					if (!Layers.Contains(Layer)) { OutError = FString::Printf(TEXT("layer '%s' is not in the terrain definition's ModifierTypePriorities (%s)"), *Layer, *FString::Join(Layers, TEXT(", "))); return false; }
				}
				Fields.Add(FString::Printf(TEXT("LayerName=%s"), *QuoteText(Layer)));
			}
			if (sol::object V = Get(TEXT("sub_priority")); Has(V))
			{
				if (!V.is<double>() || !FMath::IsFinite(V.as<double>())) { OutError = TEXT("'sub_priority' expects a finite number"); return false; }
				Fields.Add(FString::Printf(TEXT("SubPriority=%s"), *FString::SanitizeFloat(V.as<double>())));
			}
			if (sol::object V = Get(TEXT("inclusive")); Has(V))
			{
				if (!V.is<bool>()) { OutError = TEXT("'inclusive' expects a boolean"); return false; }
				Fields.Add(FString::Printf(TEXT("bInclusive=%s"), V.as<bool>() ? TEXT("True") : TEXT("False")));
			}
			if (sol::object V = Get(TEXT("channels")); Has(V))
			{
				FString Text;
				if (!LuaToNameArrayText(V, Text)) { OutError = TEXT("'channels' expects a list of channel names"); return false; }
				Fields.Add(FString::Printf(TEXT("Channels=%s"), *Text));
			}
			if (Fields.Num() > 0)
			{
				AddEdit(Staged, TEXT("QueryParams"), FString::Printf(TEXT("(%s)"), *FString::Join(Fields, TEXT(","))));
			}
		}
		else if (K == TEXT("mesh_partition_write"))
		{
			AActor* Terrain = nullptr;
			if (sol::object V = Get(TEXT("terrain")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'terrain' expects a Mesh Partition actor path or label"); return false; }
				Terrain = ResolveActor(NeoLuaStr::ToFString(V.as<std::string>()));
				if (!Terrain) { OutError = FString::Printf(TEXT("terrain actor not found: %s"), *NeoLuaStr::ToFString(V.as<std::string>())); return false; }
				AddEdit(Staged, TEXT("AffectedMegaMesh"), Terrain->GetPathName());
			}
			if (sol::object V = Get(TEXT("type")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'type' expects a modifier layer name (default SimpleWrite)"); return false; }
				const FString Layer = NeoLuaStr::ToFString(V.as<std::string>());
				if (Terrain)
				{
					TArray<FString> Layers; FString LayerError;
					if (!ReadTerrainLayers(Terrain, Layers, LayerError)) { OutError = LayerError; return false; }
					if (!Layers.Contains(Layer)) { OutError = FString::Printf(TEXT("type '%s' is not in the terrain definition's ModifierTypePriorities (%s)"), *Layer, *FString::Join(Layers, TEXT(", "))); return false; }
				}
				AddEdit(Staged, TEXT("Type"), Layer);
			}
			const FOptionSpec Specs[] = {
				{ TEXT("priority"), TEXT("Priority"), EOpt::Scalar },
				{ TEXT("channels"), TEXT("Channels"), EOpt::NameArray },
				{ TEXT("source_attribute"), TEXT("SourcePositionsAttribute"), EOpt::Scalar },
				{ TEXT("write_positions"), TEXT("bWritePositions"), EOpt::Scalar },
				{ TEXT("constrain_to_bounds"), TEXT("bConstrainToBounds"), EOpt::Scalar },
			};
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
			if (sol::object V = Get(TEXT("destination_attribute")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'destination_attribute' expects an attribute name"); return false; }
				AddEdit(Staged, TEXT("bDestinationPositionIsAttribute"), TEXT("True"));
				AddEdit(Staged, TEXT("DestinationPositionsAttribute"), NeoLuaStr::ToFString(V.as<std::string>()));
			}
		}
		else if (K == TEXT("projection_spawner"))
		{
			if (sol::object V = Get(TEXT("terrain")); Has(V))
			{
				if (!V.is<std::string>()) { OutError = TEXT("'terrain' expects a Mesh Partition actor path or label"); return false; }
				AActor* Terrain = ResolveActor(NeoLuaStr::ToFString(V.as<std::string>()));
				if (!Terrain) { OutError = FString::Printf(TEXT("terrain actor not found: %s"), *NeoLuaStr::ToFString(V.as<std::string>())); return false; }
				AddEdit(Staged, TEXT("AffectedMegaMesh"), Terrain->GetPathName());
			}
			const FOptionSpec Specs[] = {
				{ TEXT("type"), TEXT("Type"), EOpt::Scalar },
				{ TEXT("priority"), TEXT("Priority"), EOpt::Scalar },
				{ TEXT("blend_mode"), TEXT("BlendMode"), EOpt::Enum },
			};
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}
		else if (K == TEXT("get_mesh_terrain_section_actor"))
		{
			const FOptionSpec Specs[] = { { TEXT("attribute"), TEXT("OutputAttributeName"), EOpt::Scalar } };
			for (const FOptionSpec& S : Specs) { if (!Apply(S)) return false; }
		}

		// Node-level keys and reflected passthrough for everything else.
		for (auto& kv : Params)
		{
			if (!kv.first.is<std::string>())
			{
				continue;
			}
			const FString Key = NeoLuaStr::ToFString(kv.first.as<std::string>());
			if (Consumed.Contains(Key) || ReservedKeys().Contains(Key))
			{
				continue;
			}
			if (FProperty* P = NeoLuaProperty::FindPropertyByName(Class, Key))
			{
				FString Text;
				if (!LuaScalarToText(kv.second, Text))
				{
					OutError = FString::Printf(TEXT("property '%s' expects a boolean, finite number, string or {x,y,z}"), *P->GetName());
					return false;
				}
				AddEdit(Staged, P->GetName(), Text);
				continue;
			}
			OutError = FString::Printf(TEXT("unknown option '%s' for kind '%s'. %s Reflected settings properties are also accepted by exact name (see list(\"nodes\")[i].properties)."), *Key, *Def.Kind, *Def.Description);
			return false;
		}

		if (sol::object V = Params["title"]; V.valid() && !V.is<sol::lua_nil_t>())
		{
			if (!V.is<std::string>()) { OutError = TEXT("'title' expects a string"); return false; }
			Staged.Title = NeoLuaStr::ToFString(V.as<std::string>());
		}
		if (sol::object V = Params["comment"]; V.valid() && !V.is<sol::lua_nil_t>())
		{
			if (!V.is<std::string>()) { OutError = TEXT("'comment' expects a string"); return false; }
			Staged.Comment = NeoLuaStr::ToFString(V.as<std::string>());
		}
		if (sol::object V = Params["enabled"]; V.valid() && !V.is<sol::lua_nil_t>())
		{
			if (!V.is<bool>()) { OutError = TEXT("'enabled' expects a boolean"); return false; }
			Staged.Enabled = V.as<bool>();
		}
		Staged.X = Params.get_or("x", 0.0);
		Staged.Y = Params.get_or("y", 0.0);
		Staged.FromHandle = NeoLuaStr::ToFString(Params.get_or<std::string>("from_handle", ""));
		Staged.FromPin = NeoLuaStr::ToFString(Params.get_or<std::string>("from_pin", ""));
		return true;
	}

	/** Validates every staged edit on a transient instance of the settings class (validate before mutate). */
	bool ValidateOnProbe(UClass* Class, const FStagedNode& Staged, FString& OutError)
	{
		UObject* Probe = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient);
		if (!Probe)
		{
			OutError = FString::Printf(TEXT("could not instantiate %s for validation"), *Class->GetName());
			return false;
		}
		for (const FStagedEdit& Edit : Staged.Edits)
		{
			FProperty* P = NeoLuaProperty::FindPropertyByName(Class, Edit.Property);
			if (!P)
			{
				OutError = FString::Printf(TEXT("%s has no property '%s' on this engine version"), *Class->GetName(), *Edit.Property);
				return false;
			}
			FString ImportError;
			if (!WriteStagedEdit(P, Probe, Edit, ImportError))
			{
				const FString Valid = EnumValueNames(P);
				OutError = FString::Printf(TEXT("invalid value for %s: %s%s"), *Edit.Property, *ImportError,
					Valid.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (valid: %s)"), *Valid));
				return false;
			}
		}
		if (Staged.Subgraph && !Class->IsChildOf(UPCGBaseSubgraphSettings::StaticClass()))
		{
			OutError = FString::Printf(TEXT("%s is not a subgraph settings class"), *Class->GetName());
			return false;
		}
		Probe->MarkAsGarbage();
		return true;
	}

	/** Writes staged edits to the real node under the caller's transaction. */
	int32 ApplyStaged(UPCGGraph* Graph, UPCGNode* Node, UPCGSettings* Settings, const FStagedNode& Staged, FLuaSessionData& Session, const TCHAR* Verb)
	{
		int32 Applied = 0;
		Node->Modify();
		if (Settings)
		{
			Settings->Modify();
			for (const FStagedEdit& Edit : Staged.Edits)
			{
				FProperty* P = NeoLuaProperty::FindPropertyByName(Settings->GetClass(), Edit.Property);
				FString Error;
				if (P && WriteStagedEdit(P, Settings, Edit, Error))
				{
#if WITH_EDITOR
					FPropertyChangedEvent Event(P);
					// UPCGSettings redeclares PostEditChangeProperty as protected (PCGSettings.h:517/541);
					// dispatch through the public UObject declaration, same as SetPropertyByReflection in LuaBinding_PCG.cpp.
					static_cast<UObject*>(Settings)->PostEditChangeProperty(Event);
#endif
					++Applied;
				}
				else
				{
					Session.Log(FString::Printf(TEXT("[WARN] %s -> %s.%s rejected after validation: %s"), Verb, *Settings->GetClass()->GetName(), *Edit.Property, *Error));
				}
			}
			if (Staged.Subgraph)
			{
				if (UPCGBaseSubgraphSettings* Sub = Cast<UPCGBaseSubgraphSettings>(Settings))
				{
					Sub->SetSubgraph(Staged.Subgraph);
					++Applied;
				}
			}
			if (Staged.Enabled.has_value())
			{
				Settings->SetEnabled(Staged.Enabled.value());
				++Applied;
			}
		}
#if WITH_EDITOR
		if (!Staged.Title.IsEmpty())
		{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
			Node->SetNodeTitle(FName(*Staged.Title));
#else
			Node->NodeTitle = FName(*Staged.Title);
#endif
			++Applied;
		}
#endif
#if WITH_EDITORONLY_DATA
		if (!Staged.Comment.IsEmpty())
		{
			Node->NodeComment = Staged.Comment;
			++Applied;
		}
#endif
#if WITH_EDITOR
		Graph->ForceNotificationForEditor(EPCGChangeType::Settings);
#endif
		Graph->MarkPackageDirty();
		return Applied;
	}

	/**
	 * Asset path handed to add_node for node spawns from this handle. Normally the handle's own
	 * `path`; a handle built on an embedded graph (the vegetation handle's inner
	 * <asset>:ProceduralVegetationGraph) sets `add_node_path` to its OWNING asset so the spawn
	 * goes through that asset's registered capability resolver instead of letting the core open a
	 * plain PCG editor on a subobject that is not an asset.
	 */
	FString SpawnAssetPath(const sol::table& Self)
	{
		const std::string Override = Self.get_or<std::string>("add_node_path", "");
		if (!Override.empty())
		{
			return NeoLuaStr::ToFString(Override);
		}
		return NeoLuaStr::ToFString(Self.get_or<std::string>("path", ""));
	}

	sol::table SpawnResultToTable(sol::state_view& Lua, const NSAIPCGNodeSpawn::FSpawnResult& R, const FString& Kind)
	{
		sol::table T = Lua.create_table();
		T["handle"] = TCHAR_TO_UTF8(*R.Handle);
		T["index"] = R.Index;
		T["title"] = TCHAR_TO_UTF8(*R.Title);
		T["class"] = R.Settings ? TCHAR_TO_UTF8(*R.Settings->GetClass()->GetName()) : "";
		T["node_path"] = R.Node ? TCHAR_TO_UTF8(*R.Node->GetPathName()) : "";
		T["via_schema"] = R.bViaSchema;
		T["kind"] = TCHAR_TO_UTF8(*Kind);
		return T;
	}

	sol::table KindToTable(sol::state_view& Lua, const FKindDef& Def, const FAvailability& A)
	{
		sol::table T = Lua.create_table();
		T["kind"] = TCHAR_TO_UTF8(*Def.Kind);
		T["title"] = TCHAR_TO_UTF8(*Def.Title);
		T["class_path"] = TCHAR_TO_UTF8(*Def.ClassPath);
		T["plugin"] = TCHAR_TO_UTF8(*Def.Plugin);
		T["min_version"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("5.%d"), Def.MinMinor));
		T["available"] = A.bAvailable;
		T["plugin_enabled"] = A.bPluginEnabled;
		T["reason"] = TCHAR_TO_UTF8(*A.Reason);
		T["description"] = TCHAR_TO_UTF8(*Def.Description);
		if (!Def.PresetGraph.IsEmpty())
		{
			T["preset_graph"] = TCHAR_TO_UTF8(*Def.PresetGraph);
		}
		return T;
	}

	sol::table SupportTable(sol::state_view& Lua)
	{
		sol::table T = Lua.create_table();
		const bool bGeometry = IsPluginEnabled(TEXT("PCGGeometryScriptInterop"));
		const bool bBiome = IsPluginEnabled(TEXT("PCGBiomeCore"));
		const bool bExternal = IsPluginEnabled(TEXT("PCGExternalDataInterop"));
		const bool bPython = EngineAtLeast(7) && IsPluginEnabled(TEXT("PCGPythonInterop"));
		const bool bMeshPartition = EngineAtLeast(8) && IsPluginEnabled(TEXT("PCGMeshPartitionInterop"));
		const bool bAny = bGeometry || bBiome || bExternal || bPython || bMeshPartition;
		T["ok"] = true;
		T["available"] = bAny;
		T["plugin_enabled"] = bAny;
		T["engine_version"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("%d.%d"), EngineMajor, EngineMinor));
		T["reason"] = bAny ? "" : "no PCG interop plugin enabled (PCGGeometryScriptInterop, PCGBiomeCore, PCGExternalDataInterop, PCGPythonInterop, PCGMeshPartitionInterop)";
		T["geometry_script"] = bGeometry;
		T["biome_core"] = bBiome;
		T["external_data"] = bExternal;
		T["python"] = bPython;
		T["mesh_partition"] = bMeshPartition;
		T["load_data_table"] = true; // core PCG node
		return T;
	}

	// ------------------------------------------------------------------------
	// add("node", {type=...})
	// ------------------------------------------------------------------------

	sol::object AddInteropNode(sol::table Self, UPCGGraphInterface* GraphInterface, sol::optional<sol::table> ParamsOpt, FLuaSessionData& Session, sol::this_state S)
	{
		sol::state_view Lua(S);
		if (!ParamsOpt.has_value())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add(\"node\") -> params required: { type=<kind>, ... }. Kinds: %s"), *KindNames()));
			return sol::lua_nil;
		}
		sol::table Params = ParamsOpt.value();
		const FString Kind = NeoLuaStr::ToFString(Params.get_or<std::string>("type", ""));
		const FKindDef* Def = FindKind(Kind);
		if (!Def)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add(\"node\") -> unknown type '%s'. Valid: %s. Use list(\"interop_kinds\") for availability."), *Kind, *KindNames()));
			return sol::lua_nil;
		}
		UPCGGraph* Graph = GraphInterface ? GraphInterface->GetGraph() : nullptr;
		if (!Graph)
		{
			Session.Log(TEXT("[FAIL] add(\"node\") -> the graph interface has no base graph"));
			return sol::lua_nil;
		}
		const FAvailability A = CheckKind(*Def);
		if (!A.bAvailable)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add(\"node\", type=%s) -> unavailable: %s"), *Def->Kind, *A.Reason));
			return sol::lua_nil;
		}

		FStagedNode Staged;
		FString Error;
		if (!StageKindOptions(*Def, A.Class, Params, Staged, Error) || !ValidateOnProbe(A.Class, Staged, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add(\"node\", type=%s) -> %s"), *Def->Kind, *Error));
			return sol::lua_nil;
		}

		const FScopedTransaction Transaction(FText::FromString(FString::Printf(TEXT("PCG: Add %s"), *Def->Title)));
		Graph->Modify();

		NSAIPCGNodeSpawn::FSpawnRequest Request;
		Request.AssetPath = SpawnAssetPath(Self);
		Request.Title = Def->Title;
		Request.SettingsClass = A.Class;
		Request.X = Staged.X;
		Request.Y = Staged.Y;
		Request.FromHandle = Staged.FromHandle;
		Request.FromPin = Staged.FromPin;
		NSAIPCGNodeSpawn::FSpawnResult Spawned;
		if (!NSAIPCGNodeSpawn::Spawn(Lua, Session, Graph, Request, Spawned, Error))
		{
			// Nothing was written; the enclosing transaction records an inert Modify() only (never Cancel).
			Session.Log(FString::Printf(TEXT("[FAIL] add(\"node\", type=%s) -> %s"), *Def->Kind, *Error));
			return sol::lua_nil;
		}
		const int32 Applied = ApplyStaged(Graph, Spawned.Node, Spawned.Settings, Staged, Session, TEXT("add(\"node\")"));
		Session.Log(FString::Printf(TEXT("[OK] add(\"node\", type=%s) -> \"%s\" index=%d handle=%s (%d option(s) applied, %s)"),
			*Def->Kind, *Spawned.Title, Spawned.Index, *Spawned.Handle, Applied, Spawned.bViaSchema ? TEXT("schema") : TEXT("native")));
		return SpawnResultToTable(Lua, Spawned, Def->Kind);
	}

	// ------------------------------------------------------------------------
	// add("terrain_writeback", {...})
	// ------------------------------------------------------------------------

	sol::object AddTerrainWriteback(sol::table Self, UPCGGraphInterface* GraphInterface, sol::optional<sol::table> ParamsOpt, FLuaSessionData& Session, sol::this_state S)
	{
		sol::state_view Lua(S);
		const TCHAR* Verb = TEXT("add(\"terrain_writeback\")");
		if (!ParamsOpt.has_value())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> params required: { terrain=<actor path|label>, layer='SimpleWrite', sub_priority=0, offset={x=0,y=0,z=400}, priority=10, x=, y= }"), Verb));
			return sol::lua_nil;
		}
		sol::table P = ParamsOpt.value();
		UPCGGraph* Graph = GraphInterface ? GraphInterface->GetGraph() : nullptr;
		if (!Graph)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> the graph interface has no base graph"), Verb));
			return sol::lua_nil;
		}
		const FString TerrainId = NeoLuaStr::ToFString(P.get_or<std::string>("terrain", ""));
		if (TerrainId.IsEmpty())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> 'terrain' (Mesh Partition actor path or label) is required"), Verb));
			return sol::lua_nil;
		}
		AActor* Terrain = ResolveActor(TerrainId);
		if (!Terrain)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> terrain actor not found: %s"), Verb, *TerrainId));
			return sol::lua_nil;
		}
		TArray<FString> Layers;
		FString Error;
		if (!ReadTerrainLayers(Terrain, Layers, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
			return sol::lua_nil;
		}
		const FString Layer = NeoLuaStr::ToFString(P.get_or<std::string>("layer", "SimpleWrite"));
		if (!Layers.Contains(Layer))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> layer '%s' is not in the terrain definition's ModifierTypePriorities. Valid layers: %s"), Verb, *Layer, *FString::Join(Layers, TEXT(", "))));
			return sol::lua_nil;
		}
		const FKindDef* QueryDef = FindKind(TEXT("mesh_partition_query"));
		const FKindDef* WriteDef = FindKind(TEXT("mesh_partition_write"));
		const FAvailability QueryA = CheckKind(*QueryDef);
		const FAvailability WriteA = CheckKind(*WriteDef);
		if (!QueryA.bAvailable || !WriteA.bAvailable)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, !QueryA.bAvailable ? *QueryA.Reason : *WriteA.Reason));
			return sol::lua_nil;
		}
		UClass* CollapseClass = FindSettingsClass(TEXT("/Script/PCG.PCGCollapseSettings"));
		UClass* AddAttributeClass = FindSettingsClass(TEXT("/Script/PCG.PCGAddAttributeSettings"));
		UClass* TransformClass = FindSettingsClass(TEXT("/Script/PCG.PCGTransformPointsSettings"));
		if (!CollapseClass || !AddAttributeClass || !TransformClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> core PCG node classes not found (Collapse/AddAttribute/TransformPoints)"), Verb));
			return sol::lua_nil;
		}

		// Options
		sol::object OffsetObj = P["offset"];
		FString OffsetText = TEXT("(X=0,Y=0,Z=400)");
		if (OffsetObj.valid() && !OffsetObj.is<sol::lua_nil_t>() && !LuaToVectorText(OffsetObj, OffsetText))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> 'offset' expects {x=,y=,z=}"), Verb));
			return sol::lua_nil;
		}
		sol::object PriorityObj = P["priority"];
		double Priority = 10.0;
		if (PriorityObj.valid() && !PriorityObj.is<sol::lua_nil_t>())
		{
			if (!PriorityObj.is<double>() || !FMath::IsFinite(PriorityObj.as<double>()))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> 'priority' expects a finite number"), Verb));
				return sol::lua_nil;
			}
			Priority = PriorityObj.as<double>();
		}
		sol::object SubObj = P["sub_priority"];
		double SubPriority = 0.0;
		if (SubObj.valid() && !SubObj.is<sol::lua_nil_t>())
		{
			if (!SubObj.is<double>() || !FMath::IsFinite(SubObj.as<double>()))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> 'sub_priority' expects a finite number"), Verb));
				return sol::lua_nil;
			}
			SubPriority = SubObj.as<double>();
		}
		const FString QueryType = NeoLuaStr::ToFString(P.get_or<std::string>("query_type", "Intermediate"));
		const bool bInclusive = P.get_or("inclusive", false);
		const double X = P.get_or("x", 0.0);
		const double Y = P.get_or("y", 0.0);
		const FString SourceAttribute = TEXT("SourcePositions");

		// Stage every node before touching the graph.
		FStagedNode QueryStaged, CollapseStaged, AttrStaged, TransformStaged, WriteStaged;
		AddEdit(QueryStaged, TEXT("QueryParams"), FString::Printf(TEXT("(QueryType=%s,LayerName=%s,SubPriority=%s,bInclusive=%s,MegaMeshOverride=%s)"),
			*QueryType, *QuoteText(Layer), *FString::SanitizeFloat(SubPriority), bInclusive ? TEXT("True") : TEXT("False"), *QuoteText(Terrain->GetPathName())));
		AddEdit(AttrStaged, TEXT("InputSource"), TEXT("(Selection=Property,PropertyName=\"Position\")"));
		AddEdit(AttrStaged, TEXT("OutputTarget"), FString::Printf(TEXT("(Selection=Attribute,AttributeName=%s)"), *QuoteText(SourceAttribute)));
		AddEdit(TransformStaged, TEXT("OffsetMin"), OffsetText);
		AddEdit(TransformStaged, TEXT("OffsetMax"), OffsetText);
		AddEdit(TransformStaged, TEXT("bAbsoluteOffset"), TEXT("True"));
		AddEdit(WriteStaged, TEXT("AffectedMegaMesh"), Terrain->GetPathName());
		AddEdit(WriteStaged, TEXT("Type"), Layer);
		AddEdit(WriteStaged, TEXT("Priority"), FString::SanitizeFloat(Priority));
		AddEdit(WriteStaged, TEXT("SourcePositionsAttribute"), SourceAttribute);
		AddEdit(WriteStaged, TEXT("bWritePositions"), TEXT("True"));
		if (!ValidateOnProbe(QueryA.Class, QueryStaged, Error) || !ValidateOnProbe(AddAttributeClass, AttrStaged, Error)
			|| !ValidateOnProbe(TransformClass, TransformStaged, Error) || !ValidateOnProbe(WriteA.Class, WriteStaged, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
			return sol::lua_nil;
		}

		const FString AssetPath = SpawnAssetPath(Self);
		const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Add Terrain Writeback")));
		Graph->Modify();

		struct FStep { const TCHAR* Key; FString Title; UClass* Class; FStagedNode* Staged; };
		FStep Steps[] = {
			{ TEXT("query"), QueryDef->Title, QueryA.Class, &QueryStaged },
			{ TEXT("to_point"), TEXT("To Point"), CollapseClass, &CollapseStaged },
			{ TEXT("add_attribute"), TEXT("Add Attribute"), AddAttributeClass, &AttrStaged },
			{ TEXT("transform"), TEXT("Transform Points"), TransformClass, &TransformStaged },
			{ TEXT("write"), WriteDef->Title, WriteA.Class, &WriteStaged },
		};
		NSAIPCGNodeSpawn::FSpawnResult Results[UE_ARRAY_COUNT(Steps)];
		sol::table Result = Lua.create_table();
		for (int32 i = 0; i < static_cast<int32>(UE_ARRAY_COUNT(Steps)); ++i)
		{
			NSAIPCGNodeSpawn::FSpawnRequest Request;
			Request.AssetPath = AssetPath;
			Request.Title = Steps[i].Title;
			Request.SettingsClass = Steps[i].Class;
			Request.X = X + i * 350.0;
			Request.Y = Y;
			if (!NSAIPCGNodeSpawn::Spawn(Lua, Session, Graph, Request, Results[i], Error))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> step %s: %s (nodes spawned so far stay in the transaction; Undo removes them)"), Verb, Steps[i].Key, *Error));
				return sol::lua_nil;
			}
			ApplyStaged(Graph, Results[i].Node, Results[i].Settings, *Steps[i].Staged, Session, Verb);
			const std::string KeyUtf8 = TCHAR_TO_UTF8(Steps[i].Key);
			Result[KeyUtf8] = SpawnResultToTable(Lua, Results[i], FString(Steps[i].Key));
		}
		int32 Edges = 0;
		for (int32 i = 0; i + 1 < static_cast<int32>(UE_ARRAY_COUNT(Steps)); ++i)
		{
			if (NSAIPCGNodeSpawn::Connect(Lua, Session, Graph, Results[i], TEXT("Out"), Results[i + 1], TEXT("In"), Error))
			{
				++Edges;
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[WARN] %s -> %s"), Verb, *Error));
			}
		}
		Graph->MarkPackageDirty();

		sol::table LayersT = Lua.create_table();
		for (int32 i = 0; i < Layers.Num(); ++i)
		{
			LayersT[i + 1] = TCHAR_TO_UTF8(*Layers[i]);
		}
		Result["ok"] = Edges == static_cast<int32>(UE_ARRAY_COUNT(Steps)) - 1;
		Result["layer"] = TCHAR_TO_UTF8(*Layer);
		Result["layers_available"] = LayersT;
		Result["terrain"] = TCHAR_TO_UTF8(*Terrain->GetPathName());
		Result["node_count"] = static_cast<int>(UE_ARRAY_COUNT(Steps));
		Result["edge_count"] = Edges;
		Result["query_type"] = TCHAR_TO_UTF8(*QueryType);
		Result["offset"] = TCHAR_TO_UTF8(*OffsetText);
		Result["hint"] = "Host the PCG component on an actor whose bounds contain the raised positions (bConstrainToBounds clamps destinations to the host bounds); generation spawns a managed SimpleWrite modifier on the terrain and CleanupLocal releases it.";
		Session.Log(FString::Printf(TEXT("[OK] %s -> layer=%s query=%s: %d nodes, %d edges (terrain %s)"), Verb, *Layer, *QueryType, static_cast<int32>(UE_ARRAY_COUNT(Steps)), Edges, *Terrain->GetActorLabel()));
		return Result;
	}

	TArray<FLuaFunctionDoc> InteropDocs = {
		{
			TEXT("pcg_interops_support()"),
			TEXT("Availability of the PCG interop plugins: {ok, available, plugin_enabled, engine_version, reason, geometry_script, biome_core, external_data, python, mesh_partition}."),
			TEXT("local s = pcg_interops_support(); if not s.geometry_script then print(s.reason) end")
		},
		{
			TEXT("open_asset(path).list(\"interop_kinds\")"),
			TEXT("Typed interop node kinds with per-kind availability: {items={{kind, title, class_path, plugin, min_version, available, plugin_enabled, reason, description}}, total}."),
			TEXT("for _, k in ipairs(pcg:list('interop_kinds').items) do print(k.kind, k.available, k.reason) end")
		},
		{
			TEXT("open_asset(path).add(\"node\", { type=<kind>, x=, y=, from_handle=, from_pin=, ...options })"),
			TEXT("Spawn a typed interop node by its version-correct display title through add_node, then write validated options under one transaction. Kinds: mesh_sampler {mesh, from_input, input_attribute, method, lod_type, lod_index, voxelize, voxel_size}; mesh_to_dynamic_mesh {mesh, extract_materials, lod_type, lod_index}; get_dynamic_mesh_data {actor_filter, actor_selection, actor_tag, actor_class, select_multiple}; spawn_dynamic_mesh {target_actor, post_process_functions}; save_dynamic_mesh_to_asset {asset_name, asset_path, export_materials, open_save_dialog}; append_meshes_from_points {mode, mesh, mesh_attribute, extract_materials}; load_data_table {data_table, output_type, attribute_mapping}; load_alembic {file, setup, scale, rotation, flip_handedness, attribute_mapping}; execute_python {script|file}; subgraph {graph}; biome_core / biome_core_local (preset subgraphs); mesh_partition_query {terrain, query_type, layer, sub_priority, inclusive, channels}; mesh_partition_write {terrain, type, priority, channels, source_attribute, write_positions, destination_attribute, constrain_to_bounds}; projection_spawner {terrain, type, priority, blend_mode}; get_mesh_terrain_section_actor {attribute}. Returns {handle, index, title, class, kind, via_schema}."),
			TEXT("local n = pcg:add('node', { type='mesh_sampler', mesh='/Engine/BasicShapes/Cube', method='OnePointPerVertex', x=0, y=0 })")
		},
		{
			TEXT("open_asset(path).add(\"terrain_writeback\", { terrain=, layer='SimpleWrite', sub_priority=0, offset={x=0,y=0,z=400}, priority=10, x=, y= })"),
			TEXT("Mesh Terrain vertex writeback recipe (5 nodes, 4 edges): Mesh Partition Query(Intermediate, LayerName=layer, bInclusive=false, MegaMeshOverride=terrain) -> To Point -> Add Attribute(SourcePositions=$Position) -> Transform Points(offset, absolute) -> MeshPartition Write(terrain, Type=layer, Priority). Refuses a layer missing from the definition's ModifierTypePriorities and lists the valid ones. Returns {ok, query, to_point, add_attribute, transform, write, layer, layers_available, edge_count}."),
			TEXT("local r = pcg:add('terrain_writeback', { terrain='/Game/Map.Map:PersistentLevel.MeshPartition_1', layer='SimpleWrite', offset={x=0,y=0,z=400} })")
		}
	};
}

namespace NSAIPCGInterops
{
	const TArray<FLuaFunctionDoc>& GetLuaDocs()
	{
		return InteropDocs;
	}

	FString HelpText()
	{
		return FString::Printf(TEXT(
			"\nInterop node helpers (Geometry Script, BiomeCore, external data, Python, Mesh Partition):\n"
			"  list(\"interop_kinds\")                        — per-kind availability (plugin enabled, class found)\n"
			"  add(\"node\", {type=\"mesh_sampler\", mesh=\"/Engine/BasicShapes/Cube\", method=\"OnePointPerVertex\"})\n"
			"  add(\"node\", {type=\"biome_core\"})            — Subgraph node bound to /PCGBiomeCore/BiomeCore\n"
			"  add(\"node\", {type=\"load_data_table\", data_table=\"/Game/DT\", attribute_mapping={Pos=\"$Position\"}})\n"
			"  add(\"terrain_writeback\", {terrain=<actor>, layer=\"SimpleWrite\", offset={z=400}}) — 5-node vertex writeback recipe\n"
			"  generate_report(force?, {require_bounds=true, dry_run=false}) — generate() as a table with per-component skip reasons\n"
			"  Kinds: %s\n"), *KindNames());
	}

	void BindLua(sol::state& Lua, FLuaSessionData& /*Session*/)
	{
		Lua.set_function("pcg_interops_support", [](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			return SupportTable(LuaView);
		});
	}

	bool TryAdd(sol::table Self, UPCGGraphInterface* GraphInterface, const FString& Kind, sol::optional<sol::table> Params, FLuaSessionData& Session, sol::this_state S, sol::object& OutResult)
	{
		if (Kind.Equals(TEXT("node"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("interop_node"), ESearchCase::IgnoreCase))
		{
			OutResult = AddInteropNode(Self, GraphInterface, Params, Session, S);
			return true;
		}
		if (Kind.Equals(TEXT("terrain_writeback"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("writeback"), ESearchCase::IgnoreCase))
		{
			OutResult = AddTerrainWriteback(Self, GraphInterface, Params, Session, S);
			return true;
		}
		return false;
	}

	bool TryList(sol::table /*Self*/, UPCGGraphInterface* /*GraphInterface*/, const FString& Kind, sol::optional<sol::table> /*Params*/, FLuaSessionData& Session, sol::this_state S, sol::object& OutResult)
	{
		if (!Kind.Equals(TEXT("interop_kinds"), ESearchCase::IgnoreCase) && !Kind.Equals(TEXT("interops"), ESearchCase::IgnoreCase))
		{
			return false;
		}
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();
		sol::table Items = Lua.create_table();
		int32 Index = 1;
		int32 Available = 0;
		for (const FKindDef& Def : Kinds())
		{
			const FAvailability A = CheckKind(Def);
			Available += A.bAvailable ? 1 : 0;
			Items[Index++] = KindToTable(Lua, Def, A);
		}
		Result["items"] = Items;
		Result["total"] = Index - 1;
		Result["available_count"] = Available;
		Result["support"] = SupportTable(Lua);
		Session.Log(FString::Printf(TEXT("[OK] list(\"interop_kinds\") -> %d kinds, %d available"), Index - 1, Available));
		OutResult = Result;
		return true;
	}
}

#endif // WITH_NSAI_PCG_INTEGRATION
