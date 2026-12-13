// Copyright 2026 Betide Studio. All Rights Reserved.
#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION

#include "MeshTerrainAssetsBinding.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaPropertyTable.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionTransformerPipeline.h"
#include "MeshPartitionChannel.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ScopedTransaction.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace
{
using FPipeline = TArray<TInstancedStruct<UE::MeshPartition::FTransformer>>;

sol::object Fail(FLuaSessionData& Session, const FString& Error)
{
	Session.Log(TEXT("[FAIL] Mesh Terrain asset: ") + Error);
	return sol::lua_nil;
}

TArray<UScriptStruct*> TransformerTypes()
{
	using namespace UE::MeshPartition;
	TArray<UScriptStruct*> Types;
	for (TObjectIterator<UScriptStruct> It; It; ++It)
	{
		if (*It != FTransformer::StaticStruct() && It->IsChildOf(FTransformer::StaticStruct()) &&
			!It->HasMetaData(TEXT("Hidden")) && !It->HasMetaData(TEXT("Abstract")))
		{
			Types.Add(*It);
		}
	}
	Types.Sort([](const UScriptStruct& A, const UScriptStruct& B) { return A.GetPathName() < B.GetPathName(); });
	return Types;
}

// Definition channels and physical-material channels ------------------------
// The channel map and the physical-material list are private UPROPERTY arrays
// on the definition; they are edited through reflection on the same
// properties the details panel uses, inside one transaction, with every value
// validated before the first write.
FArrayProperty* ChannelDescsProperty() { return FindFProperty<FArrayProperty>(UE::MeshPartition::FChannelMap::StaticStruct(), TEXT("ChannelDescs")); }
FStructProperty* ChannelMapProperty() { return FindFProperty<FStructProperty>(UE::MeshPartition::UMeshPartitionDefinition::StaticClass(), TEXT("ChannelMap")); }
FArrayProperty* PhysicalMaterialChannelsProperty() { return FindFProperty<FArrayProperty>(UE::MeshPartition::UMeshPartitionDefinition::StaticClass(), TEXT("PhysicalMaterialChannels")); }

bool ValidChannelName(const FString& Name, FString& Error)
{
	if (Name.IsEmpty() || Name.Len() > 64) { Error = TEXT("channel name must be 1..64 characters"); return false; }
	for (TCHAR C : Name) if (!FChar::IsAlnum(C) && C != TEXT('_')) { Error = TEXT("channel name must be alphanumeric or underscore"); return false; }
	return true;
}

int32 FindPhysicalMaterialChannel(const UE::MeshPartition::UMeshPartitionDefinition* Definition, FName Channel)
{
	using namespace UE::MeshPartition;
	const TArray<FPhysicalMaterialChannel>& Entries = Definition->GetPhysicalMaterialChannels();
	for (int32 Index = 0; Index < Entries.Num(); ++Index) if (Entries[Index].ChannelName.GetName() == Channel) return Index;
	return INDEX_NONE;
}

void NotifyDefinition(UE::MeshPartition::UMeshPartitionDefinition* Definition, FProperty* Property, EPropertyChangeType::Type ChangeType)
{
	FPropertyChangedEvent Event(Property, ChangeType);
	Definition->PostEditChangeProperty(Event);
	Definition->MarkPackageDirty();
}

/** Adds (Rename empty) or renames a channel. Fails without touching the asset on duplicates or invalid names. */
bool EditDefinitionChannel(UE::MeshPartition::UMeshPartitionDefinition* Definition, const FString& Name, const FString& Rename, FString& Error)
{
	using namespace UE::MeshPartition;
	FArrayProperty* Descs = ChannelDescsProperty(); FStructProperty* Map = ChannelMapProperty();
	if (!Descs || !Map) { Error = TEXT("engine channel map layout not found"); return false; }
	if (!ValidChannelName(Name, Error)) return false;
	const TArray<FName> Existing = Definition->GetChannelNames();
	FScriptArrayHelper Helper(Descs, Descs->ContainerPtrToValuePtr<void>(&Definition->GetChannelMap()));
	if (Rename.IsEmpty())
	{
		if (Existing.Contains(FName(*Name))) { Error = TEXT("channel already exists: ") + Name; return false; }
		if (Existing.Num() >= 64) { Error = TEXT("definition safety limit is 64 channels"); return false; }
		FScopedTransaction Tx(NSLOCTEXT("NeoStack", "TerrainChannelAdd", "Add terrain channel"));
		Definition->Modify();
		const int32 Index = Helper.AddValue();
		reinterpret_cast<FChannelDesc*>(Helper.GetRawPtr(Index))->Name = FName(*Name);
		NotifyDefinition(Definition, Map, EPropertyChangeType::ArrayAdd);
		return true;
	}
	if (!ValidChannelName(Rename, Error)) return false;
	const int32 Index = Existing.IndexOfByKey(FName(*Name));
	if (Index == INDEX_NONE) { Error = TEXT("channel not found: ") + Name; return false; }
	if (Existing.Contains(FName(*Rename))) { Error = TEXT("channel already exists: ") + Rename; return false; }
	if (FindPhysicalMaterialChannel(Definition, FName(*Name)) != INDEX_NONE) { Error = TEXT("channel is referenced by a physical material entry; update that entry first"); return false; }
	FScopedTransaction Tx(NSLOCTEXT("NeoStack", "TerrainChannelRename", "Rename terrain channel"));
	Definition->Modify();
	reinterpret_cast<FChannelDesc*>(Helper.GetRawPtr(Index))->Name = FName(*Rename);
	NotifyDefinition(Definition, Map, EPropertyChangeType::ValueSet);
	return true;
}

bool RemoveDefinitionChannel(UE::MeshPartition::UMeshPartitionDefinition* Definition, const FString& Name, FString& Error)
{
	FArrayProperty* Descs = ChannelDescsProperty(); FStructProperty* Map = ChannelMapProperty();
	if (!Descs || !Map) { Error = TEXT("engine channel map layout not found"); return false; }
	const int32 Index = Definition->GetChannelNames().IndexOfByKey(FName(*Name));
	if (Index == INDEX_NONE) { Error = TEXT("channel not found: ") + Name; return false; }
	if (FindPhysicalMaterialChannel(Definition, FName(*Name)) != INDEX_NONE) { Error = TEXT("channel is referenced by a physical material entry; remove that entry first"); return false; }
	FScopedTransaction Tx(NSLOCTEXT("NeoStack", "TerrainChannelRemove", "Remove terrain channel"));
	Definition->Modify();
	FScriptArrayHelper Helper(Descs, Descs->ContainerPtrToValuePtr<void>(&Definition->GetChannelMap()));
	Helper.RemoveValues(Index, 1);
	NotifyDefinition(Definition, Map, EPropertyChangeType::ArrayRemove);
	return true;
}

/** Adds or updates the physical material entry for a channel. Material may be null only when updating. */
bool SetDefinitionPhysicalMaterial(UE::MeshPartition::UMeshPartitionDefinition* Definition, const FString& Channel, UPhysicalMaterial* Material, TOptional<double> MinimumWeight, bool bAllowCreate, FString& Error)
{
	using namespace UE::MeshPartition;
	FArrayProperty* Entries = PhysicalMaterialChannelsProperty();
	if (!Entries) { Error = TEXT("engine physical material layout not found"); return false; }
	if (!Definition->GetChannelNames().Contains(FName(*Channel))) { Error = TEXT("channel not found in the definition: ") + Channel; return false; }
	if (MinimumWeight.IsSet() && (!FMath::IsFinite(MinimumWeight.GetValue()) || MinimumWeight.GetValue() < 0.0 || MinimumWeight.GetValue() > 1.0)) { Error = TEXT("minimum_weight must be within 0..1"); return false; }
	const int32 Index = FindPhysicalMaterialChannel(Definition, FName(*Channel));
	if (Index == INDEX_NONE && !bAllowCreate) { Error = TEXT("no physical material entry for channel: ") + Channel; return false; }
	if (Index != INDEX_NONE && bAllowCreate) { Error = TEXT("physical material entry already exists for channel: ") + Channel; return false; }
	if (Index == INDEX_NONE && !Material) { Error = TEXT("material is required when adding a physical material entry"); return false; }
	if (Index != INDEX_NONE && !Material && !MinimumWeight.IsSet()) return true;
	FScopedTransaction Tx(NSLOCTEXT("NeoStack", "TerrainPhysicalMaterial", "Set terrain physical material"));
	Definition->Modify();
	FScriptArrayHelper Helper(Entries, Entries->ContainerPtrToValuePtr<void>(Definition));
	const int32 Target = Index == INDEX_NONE ? Helper.AddValue() : Index;
	FPhysicalMaterialChannel* Entry = reinterpret_cast<FPhysicalMaterialChannel*>(Helper.GetRawPtr(Target));
	Entry->ChannelName = FName(*Channel);
	if (Material) Entry->Material = Material;
	if (MinimumWeight.IsSet()) Entry->MinimumCollisionRelevanceWeight = static_cast<float>(MinimumWeight.GetValue());
	NotifyDefinition(Definition, Entries, Index == INDEX_NONE ? EPropertyChangeType::ArrayAdd : EPropertyChangeType::ValueSet);
	return true;
}

bool RemoveDefinitionPhysicalMaterial(UE::MeshPartition::UMeshPartitionDefinition* Definition, const FString& Channel, FString& Error)
{
	FArrayProperty* Entries = PhysicalMaterialChannelsProperty();
	if (!Entries) { Error = TEXT("engine physical material layout not found"); return false; }
	const int32 Index = FindPhysicalMaterialChannel(Definition, FName(*Channel));
	if (Index == INDEX_NONE) { Error = TEXT("no physical material entry for channel: ") + Channel; return false; }
	FScopedTransaction Tx(NSLOCTEXT("NeoStack", "TerrainPhysicalMaterialRemove", "Remove terrain physical material"));
	Definition->Modify();
	FScriptArrayHelper Helper(Entries, Entries->ContainerPtrToValuePtr<void>(Definition));
	Helper.RemoveValues(Index, 1);
	NotifyDefinition(Definition, Entries, EPropertyChangeType::ArrayRemove);
	return true;
}

sol::table PhysicalMaterialRow(const UE::MeshPartition::FPhysicalMaterialChannel& Entry, int32 Index, sol::state_view Lua)
{
	sol::table Row = Lua.create_table();
	Row["index"] = Index + 1;
	Row["channel"] = TCHAR_TO_UTF8(*Entry.ChannelName.GetName().ToString());
	Row["material"] = Entry.Material ? TCHAR_TO_UTF8(*Entry.Material->GetPathName()) : "";
	Row["minimum_weight"] = Entry.MinimumCollisionRelevanceWeight;
	return Row;
}

sol::table TypeList(sol::state_view Lua)
{
	sol::table Rows = Lua.create_table();
	int32 Index = 1;
	for (UScriptStruct* Type : TransformerTypes())
	{
		sol::table Row = Lua.create_table();
		Row["type"] = TCHAR_TO_UTF8(*Type->GetPathName());
		Row["name"] = TCHAR_TO_UTF8(*Type->GetName());
		if (Type->GetName() == TEXT("MeshSkirtTransformer"))
		{
			Row["deprecated"] = true;
			Row["warning"] = "UE 5.8 deprecated no-op: use StaticMeshTransformer mesh skirt settings instead.";
		}
		FInstancedStruct Defaults;
		Defaults.InitializeAs(Type);
		Row["properties"] = NeoLuaProperty::ReadStructAsTable(Type, Defaults.GetMemory(), Lua);
		Rows[Index++] = Row;
	}
	return Rows;
}

sol::table TransformerRow(const TInstancedStruct<UE::MeshPartition::FTransformer>& Entry, int32 Index, sol::state_view Lua)
{
	sol::table Row = Lua.create_table();
	Row["index"] = Index + 1;
	Row["valid"] = Entry.IsValid();
	if (Entry.IsValid())
	{
		Row["type"] = TCHAR_TO_UTF8(*Entry.GetScriptStruct()->GetPathName());
		Row["properties"] = NeoLuaProperty::ReadStructAsTable(Entry.GetScriptStruct(), Entry.GetMemory(), Lua);
	}
	return Row;
}

// Stage a complete typed array before touching the asset. Invalid input leaves the
// original data, package dirty state and Undo history unchanged.
bool ApplyProperties(TInstancedStruct<UE::MeshPartition::FTransformer>& Entry, const sol::table& Params, FString& Error)
{
	sol::object PropsObject = Params["properties"];
	if (!PropsObject.valid() || PropsObject.is<sol::lua_nil_t>()) return true;
	if (!PropsObject.is<sol::table>()) { Error = TEXT("properties must be a table"); return false; }
	const sol::table Props = PropsObject.as<sol::table>();
	bool bHasProperties = false;
	for (const auto& Pair : Props)
	{
		bHasProperties = true;
		if (!Pair.first.is<std::string>()) { Error = TEXT("property names must be strings"); return false; }
		const FString Key = UTF8_TO_TCHAR(Pair.first.as<std::string>().c_str());
		FProperty* Property = Entry.GetScriptStruct()->FindPropertyByName(FName(*Key));
		if (!Property || !Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_EditConst | CPF_Deprecated | CPF_Transient))
		{
			Error = FString::Printf(TEXT("unknown or non-editable property '%s'; use list('transformer_types') for exact names"), *Key);
			return false;
		}
	}
	if (!bHasProperties) return true;
	TArray<FString> Warnings;
	const bool bApplied = NeoLuaProperty::ApplyTableToStruct(Entry.GetScriptStruct(), Entry.GetMutableMemory(), nullptr, Props, Error, &Warnings);
	if (!Warnings.IsEmpty()) { Error = FString::Join(Warnings, TEXT("; ")); return false; }
	return bApplied;
}

