#ifndef WITH_NSAI_DMXENGINE_INTEGRATION
#define WITH_NSAI_DMXENGINE_INTEGRATION 0
#endif
#if WITH_NSAI_DMXENGINE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"

#include "DMXAttribute.h"
#include "DMXProtocolTypes.h"
#include "DMXSubsystem.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Game/DMXComponent.h"
#include "GameFramework/Actor.h"
#include "Library/DMXEntity.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXEntityFixtureType.h"
#include "Library/DMXLibrary.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* DMXEngineExtensionId = TEXT("neostack.dmx_engine");

	FNeoStackExtensionDescriptor BuildDMXEngineDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DMXEngineExtensionId;
		Descriptor.DisplayName = TEXT("DMX Engine");
		Descriptor.ModuleName = TEXT("NSAI_DMXEngine_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("dmx");
		Descriptor.Description = TEXT("Author DMX Library fixture types and fixture patches from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("dmx"), TEXT("fixtures"), TEXT("library") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	FString StringOpt(sol::table Table, const char* Key, const TCHAR* DefaultValue = TEXT(""))
	{
		if (sol::optional<std::string> Value = Table.get<sol::optional<std::string>>(Key))
		{
			return UTF8_TO_TCHAR(Value->c_str());
		}
		return DefaultValue;
	}

	int32 IntOpt(sol::table Table, const char* Key, int32 DefaultValue, int32 MinValue = TNumericLimits<int32>::Min(), int32 MaxValue = TNumericLimits<int32>::Max())
	{
		const double Raw = Table.get<sol::optional<double>>(Key).value_or(static_cast<double>(DefaultValue));
		return FMath::Clamp(static_cast<int32>(Raw), MinValue, MaxValue);
	}

	double DoubleOpt(sol::table Table, const char* Key, double DefaultValue)
	{
		return Table.get<sol::optional<double>>(Key).value_or(DefaultValue);
	}

	bool BoolOpt(sol::table Table, const char* Key, bool DefaultValue)
	{
		return Table.get<sol::optional<bool>>(Key).value_or(DefaultValue);
	}

	FString NormalizeObjectPath(const FString& Path)
	{
		if (Path.Contains(TEXT(".")))
		{
			return Path;
		}
		return Path + TEXT(".") + FPackageName::GetShortName(Path);
	}

	UDMXLibrary* LoadDMXLibrary(const FString& Path)
	{
		return Path.IsEmpty() ? nullptr : LoadObject<UDMXLibrary>(nullptr, *NormalizeObjectPath(Path));
	}

	EDMXFixtureSignalFormat ParseSignalFormat(const FString& Value, EDMXFixtureSignalFormat DefaultValue = EDMXFixtureSignalFormat::E8Bit)
	{
		if (Value.Equals(TEXT("16bit"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("E16Bit"), ESearchCase::IgnoreCase)) return EDMXFixtureSignalFormat::E16Bit;
		if (Value.Equals(TEXT("24bit"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("E24Bit"), ESearchCase::IgnoreCase)) return EDMXFixtureSignalFormat::E24Bit;
		if (Value.Equals(TEXT("32bit"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("E32Bit"), ESearchCase::IgnoreCase)) return EDMXFixtureSignalFormat::E32Bit;
		if (Value.Equals(TEXT("8bit"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("E8Bit"), ESearchCase::IgnoreCase)) return EDMXFixtureSignalFormat::E8Bit;
		return DefaultValue;
	}

	const char* SignalFormatName(EDMXFixtureSignalFormat Format)
	{
		switch (Format)
		{
		case EDMXFixtureSignalFormat::E16Bit: return "E16Bit";
		case EDMXFixtureSignalFormat::E24Bit: return "E24Bit";
		case EDMXFixtureSignalFormat::E32Bit: return "E32Bit";
		case EDMXFixtureSignalFormat::E8Bit:
		default:
			return "E8Bit";
		}
	}

	EDMXPixelMappingDistribution ParseDistribution(const FString& Value, EDMXPixelMappingDistribution DefaultValue)
	{
		if (Value.Equals(TEXT("TopLeftToBottom"), ESearchCase::IgnoreCase)) return EDMXPixelMappingDistribution::TopLeftToBottom;
		if (Value.Equals(TEXT("TopLeftToClockwise"), ESearchCase::IgnoreCase)) return EDMXPixelMappingDistribution::TopLeftToClockwise;
		if (Value.Equals(TEXT("TopLeftToAntiClockwise"), ESearchCase::IgnoreCase)) return EDMXPixelMappingDistribution::TopLeftToAntiClockwise;
		if (Value.Equals(TEXT("TopRightToLeft"), ESearchCase::IgnoreCase)) return EDMXPixelMappingDistribution::TopRightToLeft;
		if (Value.Equals(TEXT("BottomLeftToTop"), ESearchCase::IgnoreCase)) return EDMXPixelMappingDistribution::BottomLeftToTop;
		if (Value.Equals(TEXT("BottomRightToClockwise"), ESearchCase::IgnoreCase)) return EDMXPixelMappingDistribution::BottomRightToClockwise;
		return DefaultValue;
	}

	const char* DistributionName(EDMXPixelMappingDistribution Distribution)
	{
		switch (Distribution)
		{
		case EDMXPixelMappingDistribution::TopLeftToBottom: return "TopLeftToBottom";
		case EDMXPixelMappingDistribution::TopLeftToClockwise: return "TopLeftToClockwise";
		case EDMXPixelMappingDistribution::TopLeftToAntiClockwise: return "TopLeftToAntiClockwise";
		case EDMXPixelMappingDistribution::TopRightToLeft: return "TopRightToLeft";
		case EDMXPixelMappingDistribution::BottomLeftToTop: return "BottomLeftToTop";
		case EDMXPixelMappingDistribution::BottomRightToClockwise: return "BottomRightToClockwise";
		case EDMXPixelMappingDistribution::TopLeftToRight:
		default:
			return "TopLeftToRight";
		}
	}

	UDMXEntityFixtureType* FindFixtureType(UDMXLibrary* Library, const FString& Name)
	{
		if (!Library)
		{
			return nullptr;
		}
		for (UDMXEntityFixtureType* FixtureType : Library->GetEntitiesTypeCast<UDMXEntityFixtureType>())
		{
			if (FixtureType && FixtureType->Name.Equals(Name, ESearchCase::IgnoreCase))
			{
				return FixtureType;
			}
		}
		return nullptr;
	}

	UDMXEntityFixturePatch* FindFixturePatch(UDMXLibrary* Library, const FString& Name)
	{
		if (!Library)
		{
			return nullptr;
		}
		for (UDMXEntityFixturePatch* Patch : Library->GetEntitiesTypeCast<UDMXEntityFixturePatch>())
		{
			if (Patch && Patch->Name.Equals(Name, ESearchCase::IgnoreCase))
			{
				return Patch;
			}
		}
		return nullptr;
	}

	AActor* FindActor(const FString& ActorId)
	{
		UWorld* World = GetEditorWorld();
		return World && !ActorId.IsEmpty() ? NeoLuaActor::FindByNameOrLabel(World, ActorId) : nullptr;
	}

	UDMXComponent* FindDMXComponent(AActor* Actor, const FString& ComponentName = FString())
	{
		if (!Actor)
		{
			return nullptr;
		}

		for (UDMXComponent* Component : TInlineComponentArray<UDMXComponent*>(Actor))
		{
			if (!Component)
			{
				continue;
			}
			if (ComponentName.IsEmpty() ||
				Component->GetName().Equals(ComponentName, ESearchCase::IgnoreCase) ||
				Component->GetFName().ToString().Equals(ComponentName, ESearchCase::IgnoreCase))
			{
				return Component;
			}
		}
		return nullptr;
	}

	bool GetComponentReceiveFlag(const UDMXComponent* Component)
	{
		if (!Component)
		{
			return false;
		}
		if (const FBoolProperty* ReceiveProperty = FindFProperty<FBoolProperty>(UDMXComponent::StaticClass(), TEXT("bReceiveDMXFromPatch")))
		{
			return ReceiveProperty->GetPropertyValue_InContainer(Component);
		}
		return false;
	}

	FDMXFixtureFunction MakeFunction(sol::table Params)
	{
		FDMXFixtureFunction Function;
		Function.Attribute = FDMXAttributeName(FName(*StringOpt(Params, "attribute")));
		Function.FunctionName = StringOpt(Params, "name", TEXT("Function"));
		Function.Description = StringOpt(Params, "description");
		Function.DefaultValue = IntOpt(Params, "default_value", 0);
		Function.Channel = IntOpt(Params, "channel", 1, 1, 512);
		Function.DataType = ParseSignalFormat(StringOpt(Params, "data_type", TEXT("E8Bit")), Function.DataType);
		Function.bUseLSBMode = BoolOpt(Params, "use_lsb", Function.bUseLSBMode);
#if WITH_EDITOR
		if (Params.get<sol::optional<double>>("physical_default_value"))
		{
			Function.SetPhysicalDefaultValue(DoubleOpt(Params, "physical_default_value", 0.0));
		}
		if (Params.get<sol::optional<double>>("physical_from") || Params.get<sol::optional<double>>("physical_to"))
		{
			Function.SetPhysicalValueRange(DoubleOpt(Params, "physical_from", 0.0), DoubleOpt(Params, "physical_to", 1.0));
		}
#endif
		return Function;
	}

	FDMXFixtureCellAttribute MakeCellAttribute(sol::table Params)
	{
		FDMXFixtureCellAttribute Attribute;
		Attribute.Attribute = FDMXAttributeName(FName(*StringOpt(Params, "attribute")));
		Attribute.Description = StringOpt(Params, "description");
		Attribute.DefaultValue = IntOpt(Params, "default_value", 0);
		Attribute.DataType = ParseSignalFormat(StringOpt(Params, "data_type", TEXT("E8Bit")), Attribute.DataType);
		Attribute.bUseLSBMode = BoolOpt(Params, "use_lsb", Attribute.bUseLSBMode);
		return Attribute;
	}

	void ConfigureMode(UDMXEntityFixtureType* FixtureType, int32 ModeIndex, sol::table Params)
	{
		if (!FixtureType || !FixtureType->Modes.IsValidIndex(ModeIndex))
		{
			return;
		}

		FDMXFixtureMode& Mode = FixtureType->Modes[ModeIndex];
		if (sol::optional<std::string> Name = Params.get<sol::optional<std::string>>("name"))
		{
			FString UniqueName;
			FixtureType->SetModeName(ModeIndex, UTF8_TO_TCHAR(Name->c_str()), UniqueName);
		}
		Mode.bAutoChannelSpan = BoolOpt(Params, "auto_channel_span", Mode.bAutoChannelSpan);
		Mode.ChannelSpan = IntOpt(Params, "channel_span", Mode.ChannelSpan, 0, 512);

		if (sol::optional<sol::table> Functions = Params.get<sol::optional<sol::table>>("functions"))
		{
			Mode.Functions.Reset();
			int32 InsertAt = 0;
			for (const auto& Pair : *Functions)
			{
				if (!Pair.second.is<sol::table>())
				{
					continue;
				}
				FDMXFixtureFunction Function = MakeFunction(Pair.second.as<sol::table>());
				FixtureType->InsertFunction(ModeIndex, InsertAt++, Function);
			}
			FixtureType->AlignFunctionChannels(ModeIndex);
		}

		if (sol::optional<sol::table> Matrix = Params.get<sol::optional<sol::table>>("matrix"))
		{
			const bool bEnabled = BoolOpt(*Matrix, "enabled", Mode.bFixtureMatrixEnabled);
			FDMXFixtureMatrix& MatrixConfig = FixtureType->Modes[ModeIndex].FixtureMatrixConfig;
			MatrixConfig.XCells = IntOpt(*Matrix, "x_cells", MatrixConfig.XCells, 1, 512);
			MatrixConfig.YCells = IntOpt(*Matrix, "y_cells", MatrixConfig.YCells, 1, 512);
			MatrixConfig.FirstCellChannel = IntOpt(*Matrix, "first_cell_channel", MatrixConfig.FirstCellChannel, 1, 512);
			MatrixConfig.PixelMappingDistribution = ParseDistribution(StringOpt(*Matrix, "distribution", TEXT("TopLeftToRight")), MatrixConfig.PixelMappingDistribution);

			if (sol::optional<sol::table> CellAttributes = Matrix->get<sol::optional<sol::table>>("cell_attributes"))
			{
				MatrixConfig.CellAttributes.Reset();
				for (const auto& Pair : *CellAttributes)
				{
					if (Pair.second.is<sol::table>())
					{
						MatrixConfig.CellAttributes.Add(MakeCellAttribute(Pair.second.as<sol::table>()));
					}
				}
			}
			FixtureType->SetFixtureMatrixEnabled(ModeIndex, bEnabled);
		}

		FixtureType->UpdateChannelSpan(ModeIndex);
	}

	sol::table BuildFunctionInfo(sol::state_view Lua, const FDMXFixtureFunction& Function)
	{
		sol::table Row = Lua.create_table();
		Row["name"] = TCHAR_TO_UTF8(*Function.FunctionName);
		Row["attribute"] = TCHAR_TO_UTF8(*Function.Attribute.Name.ToString());
		Row["description"] = TCHAR_TO_UTF8(*Function.Description);
		Row["default_value"] = static_cast<int32>(Function.DefaultValue);
		Row["channel"] = Function.Channel;
		Row["last_channel"] = Function.GetLastChannel();
		Row["data_type"] = SignalFormatName(Function.DataType);
		Row["num_channels"] = static_cast<int32>(Function.GetNumChannels());
		Row["use_lsb"] = Function.bUseLSBMode;
		return Row;
	}

	sol::table BuildCellAttributeInfo(sol::state_view Lua, const FDMXFixtureCellAttribute& Attribute)
	{
		sol::table Row = Lua.create_table();
		Row["attribute"] = TCHAR_TO_UTF8(*Attribute.Attribute.Name.ToString());
		Row["description"] = TCHAR_TO_UTF8(*Attribute.Description);
		Row["default_value"] = static_cast<int32>(Attribute.DefaultValue);
		Row["data_type"] = SignalFormatName(Attribute.DataType);
		Row["num_channels"] = static_cast<int32>(Attribute.GetNumChannels());
		Row["use_lsb"] = Attribute.bUseLSBMode;
		return Row;
	}

	sol::table BuildAttributeDefaultMapInfo(sol::state_view Lua, const TMap<FDMXAttributeName, int32>& AttributeMap)
	{
		sol::table Rows = Lua.create_table();
		int32 RowIndex = 1;
		for (const TPair<FDMXAttributeName, int32>& Pair : AttributeMap)
		{
			sol::table Row = Lua.create_table();
			Row["attribute"] = TCHAR_TO_UTF8(*Pair.Key.Name.ToString());
			Row["value"] = Pair.Value;
			Rows[RowIndex++] = Row;
		}
		return Rows;
	}

	sol::table BuildAttributeChannelMapInfo(sol::state_view Lua, const TMap<FDMXAttributeName, int32>& AttributeMap)
	{
		sol::table Rows = Lua.create_table();
		int32 RowIndex = 1;
		for (const TPair<FDMXAttributeName, int32>& Pair : AttributeMap)
		{
			sol::table Row = Lua.create_table();
			Row["attribute"] = TCHAR_TO_UTF8(*Pair.Key.Name.ToString());
			Row["channel"] = Pair.Value;
			Rows[RowIndex++] = Row;
		}
		return Rows;
	}

	sol::table BuildAttributeSignalFormatMapInfo(sol::state_view Lua, const TMap<FDMXAttributeName, EDMXFixtureSignalFormat>& AttributeMap)
	{
		sol::table Rows = Lua.create_table();
		int32 RowIndex = 1;
		for (const TPair<FDMXAttributeName, EDMXFixtureSignalFormat>& Pair : AttributeMap)
		{
			sol::table Row = Lua.create_table();
			Row["attribute"] = TCHAR_TO_UTF8(*Pair.Key.Name.ToString());
			Row["data_type"] = SignalFormatName(Pair.Value);
			Rows[RowIndex++] = Row;
		}
		return Rows;
	}

	sol::table BuildRawMapInfo(sol::state_view Lua, const TMap<int32, uint8>& RawMap)
	{
		sol::table Rows = Lua.create_table();
		TArray<int32> Channels;
		RawMap.GetKeys(Channels);
		Channels.Sort();
		for (int32 Index = 0; Index < Channels.Num(); ++Index)
		{
			const int32 Channel = Channels[Index];
			sol::table Row = Lua.create_table();
			Row["channel"] = Channel;
			Row["value"] = RawMap.FindRef(Channel);
			Rows[Index + 1] = Row;
		}
		return Rows;
	}

	sol::table BuildDMXComponentInfo(sol::state_view Lua, AActor* Actor)
	{
		sol::table Info = Lua.create_table();
		Info["valid"] = Actor != nullptr;
		if (!Actor)
		{
			Info["component_count"] = 0;
			Info["components"] = Lua.create_table();
			return Info;
		}

		Info["actor_label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
		Info["actor_name"] = TCHAR_TO_UTF8(*Actor->GetName());
		sol::table Components = Lua.create_table();
		int32 ComponentIndex = 1;
		for (UDMXComponent* Component : TInlineComponentArray<UDMXComponent*>(Actor))
		{
			if (!Component)
			{
				continue;
			}

			UDMXEntityFixturePatch* Patch = Component->GetFixturePatch();
			sol::table Row = Lua.create_table();
			Row["name"] = TCHAR_TO_UTF8(*Component->GetName());
			Row["registered"] = Component->IsRegistered();
			Row["receive_dmx_from_patch"] = GetComponentReceiveFlag(Component);
			Row["tick_enabled"] = Component->IsComponentTickEnabled();
			Row["fixture_patch"] = Patch ? TCHAR_TO_UTF8(*Patch->Name) : "";
			Row["fixture_type"] = Patch && Patch->GetFixtureType() ? TCHAR_TO_UTF8(*Patch->GetFixtureType()->Name) : "";
			Row["universe"] = Patch ? Patch->GetUniverseID() : 0;
			Row["starting_channel"] = Patch ? Patch->GetStartingChannel() : 0;
			Components[ComponentIndex++] = Row;
		}
		Info["component_count"] = ComponentIndex - 1;
		Info["components"] = Components;
		return Info;
	}

	TArray<uint8> BytesFromTable(sol::table BytesTable)
	{
		TArray<uint8> Bytes;
		for (const auto& Pair : BytesTable)
		{
			if (Pair.second.is<double>() || Pair.second.is<int>())
			{
				Bytes.Add(static_cast<uint8>(FMath::Clamp(Pair.second.as<int32>(), 0, 255)));
			}
		}
		return Bytes;
	}

	sol::table BuildBytesTable(sol::state_view Lua, const TArray<uint8>& Bytes)
	{
		sol::table Result = Lua.create_table();
		for (int32 Index = 0; Index < Bytes.Num(); ++Index)
		{
			Result[Index + 1] = static_cast<int32>(Bytes[Index]);
		}
		return Result;
	}

	sol::table BuildInfo(sol::state_view Lua, UDMXLibrary* Library)
	{
		sol::table Info = Lua.create_table();
		Info["valid"] = Library != nullptr;
		if (!Library)
		{
			return Info;
		}

		Info["path"] = TCHAR_TO_UTF8(*Library->GetPathName());
		Info["entity_count"] = Library->GetEntities().Num();

		TArray<UDMXEntityFixtureType*> FixtureTypes = Library->GetEntitiesTypeCast<UDMXEntityFixtureType>();
		TArray<UDMXEntityFixturePatch*> FixturePatches = Library->GetEntitiesTypeCast<UDMXEntityFixturePatch>();
		Info["fixture_type_count"] = FixtureTypes.Num();
		Info["fixture_patch_count"] = FixturePatches.Num();

		sol::table Types = Lua.create_table();
		int32 TypeIndex = 1;
		for (const UDMXEntityFixtureType* FixtureType : FixtureTypes)
		{
			if (!FixtureType)
			{
				continue;
			}
			sol::table TypeRow = Lua.create_table();
			TypeRow["name"] = TCHAR_TO_UTF8(*FixtureType->Name);
			TypeRow["category"] = TCHAR_TO_UTF8(*FixtureType->DMXCategory.Name.ToString());
			TypeRow["mode_count"] = FixtureType->Modes.Num();

			sol::table Modes = Lua.create_table();
			for (int32 ModeIndex = 0; ModeIndex < FixtureType->Modes.Num(); ++ModeIndex)
			{
				const FDMXFixtureMode& Mode = FixtureType->Modes[ModeIndex];
				sol::table ModeRow = Lua.create_table();
				ModeRow["index"] = ModeIndex;
				ModeRow["name"] = TCHAR_TO_UTF8(*Mode.ModeName);
				ModeRow["function_count"] = Mode.Functions.Num();
				ModeRow["auto_channel_span"] = Mode.bAutoChannelSpan;
				ModeRow["channel_span"] = Mode.ChannelSpan;
				ModeRow["matrix_enabled"] = Mode.bFixtureMatrixEnabled;
				ModeRow["matrix_x_cells"] = Mode.FixtureMatrixConfig.XCells;
				ModeRow["matrix_y_cells"] = Mode.FixtureMatrixConfig.YCells;
				ModeRow["matrix_first_cell_channel"] = Mode.FixtureMatrixConfig.FirstCellChannel;
				ModeRow["matrix_num_channels"] = Mode.FixtureMatrixConfig.GetNumChannels();
				ModeRow["matrix_last_channel"] = Mode.FixtureMatrixConfig.GetLastChannel();
				ModeRow["matrix_distribution"] = DistributionName(Mode.FixtureMatrixConfig.PixelMappingDistribution);

				sol::table Functions = Lua.create_table();
				for (int32 FunctionIndex = 0; FunctionIndex < Mode.Functions.Num(); ++FunctionIndex)
				{
					Functions[FunctionIndex + 1] = BuildFunctionInfo(Lua, Mode.Functions[FunctionIndex]);
				}
				ModeRow["functions"] = Functions;

				sol::table CellAttributes = Lua.create_table();
				for (int32 CellIndex = 0; CellIndex < Mode.FixtureMatrixConfig.CellAttributes.Num(); ++CellIndex)
				{
					CellAttributes[CellIndex + 1] = BuildCellAttributeInfo(Lua, Mode.FixtureMatrixConfig.CellAttributes[CellIndex]);
				}
				ModeRow["cell_attributes"] = CellAttributes;
				ModeRow["cell_attribute_count"] = Mode.FixtureMatrixConfig.CellAttributes.Num();

				Modes[ModeIndex + 1] = ModeRow;
			}
			TypeRow["modes"] = Modes;
			Types[TypeIndex++] = TypeRow;
		}
		Info["fixture_types"] = Types;

		sol::table Patches = Lua.create_table();
		int32 PatchIndex = 1;
		for (const UDMXEntityFixturePatch* Patch : FixturePatches)
		{
			if (!Patch)
			{
				continue;
			}
			sol::table PatchRow = Lua.create_table();
			PatchRow["name"] = TCHAR_TO_UTF8(*Patch->Name);
			PatchRow["fixture_type"] = Patch->GetFixtureType() ? TCHAR_TO_UTF8(*Patch->GetFixtureType()->Name) : "";
			PatchRow["universe"] = Patch->GetUniverseID();
			PatchRow["starting_channel"] = Patch->GetStartingChannel();
			PatchRow["ending_channel"] = Patch->GetEndingChannel();
			PatchRow["channel_span"] = Patch->GetChannelSpan();
			PatchRow["active_mode_index"] = Patch->GetActiveModeIndex();
			PatchRow["fixture_id"] = Patch->GetFixtureID();
			PatchRow["mvr_fixture_uuid"] = TCHAR_TO_UTF8(*Patch->GetMVRFixtureUUID().ToString(EGuidFormats::Digits));
			FText ValidityReason;
			PatchRow["valid"] = Patch->IsValidEntity(ValidityReason);
			PatchRow["validity_reason"] = TCHAR_TO_UTF8(*ValidityReason.ToString());
#if WITH_EDITORONLY_DATA
			PatchRow["receive_dmx_in_editor"] = Patch->bReceiveDMXInEditor;
			PatchRow["editor_color_r"] = Patch->EditorColor.R;
			PatchRow["editor_color_g"] = Patch->EditorColor.G;
			PatchRow["editor_color_b"] = Patch->EditorColor.B;
			PatchRow["editor_color_a"] = Patch->EditorColor.A;
#endif
			sol::table Tags = Lua.create_table();
			for (int32 TagIndex = 0; TagIndex < Patch->CustomTags.Num(); ++TagIndex)
			{
				Tags[TagIndex + 1] = TCHAR_TO_UTF8(*Patch->CustomTags[TagIndex].ToString());
			}
			PatchRow["tags"] = Tags;
			PatchRow["tag_count"] = Patch->CustomTags.Num();

			const TMap<FDMXAttributeName, int32> DefaultMap = Patch->GetAttributeDefaultMap();
			const TMap<FDMXAttributeName, int32> ChannelAssignments = Patch->GetAttributeChannelAssignments();
			const TMap<FDMXAttributeName, EDMXFixtureSignalFormat> SignalFormats = Patch->GetAttributeSignalFormats();
			PatchRow["attribute_default_count"] = DefaultMap.Num();
			PatchRow["attribute_defaults"] = BuildAttributeDefaultMapInfo(Lua, DefaultMap);
			PatchRow["attribute_channel_count"] = ChannelAssignments.Num();
			PatchRow["attribute_channels"] = BuildAttributeChannelMapInfo(Lua, ChannelAssignments);
			PatchRow["attribute_signal_format_count"] = SignalFormats.Num();
			PatchRow["attribute_signal_formats"] = BuildAttributeSignalFormatMapInfo(Lua, SignalFormats);

			TMap<FDMXAttributeName, int32> DefaultsForRaw = DefaultMap;
			PatchRow["default_raw_channels"] = BuildRawMapInfo(Lua, Patch->ConvertAttributeMapToRawMap(DefaultsForRaw));
			Patches[PatchIndex++] = PatchRow;
		}
		Info["fixture_patches"] = Patches;
		return Info;
	}

	void BindDMXEngineLua(sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("dmx_library", [](const std::string& Path, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const FString LibraryPath = UTF8_TO_TCHAR(Path.c_str());
			UDMXLibrary* Library = LoadDMXLibrary(LibraryPath);

			sol::table Handle = LuaView.create_table();
			Handle["valid"] = Library != nullptr;
			Handle["path"] = Path;

			Handle["info"] = [Library](sol::table, sol::this_state InnerS) -> sol::table
			{
				return BuildInfo(sol::state_view(InnerS), Library);
			};

			Handle["add"] = [Library](sol::table, const std::string& Type, sol::table Params, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				if (!Library)
				{
					return sol::lua_nil;
				}

				const FString EntityType = UTF8_TO_TCHAR(Type.c_str());
				FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXEngine", "AddDMXEntity", "NeoStack: Add DMX Library Entity"));
				Library->Modify();

				if (EntityType.Equals(TEXT("fixture_type"), ESearchCase::IgnoreCase))
				{
					FDMXEntityFixtureTypeConstructionParams ConstructionParams;
					ConstructionParams.ParentDMXLibrary = Library;
					ConstructionParams.DMXCategory = FDMXFixtureCategory(FName(*StringOpt(Params, "category")));

					UDMXEntityFixtureType* FixtureType = UDMXEntityFixtureType::CreateFixtureTypeInLibrary(ConstructionParams, StringOpt(Params, "name", TEXT("FixtureType")), true);
					if (!FixtureType)
					{
						return sol::lua_nil;
					}
					FixtureType->Modify();
					if (FixtureType->Modes.Num() == 0)
					{
						FixtureType->AddMode(TEXT("Mode"));
					}
					if (sol::optional<sol::table> Modes = Params.get<sol::optional<sol::table>>("modes"))
					{
						FixtureType->Modes.Reset();
						for (const auto& Pair : *Modes)
						{
							if (!Pair.second.is<sol::table>())
							{
								continue;
							}
							const int32 ModeIndex = FixtureType->AddMode(TEXT("Mode"));
							ConfigureMode(FixtureType, ModeIndex, Pair.second.as<sol::table>());
						}
					}
					Library->MarkPackageDirty();

					sol::table Result = InnerLua.create_table();
					Result["name"] = TCHAR_TO_UTF8(*FixtureType->Name);
					Result["mode_count"] = FixtureType->Modes.Num();
					return sol::make_object(InnerLua, Result);
				}

				if (EntityType.Equals(TEXT("fixture_patch"), ESearchCase::IgnoreCase))
				{
					UDMXEntityFixtureType* FixtureType = FindFixtureType(Library, StringOpt(Params, "fixture_type"));
					if (!FixtureType)
					{
						return sol::lua_nil;
					}

					FDMXEntityFixturePatchConstructionParams ConstructionParams;
					ConstructionParams.FixtureTypeRef = FDMXEntityFixtureTypeRef(FixtureType);
					ConstructionParams.ActiveMode = IntOpt(Params, "active_mode_index", 0, 0);
					ConstructionParams.UniverseID = IntOpt(Params, "universe", 1, 0);
					ConstructionParams.StartingAddress = IntOpt(Params, "starting_channel", 1, 1, 512);

					UDMXEntityFixturePatch* Patch = UDMXEntityFixturePatch::CreateFixturePatchInLibrary(ConstructionParams, StringOpt(Params, "name", TEXT("FixturePatch")), true);
					if (!Patch)
					{
						return sol::lua_nil;
					}
					Patch->Modify();
					if (sol::optional<sol::table> Tags = Params.get<sol::optional<sol::table>>("tags"))
					{
						Patch->CustomTags.Reset();
						for (const auto& Pair : *Tags)
						{
							if (Pair.second.is<std::string>())
							{
								Patch->CustomTags.Add(FName(UTF8_TO_TCHAR(Pair.second.as<std::string>().c_str())));
							}
						}
					}
#if WITH_EDITORONLY_DATA
					Patch->bReceiveDMXInEditor = BoolOpt(Params, "receive_dmx_in_editor", Patch->bReceiveDMXInEditor);
					if (sol::optional<sol::table> Color = Params.get<sol::optional<sol::table>>("editor_color"))
					{
						Patch->EditorColor = FLinearColor(
							DoubleOpt(*Color, "r", Patch->EditorColor.R),
							DoubleOpt(*Color, "g", Patch->EditorColor.G),
							DoubleOpt(*Color, "b", Patch->EditorColor.B),
							DoubleOpt(*Color, "a", Patch->EditorColor.A));
					}
#endif
					Patch->RebuildCache();
					Library->MarkPackageDirty();

					sol::table Result = InnerLua.create_table();
					Result["name"] = TCHAR_TO_UTF8(*Patch->Name);
					Result["channel_span"] = Patch->GetChannelSpan();
					Result["ending_channel"] = Patch->GetEndingChannel();
					return sol::make_object(InnerLua, Result);
				}

				return sol::lua_nil;
			};

			Handle["configure"] = [Library](sol::table, const std::string& Type, const std::string& Name, sol::table Params) -> bool
			{
				if (!Library)
				{
					return false;
				}
				const FString EntityType = UTF8_TO_TCHAR(Type.c_str());
				const FString EntityName = UTF8_TO_TCHAR(Name.c_str());
				FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXEngine", "ConfigureDMXEntity", "NeoStack: Configure DMX Library Entity"));
				Library->Modify();

				if (EntityType.Equals(TEXT("fixture_type"), ESearchCase::IgnoreCase))
				{
					UDMXEntityFixtureType* FixtureType = FindFixtureType(Library, EntityName);
					if (!FixtureType)
					{
						return false;
					}
					FixtureType->Modify();
					if (sol::optional<std::string> NewName = Params.get<sol::optional<std::string>>("name"))
					{
						FixtureType->SetName(UTF8_TO_TCHAR(NewName->c_str()));
					}
					if (sol::optional<std::string> Category = Params.get<sol::optional<std::string>>("category"))
					{
						FixtureType->DMXCategory = FDMXFixtureCategory(FName(UTF8_TO_TCHAR(Category->c_str())));
					}
					if (sol::optional<sol::table> Modes = Params.get<sol::optional<sol::table>>("modes"))
					{
						FixtureType->Modes.Reset();
						for (const auto& Pair : *Modes)
						{
							if (Pair.second.is<sol::table>())
							{
								const int32 ModeIndex = FixtureType->AddMode(TEXT("Mode"));
								ConfigureMode(FixtureType, ModeIndex, Pair.second.as<sol::table>());
							}
						}
					}
					Library->MarkPackageDirty();
					return true;
				}

				if (EntityType.Equals(TEXT("fixture_patch"), ESearchCase::IgnoreCase))
				{
					UDMXEntityFixturePatch* Patch = FindFixturePatch(Library, EntityName);
					if (!Patch)
					{
						return false;
					}
					Patch->Modify();
					if (sol::optional<std::string> NewName = Params.get<sol::optional<std::string>>("name"))
					{
						Patch->SetName(UTF8_TO_TCHAR(NewName->c_str()));
					}
					if (sol::optional<std::string> FixtureTypeName = Params.get<sol::optional<std::string>>("fixture_type"))
					{
						if (UDMXEntityFixtureType* FixtureType = FindFixtureType(Library, UTF8_TO_TCHAR(FixtureTypeName->c_str())))
						{
							Patch->SetFixtureType(FixtureType);
						}
					}
					if (Params.get<sol::optional<double>>("universe"))
					{
						Patch->SetUniverseID(IntOpt(Params, "universe", Patch->GetUniverseID(), 0));
					}
					if (Params.get<sol::optional<double>>("starting_channel"))
					{
						Patch->SetStartingChannel(IntOpt(Params, "starting_channel", Patch->GetStartingChannel(), 1, 512));
					}
					if (Params.get<sol::optional<double>>("active_mode_index"))
					{
						Patch->SetActiveModeIndex(IntOpt(Params, "active_mode_index", Patch->GetActiveModeIndex(), 0));
					}
					if (sol::optional<sol::table> Tags = Params.get<sol::optional<sol::table>>("tags"))
					{
						Patch->CustomTags.Reset();
						for (const auto& Pair : *Tags)
						{
							if (Pair.second.is<std::string>())
							{
								Patch->CustomTags.Add(FName(UTF8_TO_TCHAR(Pair.second.as<std::string>().c_str())));
							}
						}
					}
#if WITH_EDITORONLY_DATA
					Patch->bReceiveDMXInEditor = BoolOpt(Params, "receive_dmx_in_editor", Patch->bReceiveDMXInEditor);
					if (sol::optional<sol::table> Color = Params.get<sol::optional<sol::table>>("editor_color"))
					{
						Patch->EditorColor = FLinearColor(
							DoubleOpt(*Color, "r", Patch->EditorColor.R),
							DoubleOpt(*Color, "g", Patch->EditorColor.G),
							DoubleOpt(*Color, "b", Patch->EditorColor.B),
							DoubleOpt(*Color, "a", Patch->EditorColor.A));
					}
#endif
					Patch->RebuildCache();
					Library->MarkPackageDirty();
					return true;
				}

				return false;
			};

			Handle["remove"] = [Library](sol::table, const std::string& Type, const std::string& Name) -> bool
			{
				if (!Library)
				{
					return false;
				}
				const FString EntityType = UTF8_TO_TCHAR(Type.c_str());
				const FString EntityName = UTF8_TO_TCHAR(Name.c_str());
				FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXEngine", "RemoveDMXEntity", "NeoStack: Remove DMX Library Entity"));
				Library->Modify();

				if (EntityType.Equals(TEXT("fixture_patch"), ESearchCase::IgnoreCase))
				{
					if (UDMXEntityFixturePatch* Patch = FindFixturePatch(Library, EntityName))
					{
						UDMXEntityFixturePatch::RemoveFixturePatchFromLibrary(FDMXEntityFixturePatchRef(Patch));
						Library->MarkPackageDirty();
						return true;
					}
				}
				else if (EntityType.Equals(TEXT("fixture_type"), ESearchCase::IgnoreCase))
				{
					if (UDMXEntityFixtureType* FixtureType = FindFixtureType(Library, EntityName))
					{
						UDMXEntityFixtureType::RemoveFixtureTypeFromLibrary(FDMXEntityFixtureTypeRef(FixtureType));
						Library->MarkPackageDirty();
						return true;
					}
				}
				return false;
			};

			return sol::make_object(LuaView, Handle);
		});

		Lua.set_function("dmx_component", [](const std::string& ActorId, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			AActor* Actor = FindActor(UTF8_TO_TCHAR(ActorId.c_str()));

			sol::table Handle = LuaView.create_table();
			Handle["valid"] = Actor != nullptr;
			Handle["actor"] = ActorId;

			Handle["info"] = [Actor](sol::table, sol::this_state InnerS) -> sol::table
			{
				return BuildDMXComponentInfo(sol::state_view(InnerS), Actor);
			};

			Handle["add"] = [Actor](sol::table, sol::table Params, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				if (!Actor)
				{
					return sol::lua_nil;
				}

				const FString ComponentName = StringOpt(Params, "name", TEXT("DMXComponent"));
				UDMXComponent* Component = FindDMXComponent(Actor, ComponentName);
				if (!Component)
				{
					FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXEngine", "AddDMXComponent", "NeoStack: Add DMX Component"));
					Actor->Modify();
					Component = NewObject<UDMXComponent>(Actor, *ComponentName, RF_Transactional);
					if (!Component)
					{
						return sol::lua_nil;
					}
					Component->Modify();
					Actor->AddInstanceComponent(Component);
					Component->RegisterComponent();
				}

				if (sol::optional<std::string> LibraryPath = Params.get<sol::optional<std::string>>("library"))
				{
					UDMXLibrary* Library = LoadDMXLibrary(UTF8_TO_TCHAR(LibraryPath->c_str()));
					UDMXEntityFixturePatch* Patch = Library ? FindFixturePatch(Library, StringOpt(Params, "fixture_patch")) : nullptr;
					Component->Modify();
					Component->SetFixturePatch(Patch);
				}
				if (Params.get<sol::optional<bool>>("receive"))
				{
					Component->Modify();
					Component->SetReceiveDMXFromPatch(BoolOpt(Params, "receive", true));
				}

				Actor->MarkPackageDirty();
				return sol::make_object(InnerLua, BuildDMXComponentInfo(InnerLua, Actor));
			};

			Handle["configure"] = [Actor](sol::table, const std::string& ComponentNameUtf8, sol::table Params, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				if (!Actor)
				{
					return sol::lua_nil;
				}

				UDMXComponent* Component = FindDMXComponent(Actor, UTF8_TO_TCHAR(ComponentNameUtf8.c_str()));
				if (!Component)
				{
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXEngine", "ConfigureDMXComponent", "NeoStack: Configure DMX Component"));
				Component->Modify();
				if (sol::optional<std::string> LibraryPath = Params.get<sol::optional<std::string>>("library"))
				{
					UDMXLibrary* Library = LoadDMXLibrary(UTF8_TO_TCHAR(LibraryPath->c_str()));
					UDMXEntityFixturePatch* Patch = Library ? FindFixturePatch(Library, StringOpt(Params, "fixture_patch")) : nullptr;
					Component->SetFixturePatch(Patch);
				}
				if (Params.get<sol::optional<bool>>("receive"))
				{
					Component->SetReceiveDMXFromPatch(BoolOpt(Params, "receive", true));
				}
				Actor->MarkPackageDirty();
				return sol::make_object(InnerLua, BuildDMXComponentInfo(InnerLua, Actor));
			};

			return sol::make_object(LuaView, Handle);
		});

		Lua.set_function("dmx_subsystem", [](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			UDMXSubsystem* Subsystem = GEngine ? GEngine->GetEngineSubsystem<UDMXSubsystem>() : nullptr;

			sol::table Handle = LuaView.create_table();
			Handle["valid"] = Subsystem != nullptr;

			Handle["int_to_bytes"] = [](sol::table, int32 Value, const std::string& Format, bool bUseLSB, sol::this_state InnerS) -> sol::table
			{
				sol::state_view InnerLua(InnerS);
				TArray<uint8> Bytes;
				UDMXSubsystem::IntValueToBytes(Value, ParseSignalFormat(UTF8_TO_TCHAR(Format.c_str())), Bytes, bUseLSB);
				return BuildBytesTable(InnerLua, Bytes);
			};

			Handle["bytes_to_int"] = [Subsystem](sol::table, sol::table BytesTable, bool bUseLSB) -> int32
			{
				return Subsystem ? Subsystem->BytesToInt(BytesFromTable(BytesTable), bUseLSB) : 0;
			};

			Handle["normalized_to_bytes"] = [Subsystem](sol::table, double Value, const std::string& Format, bool bUseLSB, sol::this_state InnerS) -> sol::table
			{
				sol::state_view InnerLua(InnerS);
				TArray<uint8> Bytes;
				if (Subsystem)
				{
					Subsystem->NormalizedValueToBytes(static_cast<float>(Value), ParseSignalFormat(UTF8_TO_TCHAR(Format.c_str())), Bytes, bUseLSB);
				}
				return BuildBytesTable(InnerLua, Bytes);
			};

			Handle["bytes_to_normalized"] = [Subsystem](sol::table, sol::table BytesTable, bool bUseLSB) -> double
			{
				return Subsystem ? Subsystem->BytesToNormalizedValue(BytesFromTable(BytesTable), bUseLSB) : 0.0;
			};

			return sol::make_object(LuaView, Handle);
		});
	}
}

class FNSAI_DMXEngineModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildDMXEngineDescriptor());
		BindingHandle = FLuaBindingRegistry::Get().RegisterOwned(
			DMXEngineExtensionId,
			TEXT("DMXEngine"),
			{
				{ TEXT("dmx_library(path)"), TEXT("Open a DMX Library authoring handle"), TEXT("handle") },
				{ TEXT("dmx_library(path):add('fixture_type'|'fixture_patch', params)"), TEXT("Create a fixture type or fixture patch in a DMX Library"), TEXT("info") },
				{ TEXT("dmx_library(path):configure('fixture_type'|'fixture_patch', name, params)"), TEXT("Configure a fixture type or fixture patch"), TEXT("true or false") },
				{ TEXT("dmx_library(path):remove('fixture_type'|'fixture_patch', name)"), TEXT("Remove a fixture type or fixture patch"), TEXT("true or false") },
				{ TEXT("dmx_library(path):info()"), TEXT("Inspect fixture type, mode, function, matrix, patch, and derived attribute-map state"), TEXT("table") },
				{ TEXT("dmx_component(actor):add(params)"), TEXT("Add or reuse a UDMXComponent on an actor and assign a fixture patch"), TEXT("info") },
				{ TEXT("dmx_component(actor):configure(component, params)"), TEXT("Configure UDMXComponent fixture patch and receive state"), TEXT("info") },
				{ TEXT("dmx_component(actor):info()"), TEXT("Inspect actor UDMXComponent assignment state"), TEXT("table") },
				{ TEXT("dmx_subsystem()"), TEXT("Open deterministic UDMXSubsystem conversion helpers"), TEXT("handle") }
			},
			FLuaBindingFunc::CreateStatic(&BindDMXEngineLua));
	}

	virtual void ShutdownModule() override
	{
		FLuaBindingRegistry::Get().Unregister(BindingHandle.RegistrationId);
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(DMXEngineExtensionId);
	}

private:
	FNeoStackExtensionHandle BindingHandle;
};

IMPLEMENT_MODULE(FNSAI_DMXEngineModule, NSAI_DMXEngine_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDMXEngineIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDMXEngineIntegrationUnavailableModule, NSAI_DMXEngine_Integration)
#endif
