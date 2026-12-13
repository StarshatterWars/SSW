#ifndef WITH_NSAI_DMXCONTROLCONSOLE_INTEGRATION
#define WITH_NSAI_DMXCONTROLCONSOLE_INTEGRATION 0
#endif
#if WITH_NSAI_DMXCONTROLCONSOLE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"

#include "DMXControlConsole.h"
#include "DMXControlConsoleActor.h"
#include "DMXControlConsoleCueStack.h"
#include "DMXControlConsoleData.h"
#include "DMXControlConsoleFaderBase.h"
#include "DMXControlConsoleFaderGroup.h"
#include "DMXControlConsoleFaderGroupRow.h"
#include "DMXControlConsoleFixturePatchCellAttributeFader.h"
#include "DMXControlConsoleFixturePatchFunctionFader.h"
#include "DMXControlConsoleFixturePatchMatrixCell.h"
#include "DMXControlConsoleRawFader.h"
#include "DMXProtocolTypes.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXLibrary.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* DMXControlConsoleExtensionId = TEXT("neostack.dmx_control_console");

	FNeoStackExtensionDescriptor BuildDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DMXControlConsoleExtensionId;
		Descriptor.DisplayName = TEXT("DMX Control Console");
		Descriptor.ModuleName = TEXT("NSAI_DMXControlConsole_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("dmx");
		Descriptor.Description = TEXT("Author DMX Control Console assets, faders, cues, and actors from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("dmx"), TEXT("control-console") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	FString ToFString(const std::string& Value)
	{
		return UTF8_TO_TCHAR(Value.c_str());
	}

	FString StringOpt(sol::table Table, const char* Key, const TCHAR* DefaultValue = TEXT(""))
	{
		if (sol::optional<std::string> Value = Table.get<sol::optional<std::string>>(Key))
		{
			return ToFString(*Value);
		}
		return DefaultValue;
	}

	int32 IntOpt(sol::table Table, const char* Key, int32 DefaultValue)
	{
		return static_cast<int32>(Table.get<sol::optional<double>>(Key).value_or(static_cast<double>(DefaultValue)));
	}

	uint32 UIntOpt(sol::table Table, const char* Key, uint32 DefaultValue)
	{
		const double Raw = Table.get<sol::optional<double>>(Key).value_or(static_cast<double>(DefaultValue));
		return Raw < 0.0 ? 0u : static_cast<uint32>(Raw);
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

	UDMXControlConsole* LoadConsole(const FString& Path)
	{
		return Path.IsEmpty() ? nullptr : LoadObject<UDMXControlConsole>(nullptr, *NormalizeObjectPath(Path));
	}

	UDMXLibrary* LoadDMXLibrary(const FString& Path)
	{
		return Path.IsEmpty() ? nullptr : LoadObject<UDMXLibrary>(nullptr, *NormalizeObjectPath(Path));
	}

	UDMXEntityFixturePatch* FindFixturePatch(UDMXLibrary* Library, const FString& Name)
	{
		if (!Library || Name.IsEmpty())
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

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	EDMXFixtureSignalFormat ParseSignalFormat(const FString& Value, EDMXFixtureSignalFormat DefaultValue)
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

	const char* StopModeName(EDMXControlConsoleStopDMXMode Mode)
	{
		switch (Mode)
		{
		case EDMXControlConsoleStopDMXMode::SendDefaultValues: return "SendDefaultValues";
		case EDMXControlConsoleStopDMXMode::SendZeroValues: return "SendZeroValues";
		case EDMXControlConsoleStopDMXMode::DoNotSendValues:
		default:
			return "DoNotSendValues";
		}
	}

	EDMXControlConsoleStopDMXMode ParseStopMode(const FString& Value, EDMXControlConsoleStopDMXMode DefaultValue)
	{
		if (Value.Equals(TEXT("default"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("SendDefaultValues"), ESearchCase::IgnoreCase)) return EDMXControlConsoleStopDMXMode::SendDefaultValues;
		if (Value.Equals(TEXT("zero"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("SendZeroValues"), ESearchCase::IgnoreCase)) return EDMXControlConsoleStopDMXMode::SendZeroValues;
		if (Value.Equals(TEXT("keep"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("DoNotSendValues"), ESearchCase::IgnoreCase)) return EDMXControlConsoleStopDMXMode::DoNotSendValues;
		return DefaultValue;
	}

	void SetUseLSB(UDMXControlConsoleFaderBase* Fader, bool bUseLSB)
	{
		if (!Fader)
		{
			return;
		}
		if (FBoolProperty* Property = FindFProperty<FBoolProperty>(UDMXControlConsoleFaderBase::StaticClass(), UDMXControlConsoleFaderBase::GetUseLSBModePropertyName()))
		{
			Property->SetPropertyValue_InContainer(Fader, bUseLSB);
		}
	}

	bool SetDMXLibrary(UDMXControlConsoleData* Data, UDMXLibrary* Library)
	{
		if (!Data || !Library)
		{
			return false;
		}

		FSoftObjectProperty* Property = FindFProperty<FSoftObjectProperty>(UDMXControlConsoleData::StaticClass(), UDMXControlConsoleData::GetDMXLibraryPropertyName());
		if (!Property)
		{
			return false;
		}

		Data->Modify();
#if WITH_EDITOR
		Data->PreEditChange(Property);
#endif
		Property->SetPropertyValue_InContainer(Data, FSoftObjectPtr(Library));
#if WITH_EDITOR
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Data->PostEditChangeProperty(Event);
#endif
		return Data->GetDMXLibrary() == Library;
	}

	UDMXControlConsoleFaderGroupRow* GetRow(UDMXControlConsoleData* Data, int32 OneBasedRow)
	{
		if (!Data)
		{
			return nullptr;
		}
		const TArray<UDMXControlConsoleFaderGroupRow*>& Rows = Data->GetFaderGroupRows();
		const int32 Index = OneBasedRow - 1;
		return Rows.IsValidIndex(Index) ? Rows[Index] : nullptr;
	}

	UDMXControlConsoleFaderGroup* GetGroup(UDMXControlConsoleData* Data, int32 OneBasedRow, int32 OneBasedGroup)
	{
		if (UDMXControlConsoleFaderGroupRow* Row = GetRow(Data, OneBasedRow))
		{
			const TArray<UDMXControlConsoleFaderGroup*>& Groups = Row->GetFaderGroups();
			const int32 Index = OneBasedGroup - 1;
			return Groups.IsValidIndex(Index) ? Groups[Index] : nullptr;
		}
		return nullptr;
	}

	UDMXControlConsoleFaderBase* GetFader(UDMXControlConsoleData* Data, int32 OneBasedRow, int32 OneBasedGroup, int32 OneBasedFader)
	{
		if (UDMXControlConsoleFaderGroup* Group = GetGroup(Data, OneBasedRow, OneBasedGroup))
		{
			const TArray<UDMXControlConsoleFaderBase*> Faders = Group->GetAllFaders();
			const int32 Index = OneBasedFader - 1;
			return Faders.IsValidIndex(Index) ? Faders[Index] : nullptr;
		}
		return nullptr;
	}

	void ConfigureFader(UDMXControlConsoleFaderBase* Fader, sol::table Params)
	{
		if (!Fader)
		{
			return;
		}
		Fader->Modify();
		if (sol::optional<std::string> Name = Params.get<sol::optional<std::string>>("name"))
		{
			Fader->SetFaderName(ToFString(*Name));
		}
		if (sol::optional<std::string> DataType = Params.get<sol::optional<std::string>>("data_type"))
		{
			if (UDMXControlConsoleRawFader* RawFader = Cast<UDMXControlConsoleRawFader>(Fader))
			{
				RawFader->SetDataType(ParseSignalFormat(ToFString(*DataType), RawFader->GetDataType()));
			}
		}
		if (Params.get<sol::optional<double>>("universe"))
		{
			if (UDMXControlConsoleRawFader* RawFader = Cast<UDMXControlConsoleRawFader>(Fader))
			{
				RawFader->SetUniverseID(IntOpt(Params, "universe", RawFader->GetUniverseID()));
			}
		}
		if (Params.get<sol::optional<double>>("starting_address"))
		{
			if (UDMXControlConsoleRawFader* RawFader = Cast<UDMXControlConsoleRawFader>(Fader))
			{
				RawFader->SetAddressRange(IntOpt(Params, "starting_address", RawFader->GetStartingAddress()));
			}
		}
		if (Params.get<sol::optional<double>>("min")) Fader->SetMinValue(UIntOpt(Params, "min", Fader->GetMinValue()));
		if (Params.get<sol::optional<double>>("max")) Fader->SetMaxValue(UIntOpt(Params, "max", Fader->GetMaxValue()));
		if (Params.get<sol::optional<double>>("value")) Fader->SetValue(UIntOpt(Params, "value", Fader->GetValue()));
		if (Params.get<sol::optional<bool>>("enabled")) Fader->SetEnabled(BoolOpt(Params, "enabled", Fader->IsEnabled()));
		if (Params.get<sol::optional<bool>>("locked")) Fader->SetLocked(BoolOpt(Params, "locked", Fader->IsLocked()));
		if (Params.get<sol::optional<bool>>("use_lsb")) SetUseLSB(Fader, BoolOpt(Params, "use_lsb", Fader->GetUseLSBMode()));
	}

	sol::table BuildColorTable(sol::state_view Lua, const FLinearColor& Color)
	{
		sol::table Table = Lua.create_table();
		Table["r"] = Color.R;
		Table["g"] = Color.G;
		Table["b"] = Color.B;
		Table["a"] = Color.A;
		return Table;
	}

	sol::table BuildFaderInfo(sol::state_view Lua, UDMXControlConsoleFaderBase* Fader, int32 FaderIndex)
	{
		sol::table Info = Lua.create_table();
		if (!Fader)
		{
			return Info;
		}
		Info["index"] = FaderIndex;
		Info["name"] = TCHAR_TO_UTF8(*Fader->GetFaderName());
		Info["class"] = TCHAR_TO_UTF8(*Fader->GetClass()->GetName());
		Info["data_type"] = SignalFormatName(Fader->GetDataType());
		Info["universe"] = Fader->GetUniverseID();
		Info["starting_address"] = Fader->GetStartingAddress();
		Info["ending_address"] = Fader->GetEndingAddress();
		Info["value"] = static_cast<double>(Fader->GetValue());
		Info["default"] = static_cast<double>(Fader->GetDefaultValue());
		Info["min"] = static_cast<double>(Fader->GetMinValue());
		Info["max"] = static_cast<double>(Fader->GetMaxValue());
		Info["use_lsb"] = Fader->GetUseLSBMode();
		Info["enabled"] = Fader->IsEnabled();
		Info["locked"] = Fader->IsLocked();
		return Info;
	}

	sol::table BuildConsoleInfo(sol::state_view Lua, UDMXControlConsole* Console)
	{
		sol::table Info = Lua.create_table();
		Info["valid"] = Console != nullptr;
		if (!Console)
		{
			return Info;
		}

		UDMXControlConsoleData* Data = Console->GetControlConsoleData();
		Info["path"] = TCHAR_TO_UTF8(*Console->GetPathName());
		Info["has_data"] = Data != nullptr;
		Info["row_count"] = Data ? Data->GetFaderGroupRows().Num() : 0;
		Info["fader_group_count"] = Data ? Data->GetAllFaderGroups().Num() : 0;
		Info["is_sending"] = Data ? Data->IsSendingDMX() : false;
		Info["is_paused"] = Data ? Data->IsPausedDMX() : false;
		Info["stop_mode"] = Data ? StopModeName(Data->GetStopDMXMode()) : "";
		Info["dmx_library"] = Data && Data->GetDMXLibrary() ? TCHAR_TO_UTF8(*Data->GetDMXLibrary()->GetPathName()) : "";

		int32 FaderCount = 0;
		int32 MatrixCellCount = 0;
		sol::table Rows = Lua.create_table();
		if (Data)
		{
			const TArray<UDMXControlConsoleFaderGroupRow*>& RowObjects = Data->GetFaderGroupRows();
			for (int32 RowIndex = 0; RowIndex < RowObjects.Num(); ++RowIndex)
			{
				UDMXControlConsoleFaderGroupRow* RowObject = RowObjects[RowIndex];
				sol::table Row = Lua.create_table();
				Row["index"] = RowIndex + 1;
				Row["group_count"] = RowObject ? RowObject->GetFaderGroups().Num() : 0;
				sol::table Groups = Lua.create_table();
				if (RowObject)
				{
					const TArray<UDMXControlConsoleFaderGroup*>& GroupObjects = RowObject->GetFaderGroups();
					for (int32 GroupIndex = 0; GroupIndex < GroupObjects.Num(); ++GroupIndex)
					{
						UDMXControlConsoleFaderGroup* GroupObject = GroupObjects[GroupIndex];
						sol::table Group = Lua.create_table();
						Group["index"] = GroupIndex + 1;
						Group["name"] = GroupObject ? TCHAR_TO_UTF8(*GroupObject->GetFaderGroupName()) : "";
						Group["enabled"] = GroupObject ? GroupObject->IsEnabled() : false;
						Group["has_fixture_patch"] = GroupObject ? GroupObject->HasFixturePatch() : false;
						Group["has_matrix_properties"] = GroupObject ? GroupObject->HasMatrixProperties() : false;
						Group["fixture_patch"] = GroupObject && GroupObject->GetFixturePatch() ? TCHAR_TO_UTF8(*GroupObject->GetFixturePatch()->Name) : "";
						TArray<UDMXControlConsoleFaderBase*> Faders = GroupObject ? GroupObject->GetAllFaders() : TArray<UDMXControlConsoleFaderBase*>();
						Group["fader_count"] = Faders.Num();
						sol::table FaderRows = Lua.create_table();
						for (int32 FaderIndex = 0; FaderIndex < Faders.Num(); ++FaderIndex)
						{
							sol::table FaderInfo = BuildFaderInfo(Lua, Faders[FaderIndex], FaderIndex + 1);
							if (const UDMXControlConsoleFixturePatchFunctionFader* FunctionFader = Cast<UDMXControlConsoleFixturePatchFunctionFader>(Faders[FaderIndex]))
							{
								FaderInfo["attribute"] = TCHAR_TO_UTF8(*FunctionFader->GetAttributeName().Name.ToString());
								FaderInfo["physical_from"] = FunctionFader->GetPhysicalFrom();
								FaderInfo["physical_to"] = FunctionFader->GetPhysicalTo();
								FaderInfo["physical_value"] = FunctionFader->GetPhysicalValue();
							}
							else if (const UDMXControlConsoleFixturePatchCellAttributeFader* CellAttributeFader = Cast<UDMXControlConsoleFixturePatchCellAttributeFader>(Faders[FaderIndex]))
							{
								FaderInfo["attribute"] = TCHAR_TO_UTF8(*CellAttributeFader->GetAttributeName().Name.ToString());
							}
							FaderRows[FaderIndex + 1] = FaderInfo;
						}
						FaderCount += Faders.Num();
						Group["faders"] = FaderRows;

						sol::table MatrixCells = Lua.create_table();
						if (GroupObject)
						{
							const TArray<TScriptInterface<IDMXControlConsoleFaderGroupElement>> Elements = GroupObject->GetElements();
							int32 MatrixCellIndex = 1;
							for (const TScriptInterface<IDMXControlConsoleFaderGroupElement>& Element : Elements)
							{
								const UDMXControlConsoleFixturePatchMatrixCell* MatrixCell = Cast<UDMXControlConsoleFixturePatchMatrixCell>(Element.GetObject());
								if (!MatrixCell)
								{
									continue;
								}

								sol::table MatrixCellInfo = Lua.create_table();
								MatrixCellInfo["index"] = MatrixCellIndex;
								MatrixCellInfo["cell_id"] = MatrixCell->GetCellID();
								MatrixCellInfo["x"] = MatrixCell->GetCellX();
								MatrixCellInfo["y"] = MatrixCell->GetCellY();
								MatrixCellInfo["universe"] = MatrixCell->GetUniverseID();
								MatrixCellInfo["starting_address"] = MatrixCell->GetStartingAddress();
								MatrixCellInfo["ending_address"] = MatrixCell->GetEndingAddress();
								MatrixCellInfo["fader_count"] = MatrixCell->GetFaders().Num();

								sol::table CellFaders = Lua.create_table();
								const TArray<UDMXControlConsoleFaderBase*>& CellAttributeFaders = MatrixCell->GetFaders();
								for (int32 CellFaderIndex = 0; CellFaderIndex < CellAttributeFaders.Num(); ++CellFaderIndex)
								{
									CellFaders[CellFaderIndex + 1] = BuildFaderInfo(Lua, CellAttributeFaders[CellFaderIndex], CellFaderIndex + 1);
								}
								MatrixCellInfo["faders"] = CellFaders;
								MatrixCells[MatrixCellIndex++] = MatrixCellInfo;
							}
							MatrixCellCount += MatrixCellIndex - 1;
						}
						Group["matrix_cell_count"] = MatrixCells.size();
						Group["matrix_cells"] = MatrixCells;
						Groups[GroupIndex + 1] = Group;
					}
				}
				Row["groups"] = Groups;
				Rows[RowIndex + 1] = Row;
			}
		}
		Info["fader_count"] = FaderCount;
		Info["matrix_cell_count"] = MatrixCellCount;
		Info["rows"] = Rows;

		UDMXControlConsoleCueStack* CueStack = Data ? Data->GetCueStack() : nullptr;
		const TArray<FDMXControlConsoleCue>& Cues = CueStack ? CueStack->GetCuesArray() : TArray<FDMXControlConsoleCue>();
		Info["cue_count"] = Cues.Num();
		sol::table CueRows = Lua.create_table();
		for (int32 CueIndex = 0; CueIndex < Cues.Num(); ++CueIndex)
		{
			const FDMXControlConsoleCue& Cue = Cues[CueIndex];
			sol::table CueInfo = Lua.create_table();
			CueInfo["index"] = CueIndex + 1;
			CueInfo["id"] = TCHAR_TO_UTF8(*Cue.CueID.ToString(EGuidFormats::DigitsWithHyphens));
			CueInfo["label"] = TCHAR_TO_UTF8(*Cue.CueLabel);
			CueInfo["color"] = BuildColorTable(Lua, Cue.CueColor);
			CueInfo["stored_fader_count"] = Cue.FaderToValueMap.Num();
			CueRows[CueIndex + 1] = CueInfo;
		}
		Info["cues"] = CueRows;
		return Info;
	}

	sol::object ReturnConsoleInfo(sol::state_view Lua, UDMXControlConsole* Console)
	{
		return sol::make_object(Lua, BuildConsoleInfo(Lua, Console));
	}
}

class FNSAI_DMXControlConsoleModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildDescriptor());
		BindingHandle = FLuaBindingRegistry::Get().RegisterOwned(
			DMXControlConsoleExtensionId,
			TEXT("DMXControlConsole"),
			{
				{ TEXT("dmx_control_console(path)"), TEXT("Open a DMX Control Console asset authoring handle"), TEXT("handle") },
				{ TEXT("handle:add('row'|'raw_fader'|'cue'|'fixture_patch_group', params)"), TEXT("Add rows, raw faders, cues, or fixture-patch generated groups"), TEXT("info") },
				{ TEXT("handle:configure('console'|'group'|'fader', params)"), TEXT("Configure sending state, stop mode, groups, and raw faders"), TEXT("info") },
				{ TEXT("handle:recall_cue(label)"), TEXT("Recall a cue-stack entry into real fader values"), TEXT("info") },
				{ TEXT("handle:info()"), TEXT("Inspect rows, groups, faders, cues, and sending state"), TEXT("table") },
				{ TEXT("dmx_control_console_actor(actor)"), TEXT("Open a spawned DMX Control Console actor by label/name"), TEXT("handle") }
			},
			FLuaBindingFunc::CreateLambda([](sol::state& Lua, FLuaSessionData& Session)
		{
			Lua.set_function("dmx_control_console", [&Session](const std::string& Path, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				UDMXControlConsole* Console = LoadConsole(ToFString(Path));
				if (!Console)
				{
					Session.Log(TEXT("[FAIL] dmx_control_console -> asset not found or not UDMXControlConsole"));
					return sol::lua_nil;
				}

				sol::table Handle = LuaView.create_table();
				Handle["path"] = TCHAR_TO_UTF8(*Console->GetPathName());
				Handle["valid"] = true;

				Handle.set_function("info", [Console](sol::table, sol::this_state InnerS) -> sol::table
				{
					return BuildConsoleInfo(sol::state_view(InnerS), Console);
				});

				Handle.set_function("add", [&Session, Console](sol::table, const std::string& What, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					UDMXControlConsoleData* Data = Console ? Console->GetControlConsoleData() : nullptr;
					if (!Data)
					{
						Session.Log(TEXT("[FAIL] dmx_control_console:add -> no console data"));
						return sol::lua_nil;
					}

					const FString Kind = ToFString(What);
					const FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXControlConsole", "Add", "Add DMX Control Console Item"));
					Console->Modify();
					Data->Modify();

					if (Kind.Equals(TEXT("row"), ESearchCase::IgnoreCase))
					{
						const int32 InsertIndex = FMath::Clamp(IntOpt(Params, "index", Data->GetFaderGroupRows().Num() + 1) - 1, 0, Data->GetFaderGroupRows().Num());
						UDMXControlConsoleFaderGroupRow* Row = Data->AddFaderGroupRow(InsertIndex);
						if (Row)
						{
							if (UDMXControlConsoleFaderGroup* Group = GetGroup(Data, InsertIndex + 1, 1))
							{
								const FString Name = StringOpt(Params, "group_name", TEXT(""));
								if (!Name.IsEmpty())
								{
									Group->SetFaderGroupName(Name);
								}
							}
							Console->MarkPackageDirty();
							Session.Log(TEXT("[OK] dmx_control_console:add row"));
							return ReturnConsoleInfo(LuaInner, Console);
						}
					}
					else if (Kind.Equals(TEXT("raw_fader"), ESearchCase::IgnoreCase))
					{
						UDMXControlConsoleFaderGroup* Group = GetGroup(Data, IntOpt(Params, "row", 1), IntOpt(Params, "group", 1));
						if (!Group)
						{
							Session.Log(TEXT("[FAIL] dmx_control_console:add raw_fader -> group not found"));
							return sol::lua_nil;
						}
						UDMXControlConsoleRawFader* Fader = Group->AddRawFader();
						ConfigureFader(Fader, Params);
						Console->MarkPackageDirty();
						Session.Log(TEXT("[OK] dmx_control_console:add raw_fader"));
						return ReturnConsoleInfo(LuaInner, Console);
					}
					else if (Kind.Equals(TEXT("cue"), ESearchCase::IgnoreCase))
					{
						TArray<UDMXControlConsoleFaderBase*> Faders = Data->GetAllFaderGroups().IsEmpty()
							? TArray<UDMXControlConsoleFaderBase*>()
							: Data->GetAllFaderGroups()[0]->GetAllFaders();
						if (sol::optional<sol::table> FaderTable = Params.get<sol::optional<sol::table>>("faders"))
						{
							Faders.Reset();
							for (auto&& Pair : *FaderTable)
							{
								if (Pair.second.is<double>())
								{
									if (UDMXControlConsoleFaderBase* Fader = GetFader(Data, IntOpt(Params, "row", 1), IntOpt(Params, "group", 1), static_cast<int32>(Pair.second.as<double>())))
									{
										Faders.Add(Fader);
									}
								}
							}
						}
						UDMXControlConsoleCueStack* CueStack = Data->GetCueStack();
						if (!CueStack)
						{
							Session.Log(TEXT("[FAIL] dmx_control_console:add cue -> no cue stack"));
							return sol::lua_nil;
						}
						const FString Label = StringOpt(Params, "label", TEXT(""));
						FLinearColor Color = FLinearColor::Transparent;
						if (sol::optional<sol::table> ColorTable = Params.get<sol::optional<sol::table>>("color"))
						{
							Color = FLinearColor(
								static_cast<float>(ColorTable->get<sol::optional<double>>("r").value_or(0.0)),
								static_cast<float>(ColorTable->get<sol::optional<double>>("g").value_or(0.0)),
								static_cast<float>(ColorTable->get<sol::optional<double>>("b").value_or(0.0)),
								static_cast<float>(ColorTable->get<sol::optional<double>>("a").value_or(1.0)));
						}
						if (!CueStack->AddNewCue(Faders, Label, Color))
						{
							Session.Log(TEXT("[FAIL] dmx_control_console:add cue -> no faders to store"));
							return sol::lua_nil;
						}
						Console->MarkPackageDirty();
						Session.Log(TEXT("[OK] dmx_control_console:add cue"));
						return ReturnConsoleInfo(LuaInner, Console);
					}
					else if (Kind.Equals(TEXT("fixture_patch_group"), ESearchCase::IgnoreCase))
					{
						UDMXLibrary* Library = LoadDMXLibrary(StringOpt(Params, "dmx_library"));
						UDMXEntityFixturePatch* Patch = FindFixturePatch(Library, StringOpt(Params, "fixture_patch"));
						if (!Patch)
						{
							Session.Log(TEXT("[FAIL] dmx_control_console:add fixture_patch_group -> patch not found"));
							return sol::lua_nil;
						}

						UDMXControlConsoleFaderGroupRow* Row = GetRow(Data, IntOpt(Params, "row", Data->GetFaderGroupRows().Num()));
						if (!Row)
						{
							Row = Data->AddFaderGroupRow(Data->GetFaderGroupRows().Num());
						}
						if (!Row)
						{
							Session.Log(TEXT("[FAIL] dmx_control_console:add fixture_patch_group -> row not found"));
							return sol::lua_nil;
						}

						UDMXControlConsoleFaderGroup* Group = nullptr;
						if (Params.get<sol::optional<double>>("group"))
						{
							const TArray<UDMXControlConsoleFaderGroup*>& Groups = Row->GetFaderGroups();
							const int32 GroupIndex = IntOpt(Params, "group", 1) - 1;
							Group = Groups.IsValidIndex(GroupIndex) ? Groups[GroupIndex] : nullptr;
						}
						else
						{
							const TArray<UDMXControlConsoleFaderGroup*>& Groups = Row->GetFaderGroups();
							if (Groups.Num() == 1 && Groups[0] && !Groups[0]->HasFixturePatch() && Groups[0]->GetAllFaders().IsEmpty())
							{
								Group = Groups[0];
							}
						}
						if (!Group)
						{
							Group = Row->AddFaderGroup(Row->GetFaderGroups().Num());
						}
						if (!Group)
						{
							Session.Log(TEXT("[FAIL] dmx_control_console:add fixture_patch_group -> group not created"));
							return sol::lua_nil;
						}

						Group->GenerateFromFixturePatch(Patch);
						Console->MarkPackageDirty();
						Session.Log(TEXT("[OK] dmx_control_console:add fixture_patch_group"));
						return ReturnConsoleInfo(LuaInner, Console);
					}

					Session.Log(TEXT("[FAIL] dmx_control_console:add -> expected row, raw_fader, cue, or fixture_patch_group"));
					return sol::lua_nil;
				});

				Handle.set_function("configure", [&Session, Console](sol::table, const std::string& What, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					UDMXControlConsoleData* Data = Console ? Console->GetControlConsoleData() : nullptr;
					if (!Data)
					{
						Session.Log(TEXT("[FAIL] dmx_control_console:configure -> no console data"));
						return sol::lua_nil;
					}
					const FString Kind = ToFString(What);
					const FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXControlConsole", "Configure", "Configure DMX Control Console"));
					Console->Modify();
					Data->Modify();

					if (Kind.Equals(TEXT("console"), ESearchCase::IgnoreCase))
					{
						if (sol::optional<std::string> LibraryPath = Params.get<sol::optional<std::string>>("dmx_library"))
						{
							UDMXLibrary* Library = LoadDMXLibrary(ToFString(*LibraryPath));
							if (!SetDMXLibrary(Data, Library))
							{
								Session.Log(TEXT("[FAIL] dmx_control_console:configure console -> dmx library not found or not assignable"));
								return sol::lua_nil;
							}
						}
						if (sol::optional<std::string> StopMode = Params.get<sol::optional<std::string>>("stop_mode"))
						{
							Data->SetStopDMXMode(ParseStopMode(ToFString(*StopMode), Data->GetStopDMXMode()));
						}
						if (Params.get<sol::optional<bool>>("send"))
						{
							if (BoolOpt(Params, "send", false)) Data->StartSendingDMX();
							else Data->StopSendingDMX();
						}
						if (Params.get<sol::optional<bool>>("pause") && BoolOpt(Params, "pause", false))
						{
							Data->PauseSendingDMX();
						}
						if (Params.get<sol::optional<bool>>("generate_from_dmx_library") && BoolOpt(Params, "generate_from_dmx_library", false))
						{
							Data->GenerateFromDMXLibrary();
						}
					}
					else if (Kind.Equals(TEXT("group"), ESearchCase::IgnoreCase))
					{
						UDMXControlConsoleFaderGroup* Group = GetGroup(Data, IntOpt(Params, "row", 1), IntOpt(Params, "group", 1));
						if (!Group)
						{
							Session.Log(TEXT("[FAIL] dmx_control_console:configure group -> group not found"));
							return sol::lua_nil;
						}
						Group->Modify();
						if (sol::optional<std::string> Name = Params.get<sol::optional<std::string>>("name"))
						{
							Group->SetFaderGroupName(ToFString(*Name));
						}
						if (Params.get<sol::optional<bool>>("enabled"))
						{
							Group->SetEnabled(BoolOpt(Params, "enabled", Group->IsEnabled()));
						}
						if (sol::optional<std::string> LibraryPath = Params.get<sol::optional<std::string>>("dmx_library"))
						{
							UDMXLibrary* Library = LoadDMXLibrary(ToFString(*LibraryPath));
							UDMXEntityFixturePatch* Patch = FindFixturePatch(Library, StringOpt(Params, "fixture_patch"));
							if (!Patch)
							{
								Session.Log(TEXT("[FAIL] dmx_control_console:configure group -> fixture patch not found"));
								return sol::lua_nil;
							}
							Group->GenerateFromFixturePatch(Patch);
						}
					}
					else if (Kind.Equals(TEXT("fader"), ESearchCase::IgnoreCase))
					{
						UDMXControlConsoleFaderBase* Fader = GetFader(Data, IntOpt(Params, "row", 1), IntOpt(Params, "group", 1), IntOpt(Params, "fader", 1));
						if (!Fader)
						{
							Session.Log(TEXT("[FAIL] dmx_control_console:configure fader -> fader not found"));
							return sol::lua_nil;
						}
						ConfigureFader(Fader, Params);
					}
					else
					{
						Session.Log(TEXT("[FAIL] dmx_control_console:configure -> expected console, group, or fader"));
						return sol::lua_nil;
					}

					Console->MarkPackageDirty();
					Session.Log(TEXT("[OK] dmx_control_console:configure"));
					return ReturnConsoleInfo(LuaInner, Console);
				});

				Handle.set_function("recall_cue", [&Session, Console](sol::table, const std::string& Label, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					UDMXControlConsoleData* Data = Console ? Console->GetControlConsoleData() : nullptr;
					UDMXControlConsoleCueStack* CueStack = Data ? Data->GetCueStack() : nullptr;
					FDMXControlConsoleCue* Cue = CueStack ? CueStack->FindCue(ToFString(Label)) : nullptr;
					if (!CueStack || !Cue)
					{
						Session.Log(TEXT("[FAIL] dmx_control_console:recall_cue -> cue not found"));
						return sol::lua_nil;
					}
					CueStack->Recall(*Cue);
					Console->MarkPackageDirty();
					Session.Log(TEXT("[OK] dmx_control_console:recall_cue"));
					return ReturnConsoleInfo(LuaInner, Console);
				});

				return sol::make_object(LuaView, Handle);
			});

			Lua.set_function("dmx_control_console_actor", [&Session](const std::string& ActorId, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				UWorld* World = GetEditorWorld();
				ADMXControlConsoleActor* Actor = World ? Cast<ADMXControlConsoleActor>(NeoLuaActor::FindByNameOrLabel(World, ToFString(ActorId))) : nullptr;
				if (!Actor)
				{
					Session.Log(TEXT("[FAIL] dmx_control_console_actor -> actor not found or wrong class"));
					return sol::lua_nil;
				}
				sol::table Handle = LuaView.create_table();
				Handle["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
				Handle.set_function("set_console", [&Session, Actor](sol::table, const std::string& Path, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					UDMXControlConsole* Console = LoadConsole(ToFString(Path));
					if (!Console || !Console->GetControlConsoleData())
					{
						Session.Log(TEXT("[FAIL] dmx_control_console_actor:set_console -> console not found or has no data"));
						return sol::lua_nil;
					}
					Actor->Modify();
					Actor->SetDMXControlConsoleData(Console->GetControlConsoleData());
					Actor->MarkPackageDirty();
					sol::table Info = LuaInner.create_table();
					Info["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
					Info["has_data"] = Actor->GetControlConsoleData() != nullptr;
					Info["row_count"] = Actor->GetControlConsoleData() ? Actor->GetControlConsoleData()->GetFaderGroupRows().Num() : 0;
					Info["fader_count"] = Actor->GetControlConsoleData() && !Actor->GetControlConsoleData()->GetAllFaderGroups().IsEmpty()
						? Actor->GetControlConsoleData()->GetAllFaderGroups()[0]->GetAllFaders().Num()
						: 0;
					Session.Log(TEXT("[OK] dmx_control_console_actor:set_console"));
					return sol::make_object(LuaInner, Info);
				});
				return sol::make_object(LuaView, Handle);
			});
		}));
	}

	virtual void ShutdownModule() override
	{
		FLuaBindingRegistry::Get().Unregister(BindingHandle.RegistrationId);
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(DMXControlConsoleExtensionId);
	}

private:
	FNeoStackExtensionHandle BindingHandle;
};

IMPLEMENT_MODULE(FNSAI_DMXControlConsoleModule, NSAI_DMXControlConsole_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDMXControlConsoleIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDMXControlConsoleIntegrationUnavailableModule, NSAI_DMXControlConsole_Integration)
#endif