bool CommitPipeline(UE::MeshPartition::UTransformerPipeline* Asset, FPipeline&& Staged, EPropertyChangeType::Type ChangeType, FString& Error)
{
	using namespace UE::MeshPartition;
	if (Staged == Asset->GetTransformers()) return true;
	// Transformers is private, but explicitly EditAnywhere. Access its reflected
// storage only after validating the exact engine layout; no const_cast/private headers.
	FArrayProperty* Property = FindFProperty<FArrayProperty>(Asset->GetClass(), TEXT("Transformers"));
	FStructProperty* Inner = Property ? CastField<FStructProperty>(Property->Inner) : nullptr;
	if (!Inner || Inner->Struct != FInstancedStruct::StaticStruct() || Inner->GetSize() != sizeof(TInstancedStruct<FTransformer>))
	{
		Error = TEXT("engine Transformers layout is unsupported");
		return false;
	}
	const FScopedTransaction Transaction(FText::FromString(TEXT("Mesh Terrain: Edit Transformer Pipeline")));
	Asset->SetFlags(RF_Transactional);
	Asset->Modify();
	Asset->PreEditChange(Property);
	*Property->ContainerPtrToValuePtr<FPipeline>(Asset) = MoveTemp(Staged);
	FPropertyChangedEvent Event(Property, ChangeType);
	Asset->PostEditChangeProperty(Event);
	Asset->MarkPackageDirty();
	return true;
}

bool ReadIndex(const sol::table& Params, const char* Name, int32 DefaultValue, int32& OutIndex, FString& Error)
{
	sol::object Value = Params[Name];
	if (!Value.valid() || Value.is<sol::lua_nil_t>()) { OutIndex = DefaultValue - 1; return true; }
	if (!Value.is<double>()) { Error = TEXT("indices must be one-based integers"); return false; }
	const double Number = Value.as<double>();
	if (!FMath::IsFinite(Number) || Number < 1 || Number > MAX_int32 || FMath::FloorToDouble(Number) != Number)
	{
		Error = TEXT("indices must be positive one-based integers"); return false;
	}
	OutIndex = static_cast<int32>(Number) - 1;
	return true;
}
}

namespace NSAIMeshTerrainAssets
{
bool IsDefinition(UObject* Asset) { return Cast<UE::MeshPartition::UMeshPartitionDefinition>(Asset) != nullptr; }
bool IsPipeline(UObject* Asset) { return Cast<UE::MeshPartition::UTransformerPipeline>(Asset) != nullptr; }

const TArray<FLuaFunctionDoc>& GetLuaDocs()
{
	static const TArray<FLuaFunctionDoc> Docs = {
		{ TEXT("mesh_terrain_transformer_types()"), TEXT("List loaded concrete Mesh Terrain transformer struct types and editable default properties (UE 5.8+)."), TEXT("table[]") },
		{ TEXT("open_asset(path):terrain_info()"), TEXT("Mesh Terrain definition/pipeline summary. Generic info/get/set/save remain available."), TEXT("table|nil") },
		{ TEXT("open_asset(path):list('transformers'|'transformer_types')"), TEXT("Pipeline entries use one-based positional indices; indices change after removal/reorder. Definition assets retain generic property configuration."), TEXT("table[]|nil") },
		{ TEXT("open_asset(path):add('transformer', params)"), TEXT("Append/insert typed transformer: {type=full_script_struct_path, index=optional_one_based_index, properties={...}}. Invalid property edits are atomic. Save with the generic asset save operation."), TEXT("table|nil") },
		{ TEXT("open_asset(path):configure('transformer', params)"), TEXT("Edit or reorder: {index=one_based_index, properties={...}, move_to=optional_one_based_index}. Settings are staged before commit and support Undo."), TEXT("table|nil") },
		{ TEXT("open_asset(path):remove('transformer', params)"), TEXT("Remove a pipeline transformer at {index=one_based_index}; preserves remaining order."), TEXT("boolean|nil") }
	};
	return Docs;
}

void RegisterCapabilities(FNeoStackExtensionRegistrar& Registrar, const FString& ExtensionId)
{
	Registrar.RegisterAssetCapability(ExtensionId, TEXT("MeshTerrainDefinition"), TEXT("_enrich_mesh_terrain_asset"), &IsDefinition);
	Registrar.RegisterAssetCapability(ExtensionId, TEXT("MeshTerrainPipeline"), TEXT("_enrich_mesh_terrain_asset"), &IsPipeline);
}

void BindLua(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace UE::MeshPartition;
	Lua.set_function("mesh_terrain_transformer_types", [](sol::this_state S) { return TypeList(sol::state_view(S)); });
	Lua.set_function("_enrich_mesh_terrain_asset", [&Session](sol::table Handle, sol::this_state S)
	{
		const std::string Path = Handle.get<std::string>("path");
		UObject* Asset = NeoLuaAsset::Resolve<UObject>(UTF8_TO_TCHAR(Path.c_str()));
		if (!IsDefinition(Asset) && !IsPipeline(Asset)) return;
		TWeakObjectPtr<UObject> WeakAsset(Asset);
		Handle.set_function("terrain_info", [WeakAsset, &Session](sol::table, sol::this_state State) -> sol::object
		{
			UObject* Current = WeakAsset.Get();
			if (!Current) return Fail(Session, TEXT("asset is no longer loaded; reopen it"));
			sol::state_view View(State);
			sol::table Info = View.create_table();
			Info["path"] = TCHAR_TO_UTF8(*Current->GetPathName());
			Info["kind"] = IsPipeline(Current) ? "transformer_pipeline" : "definition";
			if (UTransformerPipeline* Pipeline = Cast<UTransformerPipeline>(Current)) Info["transformer_count"] = Pipeline->GetTransformers().Num();
			if (UMeshPartitionDefinition* Definition = Cast<UMeshPartitionDefinition>(Current))
			{
				Info["channel_count"] = Definition->GetChannelNames().Num();
				sol::table Channels = View.create_table(); int32 ChannelIndex = 0;
				for (FName Name : Definition->GetChannelNames()) Channels[++ChannelIndex] = TCHAR_TO_UTF8(*Name.ToString());
				Info["channels"] = Channels;
				Info["physical_material_count"] = Definition->GetPhysicalMaterialChannels().Num();
				Info["compiled_variant_count"] = Definition->GetCompiledSectionBuildVariants().Num();
				Info["modifier_layer_count"] = Definition->GetModifierTypePriorities().Num();
			}
			return sol::make_object(View, Info);
		});
		if (IsDefinition(Asset))
		{
			TWeakObjectPtr<UMeshPartitionDefinition> WeakDefinition(Cast<UMeshPartitionDefinition>(Asset));
			Handle.set_function("list", [WeakDefinition, &Session](sol::table, const std::string& Kind, sol::this_state State) -> sol::object
			{
				UMeshPartitionDefinition* Definition = WeakDefinition.Get();
				if (!Definition) return Fail(Session, TEXT("definition is no longer loaded; reopen it"));
				sol::state_view View(State);
				sol::table Rows = View.create_table();
				if (Kind == "channels")
				{
					int32 Index = 0;
					for (FName Name : Definition->GetChannelNames()) { sol::table Row = View.create_table(); Row["index"] = Index + 1; Row["name"] = TCHAR_TO_UTF8(*Name.ToString()); Rows[++Index] = Row; }
					return sol::make_object(View, Rows);
				}
				if (Kind == "physical_materials")
				{
					const TArray<FPhysicalMaterialChannel>& Entries = Definition->GetPhysicalMaterialChannels();
					for (int32 Index = 0; Index < Entries.Num(); ++Index) Rows[Index + 1] = PhysicalMaterialRow(Entries[Index], Index, View);
					return sol::make_object(View, Rows);
				}
				return Fail(Session, TEXT("list expects channels or physical_materials"));
			});
			for (const std::string Operation : {std::string("add"), std::string("configure"), std::string("remove")})
			{
				Handle.set_function(Operation, [WeakDefinition, &Session, Operation](sol::table, const std::string& Kind, sol::table Params, sol::this_state State) -> sol::object
				{
					UMeshPartitionDefinition* Definition = WeakDefinition.Get();
					if (!Definition) return Fail(Session, TEXT("definition is no longer loaded; reopen it"));
					sol::state_view View(State);
					const bool bChannel = Kind == "channel", bPhysical = Kind == "physical_material";
					if (!bChannel && !bPhysical) return Fail(Session, TEXT("expected element type channel or physical_material"));
					for (const auto& Pair : Params)
					{
						if (!Pair.first.is<std::string>()) return Fail(Session, TEXT("parameter names must be strings"));
						const std::string Key = Pair.first.as<std::string>();
						const bool bOk = bChannel ? (Key == "name" || (Operation == "configure" && Key == "rename"))
							: (Key == "channel" || (Operation != "remove" && (Key == "material" || Key == "minimum_weight")));
						if (!bOk) return Fail(Session, TEXT("unknown parameter: ") + FString(UTF8_TO_TCHAR(Key.c_str())));
					}
					FString Error;
					if (!Session.EnsurePackageEditable(Definition->GetOutermost(), TEXT("Mesh Terrain definition"))) return Fail(Session, TEXT("definition package is not editable"));
					if (bChannel)
					{
						const FString Name = UTF8_TO_TCHAR(Params.get_or<std::string>("name", "").c_str());
						if (Operation == "remove") return RemoveDefinitionChannel(Definition, Name, Error) ? sol::make_object(View, true) : Fail(Session, Error);
						const FString Rename = UTF8_TO_TCHAR(Params.get_or<std::string>("rename", "").c_str());
						if (Operation == "configure" && Rename.IsEmpty()) return Fail(Session, TEXT("configure(\"channel\") expects rename"));
						if (!EditDefinitionChannel(Definition, Name, Operation == "add" ? FString() : Rename, Error)) return Fail(Session, Error);
						sol::table Row = View.create_table();
						const FString Final = Operation == "add" ? Name : Rename;
						Row["index"] = Definition->GetChannelNames().IndexOfByKey(FName(*Final)) + 1; Row["name"] = TCHAR_TO_UTF8(*Final);
						return sol::make_object(View, Row);
					}
					const FString Channel = UTF8_TO_TCHAR(Params.get_or<std::string>("channel", "").c_str());
					if (Operation == "remove") return RemoveDefinitionPhysicalMaterial(Definition, Channel, Error) ? sol::make_object(View, true) : Fail(Session, Error);
					UPhysicalMaterial* Material = nullptr;
					sol::object MaterialValue = Params["material"];
					if (MaterialValue.valid() && MaterialValue != sol::lua_nil)
					{
						if (!MaterialValue.is<std::string>()) return Fail(Session, TEXT("material must be a PhysicalMaterial asset path"));
						Material = NeoLuaAsset::Resolve<UPhysicalMaterial>(UTF8_TO_TCHAR(MaterialValue.as<std::string>().c_str()));
						if (!Material) return Fail(Session, TEXT("PhysicalMaterial asset not found"));
					}
					TOptional<double> MinimumWeight;
					sol::object WeightValue = Params["minimum_weight"];
					if (WeightValue.valid() && WeightValue != sol::lua_nil)
					{
						if (!WeightValue.is<double>()) return Fail(Session, TEXT("minimum_weight must be a number within 0..1"));
						MinimumWeight = WeightValue.as<double>();
					}
					if (!SetDefinitionPhysicalMaterial(Definition, Channel, Material, MinimumWeight, Operation == "add", Error)) return Fail(Session, Error);
					const int32 Index = FindPhysicalMaterialChannel(Definition, FName(*Channel));
					return sol::make_object(View, PhysicalMaterialRow(Definition->GetPhysicalMaterialChannels()[Index], Index, View));
				});
			}
			return;
		}
		if (!IsPipeline(Asset)) return;
		TWeakObjectPtr<UTransformerPipeline> WeakPipeline(Cast<UTransformerPipeline>(Asset));
		Handle.set_function("list", [WeakPipeline, &Session](sol::table, const std::string& Kind, sol::this_state State) -> sol::object
		{
			UTransformerPipeline* Pipeline = WeakPipeline.Get();
			if (!Pipeline) return Fail(Session, TEXT("pipeline is no longer loaded; reopen it"));
			sol::state_view View(State);
			if (Kind == "transformer_types") return sol::make_object(View, TypeList(View));
			if (Kind != "transformers") return Fail(Session, TEXT("list expects transformers or transformer_types"));
			sol::table Rows = View.create_table();
			const auto& Entries = Pipeline->GetTransformers();
			for (int32 Index = 0; Index < Entries.Num(); ++Index) Rows[Index + 1] = TransformerRow(Entries[Index], Index, View);
			return sol::make_object(View, Rows);
		});
		for (const std::string Operation : {std::string("add"), std::string("configure"), std::string("remove")})
		{
			Handle.set_function(Operation, [WeakPipeline, &Session, Operation](sol::table, const std::string& Kind, sol::table Params, sol::this_state State) -> sol::object
			{
				UTransformerPipeline* Pipeline = WeakPipeline.Get();
				if (!Pipeline) return Fail(Session, TEXT("pipeline is no longer loaded; reopen it"));
				if (Kind != "transformer") return Fail(Session, TEXT("expected element type transformer"));
				for (const auto& Pair : Params)
				{
					if (!Pair.first.is<std::string>()) return Fail(Session, TEXT("parameter names must be strings"));
					const std::string Key = Pair.first.as<std::string>();
					if (Key != "index" && !(Operation == "add" && Key == "type") &&
						!(Operation != "remove" && Key == "properties") && !(Operation == "configure" && Key == "move_to"))
						return Fail(Session, TEXT("unknown parameter: ") + FString(UTF8_TO_TCHAR(Key.c_str())));
				}
				FPipeline Staged = Pipeline->GetTransformers();
				FString Error;
				int32 Index;
				if (!ReadIndex(Params, "index", Operation == "add" ? Staged.Num() + 1 : 0, Index, Error)) return Fail(Session, Error);
				if (Index < 0 || Index >= Staged.Num() + (Operation == "add" ? 1 : 0)) return Fail(Session, TEXT("index is outside the one-based pipeline range"));
				EPropertyChangeType::Type ChangeType = EPropertyChangeType::ValueSet;
				int32 ResultIndex = Index;
				if (Operation == "add")
				{
					if (Staged.Num() >= 256) return Fail(Session, TEXT("pipeline safety limit is 256 entries"));
					const FString TypeName = UTF8_TO_TCHAR(Params.get_or<std::string>("type", "").c_str());
					UScriptStruct* Type = nullptr;
					for (UScriptStruct* Candidate : TransformerTypes()) if (Candidate->GetPathName() == TypeName) { Type = Candidate; break; }
					if (!Type) return Fail(Session, TEXT("type must be a full path returned by mesh_terrain_transformer_types()"));
					TInstancedStruct<FTransformer> Entry;
					Entry.InitializeAsScriptStruct(Type);
					if (!ApplyProperties(Entry, Params, Error)) return Fail(Session, Error);
					Staged.Insert(MoveTemp(Entry), Index);
					ChangeType = EPropertyChangeType::ArrayAdd;
				}
				else if (Operation == "remove")
				{
					Staged.RemoveAt(Index);
					ChangeType = EPropertyChangeType::ArrayRemove;
				}
				else
				{
					if (!Staged[Index].IsValid()) return Fail(Session, TEXT("invalid transformer entry; remove and replace it"));
					if (!ApplyProperties(Staged[Index], Params, Error)) return Fail(Session, Error);
					int32 Destination;
					if (!ReadIndex(Params, "move_to", Index + 1, Destination, Error)) return Fail(Session, Error);
					if (!Staged.IsValidIndex(Destination)) return Fail(Session, TEXT("move_to is outside the one-based pipeline range"));
					if (Destination != Index)
					{
						auto Entry = MoveTemp(Staged[Index]);
						Staged.RemoveAt(Index);
						Staged.Insert(MoveTemp(Entry), Destination);
						ResultIndex = Destination;
					}
				}
				if (Staged != Pipeline->GetTransformers() && !Session.EnsurePackageEditable(Pipeline->GetOutermost(), TEXT("Mesh Terrain pipeline")))
					return Fail(Session, TEXT("pipeline package is not editable"));
				if (!CommitPipeline(Pipeline, MoveTemp(Staged), ChangeType, Error)) return Fail(Session, Error);
				if (Operation == "remove") return sol::make_object(State, true);
				return sol::make_object(State, TransformerRow(Pipeline->GetTransformers()[ResultIndex], ResultIndex, sol::state_view(State)));
			});
		}
	});
}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainPipelineUndoTest,
	"NeoStack.MeshTerrain.PipelineUndoAndAtomicity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshTerrainPipelineUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPartition;
	if (!GEditor || !GEditor->Trans) { AddError(TEXT("requires editor transaction buffer")); return false; }
	const TArray<UScriptStruct*> Types = TransformerTypes();
	UScriptStruct* Collision = nullptr;
	for (UScriptStruct* Type : Types) if (Type->GetName() == TEXT("CollisionTransformer")) { Collision = Type; break; }
	if (!Collision) { AddError(TEXT("MeshPartitionEditor CollisionTransformer missing")); return false; }
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NeoStackMeshTerrain_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	TStrongObjectPtr<UTransformerPipeline> Pipeline(NewObject<UTransformerPipeline>(Package, NAME_None, RF_Transactional));
	Package->SetDirtyFlag(false);
	FPipeline Staged;
	Staged.AddDefaulted_GetRef().InitializeAsScriptStruct(Collision);
	FString Error;
	TestTrue(TEXT("typed pipeline commit"), CommitPipeline(Pipeline.Get(), MoveTemp(Staged), EPropertyChangeType::ArrayAdd, Error));
	TestEqual(TEXT("inserted entry count"), Pipeline->GetTransformers().Num(), 1);
	TestTrue(TEXT("Undo restores original pipeline"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo removed typed entry"), Pipeline->GetTransformers().Num(), 0);
	TestTrue(TEXT("Redo restores typed entry"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo entry count"), Pipeline->GetTransformers().Num(), 1);
	if (Pipeline->GetTransformers().Num() != 1) return false;

	Package->SetDirtyFlag(false);
	sol::state Lua;
	sol::table Props = Lua.create_table();
	Props["bFastCook"] = true;
	Props["MissingTerrainSetting"] = 10;
	sol::table Params = Lua.create_table();
	Params["properties"] = Props;
	auto Candidate = Pipeline->GetTransformers()[0];
	TestFalse(TEXT("mixed valid/invalid edit rejected"), ApplyProperties(Candidate, Params, Error));
	TestTrue(TEXT("original typed array unchanged"), Candidate == Pipeline->GetTransformers()[0]);
	TestFalse(TEXT("failed staged edit leaves package clean"), Package->IsDirty());
	FPipeline Unchanged = Pipeline->GetTransformers();
	TestTrue(TEXT("no-op commit succeeds"), CommitPipeline(Pipeline.Get(), MoveTemp(Unchanged), EPropertyChangeType::ValueSet, Error));
	TestFalse(TEXT("no-op commit leaves package clean"), Package->IsDirty());
	return true;
}
#endif
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainDefinitionChannelsUndoTest,
	"NeoStack.MeshTerrain.DefinitionChannelsUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshTerrainDefinitionChannelsUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPartition;
	if (!GEditor || !GEditor->Trans) { AddError(TEXT("requires editor transaction buffer")); return false; }
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NeoStackMeshTerrainDefinition_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(Package, NAME_None, RF_Transactional));
	const int32 Baseline = Definition->GetChannelNames().Num();
	Package->SetDirtyFlag(false);
	FString Error;
	TestFalse(TEXT("invalid channel name refused"), EditDefinitionChannel(Definition.Get(), TEXT("bad name!"), FString(), Error));
	TestFalse(TEXT("refusal leaves package clean"), Package->IsDirty());
	TestTrue(TEXT("add channel"), EditDefinitionChannel(Definition.Get(), TEXT("NeoStackRock"), FString(), Error));
	TestFalse(TEXT("duplicate channel refused"), EditDefinitionChannel(Definition.Get(), TEXT("NeoStackRock"), FString(), Error));
	TestEqual(TEXT("channel added"), Definition->GetChannelNames().Num(), Baseline + 1);
	UPhysicalMaterial* Material = LoadObject<UPhysicalMaterial>(nullptr, TEXT("/Engine/EngineMaterials/DefaultPhysicalMaterial.DefaultPhysicalMaterial"));
	if (!TestNotNull(TEXT("engine default physical material"), Material)) return false;
	TestFalse(TEXT("physical material for unknown channel refused"), SetDefinitionPhysicalMaterial(Definition.Get(), TEXT("NoSuchChannel"), Material, 0.5, true, Error));
	TestFalse(TEXT("out-of-range minimum weight refused"), SetDefinitionPhysicalMaterial(Definition.Get(), TEXT("NeoStackRock"), Material, 2.0, true, Error));
	TestTrue(TEXT("add physical material"), SetDefinitionPhysicalMaterial(Definition.Get(), TEXT("NeoStackRock"), Material, 0.5, true, Error));
	TestEqual(TEXT("physical entry added"), Definition->GetPhysicalMaterialChannels().Num(), 1);
	TestFalse(TEXT("referenced channel cannot be removed"), RemoveDefinitionChannel(Definition.Get(), TEXT("NeoStackRock"), Error));
	TestTrue(TEXT("Undo physical material"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo removed physical entry"), Definition->GetPhysicalMaterialChannels().Num(), 0);
	TestTrue(TEXT("Undo channel add"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo removed channel"), Definition->GetChannelNames().Num(), Baseline);
	TestTrue(TEXT("Redo channel add"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo restored channel"), Definition->GetChannelNames().Num(), Baseline + 1);
	TestTrue(TEXT("rename channel"), EditDefinitionChannel(Definition.Get(), TEXT("NeoStackRock"), TEXT("NeoStackStone"), Error));
	TestTrue(TEXT("renamed channel present"), Definition->GetChannelNames().Contains(FName(TEXT("NeoStackStone"))));
	TestTrue(TEXT("remove channel"), RemoveDefinitionChannel(Definition.Get(), TEXT("NeoStackStone"), Error));
	TestEqual(TEXT("channel removed"), Definition->GetChannelNames().Num(), Baseline);
	return true;
}

#endif
