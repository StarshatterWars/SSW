#ifndef WITH_NSAI_DMXPROTOCOL_INTEGRATION
#define WITH_NSAI_DMXPROTOCOL_INTEGRATION 0
#endif
#if WITH_NSAI_DMXPROTOCOL_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaBindingRegistry.h"

#include "DMXAttribute.h"
#include "DMXProtocolBlueprintLibrary.h"
#include "DMXProtocolSettings.h"
#include "DMXProtocolTypes.h"
#include "IO/DMXInputPortConfig.h"
#include "IO/DMXInputPortReference.h"
#include "IO/DMXOutputPortConfig.h"
#include "IO/DMXOutputPortReference.h"
#include "Misc/FrameRate.h"
#include "ScopedTransaction.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* DMXProtocolExtensionId = TEXT("neostack.dmx_protocol");

	FNeoStackExtensionDescriptor BuildDMXProtocolDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DMXProtocolExtensionId;
		Descriptor.DisplayName = TEXT("DMX Protocol");
		Descriptor.ModuleName = TEXT("NSAI_DMXProtocol_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("dmx");
		Descriptor.Description = TEXT("Author DMX protocol settings and port configuration from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("dmx"), TEXT("protocol"), TEXT("settings") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	FString StringOpt(sol::table Table, const char* Key, const TCHAR* DefaultValue = TEXT(""))
	{
		if (sol::optional<std::string> Value = Table.get<sol::optional<std::string>>(Key))
		{
			return UTF8_TO_TCHAR(Value->c_str());
		}
		return DefaultValue;
	}

	FName NameOpt(sol::table Table, const char* Key, const FName& DefaultValue)
	{
		const FString Value = StringOpt(Table, Key, *DefaultValue.ToString());
		return Value.IsEmpty() ? DefaultValue : FName(*Value);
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

	EDMXCommunicationType ParseCommunicationType(const FString& Value, EDMXCommunicationType DefaultValue)
	{
		if (Value.Equals(TEXT("Broadcast"), ESearchCase::IgnoreCase)) return EDMXCommunicationType::Broadcast;
		if (Value.Equals(TEXT("Unicast"), ESearchCase::IgnoreCase)) return EDMXCommunicationType::Unicast;
		if (Value.Equals(TEXT("Multicast"), ESearchCase::IgnoreCase)) return EDMXCommunicationType::Multicast;
		if (Value.Equals(TEXT("InternalOnly"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("Internal"), ESearchCase::IgnoreCase)) return EDMXCommunicationType::InternalOnly;
		return DefaultValue;
	}

	const char* CommunicationTypeName(EDMXCommunicationType Type)
	{
		switch (Type)
		{
		case EDMXCommunicationType::Broadcast: return "Broadcast";
		case EDMXCommunicationType::Unicast: return "Unicast";
		case EDMXCommunicationType::Multicast: return "Multicast";
		case EDMXCommunicationType::InternalOnly: return "InternalOnly";
		default: return "Unknown";
		}
	}

	EDMXPortPriorityStrategy ParsePriorityStrategy(const FString& Value, EDMXPortPriorityStrategy DefaultValue)
	{
		if (Value.Equals(TEXT("None"), ESearchCase::IgnoreCase)) return EDMXPortPriorityStrategy::None;
		if (Value.Equals(TEXT("Equal"), ESearchCase::IgnoreCase)) return EDMXPortPriorityStrategy::Equal;
		if (Value.Equals(TEXT("HigherThan"), ESearchCase::IgnoreCase)) return EDMXPortPriorityStrategy::HigherThan;
		if (Value.Equals(TEXT("LowerThan"), ESearchCase::IgnoreCase)) return EDMXPortPriorityStrategy::LowerThan;
		if (Value.Equals(TEXT("Highest"), ESearchCase::IgnoreCase)) return EDMXPortPriorityStrategy::Highest;
		if (Value.Equals(TEXT("Lowest"), ESearchCase::IgnoreCase)) return EDMXPortPriorityStrategy::Lowest;
		return DefaultValue;
	}

	const char* PriorityStrategyName(EDMXPortPriorityStrategy Strategy)
	{
		switch (Strategy)
		{
		case EDMXPortPriorityStrategy::None: return "None";
		case EDMXPortPriorityStrategy::Equal: return "Equal";
		case EDMXPortPriorityStrategy::HigherThan: return "HigherThan";
		case EDMXPortPriorityStrategy::LowerThan: return "LowerThan";
		case EDMXPortPriorityStrategy::Highest: return "Highest";
		case EDMXPortPriorityStrategy::Lowest: return "Lowest";
		default: return "Unknown";
		}
	}

	bool SetSettingsBoolProperty(UDMXProtocolSettings* Settings, FName PropertyName, bool bValue)
	{
		if (!Settings)
		{
			return false;
		}
		FBoolProperty* Property = FindFProperty<FBoolProperty>(UDMXProtocolSettings::StaticClass(), PropertyName);
		if (!Property)
		{
			return false;
		}

		Settings->Modify();
		Settings->PreEditChange(Property);
		Property->SetPropertyValue_InContainer(Settings, bValue);
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Settings->PostEditChangeProperty(Event);
		return true;
	}

	void NotifySettingsProperty(UDMXProtocolSettings* Settings, FName PropertyName, EPropertyChangeType::Type ChangeType = EPropertyChangeType::ValueSet)
	{
		if (!Settings)
		{
			return;
		}
		FProperty* Property = FindFProperty<FProperty>(UDMXProtocolSettings::StaticClass(), PropertyName);
		Settings->Modify();
		if (Property)
		{
			Settings->PreEditChange(Property);
			FPropertyChangedEvent Event(Property, ChangeType);
			Settings->PostEditChangeProperty(Event);
		}
		else
		{
			Settings->PostEditChange();
		}
	}

	sol::table BuildFrameRate(sol::state_view Lua, const FFrameRate& Rate)
	{
		sol::table Row = Lua.create_table();
		Row["numerator"] = Rate.Numerator;
		Row["denominator"] = Rate.Denominator;
		return Row;
	}

	FFrameRate ParseFrameRate(sol::table Table, const FFrameRate& DefaultValue)
	{
		if (sol::optional<sol::table> Rate = Table.get<sol::optional<sol::table>>("delay_frame_rate"))
		{
			return FFrameRate(
				IntOpt(*Rate, "numerator", DefaultValue.Numerator, 1),
				IntOpt(*Rate, "denominator", DefaultValue.Denominator, 1));
		}
		return DefaultValue;
	}

	sol::table BuildInputPort(sol::state_view Lua, const FDMXInputPortConfig& Port)
	{
		sol::table Row = Lua.create_table();
		Row["name"] = TCHAR_TO_UTF8(*Port.GetPortName());
		Row["protocol"] = TCHAR_TO_UTF8(*Port.GetProtocolName().ToString());
		Row["communication_type"] = CommunicationTypeName(Port.GetCommunicationType());
		Row["auto_complete_device_address_enabled"] = Port.IsAutoCompleteDeviceAddressEnabled();
		Row["auto_complete_device_address"] = TCHAR_TO_UTF8(*Port.GetAutoCompleteDeviceAddress());
		Row["device_address"] = TCHAR_TO_UTF8(*Port.GetDeviceAddress());
			Row["local_universe_start"] = Port.GetLocalUniverseStart();
			Row["num_universes"] = Port.GetNumUniverses();
			Row["extern_universe_start"] = Port.GetExternUniverseStart();
			Row["priority_strategy"] = PriorityStrategyName(Port.GetPortPriorityStrategy());
			Row["priority"] = Port.GetPriority();
		Row["guid"] = TCHAR_TO_UTF8(*Port.GetPortGuid().ToString(EGuidFormats::Digits));
		return Row;
	}

	sol::table BuildOutputPort(sol::state_view Lua, const FDMXOutputPortConfig& Port)
	{
		sol::table Row = Lua.create_table();
			Row["name"] = TCHAR_TO_UTF8(*Port.GetPortName());
			Row["protocol"] = TCHAR_TO_UTF8(*Port.GetProtocolName().ToString());
			Row["communication_type"] = CommunicationTypeName(Port.GetCommunicationType());
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
			Row["time_to_live"] = static_cast<int32>(Port.GetTimeToLive());
#endif
			Row["auto_complete_device_address_enabled"] = Port.IsAutoCompleteDeviceAddressEnabled();
		Row["auto_complete_device_address"] = TCHAR_TO_UTF8(*Port.GetAutoCompleteDeviceAddress());
		Row["device_address"] = TCHAR_TO_UTF8(*Port.GetDeviceAddress());
		Row["loopback_to_engine"] = Port.NeedsLoopbackToEngine();
		Row["local_universe_start"] = Port.GetLocalUniverseStart();
		Row["num_universes"] = Port.GetNumUniverses();
		Row["extern_universe_start"] = Port.GetExternUniverseStart();
		Row["priority"] = Port.GetPriority();
		Row["delay"] = Port.GetDelay();
		Row["delay_frame_rate"] = BuildFrameRate(Lua, Port.GetDelayFrameRate());
		Row["guid"] = TCHAR_TO_UTF8(*Port.GetPortGuid().ToString(EGuidFormats::Digits));

		sol::table Destinations = Lua.create_table();
		int32 Index = 1;
		for (const FDMXOutputPortDestinationAddress& Address : Port.GetDestinationAddresses())
		{
			Destinations[Index++] = TCHAR_TO_UTF8(*Address.DestinationAddressString);
		}
		Row["destination_addresses"] = Destinations;
		Row["destination_address_count"] = Port.GetDestinationAddresses().Num();
		return Row;
	}

	const FDMXInputPortConfig* FindInputPortByName(const UDMXProtocolSettings* Settings, const FString& PortName)
	{
		if (!Settings)
		{
			return nullptr;
		}
		return Settings->InputPortConfigs.FindByPredicate([&PortName](const FDMXInputPortConfig& Port)
		{
			return Port.GetPortName().Equals(PortName, ESearchCase::CaseSensitive);
		});
	}

	const FDMXOutputPortConfig* FindOutputPortByName(const UDMXProtocolSettings* Settings, const FString& PortName)
	{
		if (!Settings)
		{
			return nullptr;
		}
		return Settings->OutputPortConfigs.FindByPredicate([&PortName](const FDMXOutputPortConfig& Port)
		{
			return Port.GetPortName().Equals(PortName, ESearchCase::CaseSensitive);
		});
	}

	sol::table BuildInputPortReference(sol::state_view Lua, const FDMXInputPortConfig& Port, bool bEnabled)
	{
		FDMXInputPortReference Reference(Port.GetPortGuid(), bEnabled);
		FString ExportedText;
		FDMXInputPortReference::StaticStruct()->ExportText(ExportedText, &Reference, nullptr, nullptr, PPF_None, nullptr);

		FDMXInputPortReference Imported;
		FDMXInputPortReference::StaticStruct()->ImportText(*ExportedText, &Imported, nullptr, PPF_None, nullptr, TEXT("FDMXInputPortReference"));

		sol::table Row = Lua.create_table();
		Row["port_name"] = TCHAR_TO_UTF8(*Port.GetPortName());
		Row["guid"] = TCHAR_TO_UTF8(*Reference.GetPortGuid().ToString(EGuidFormats::Digits));
		Row["enabled"] = Reference.IsEnabledFlagSet();
		Row["text"] = TCHAR_TO_UTF8(*ExportedText);
		Row["roundtrip_guid"] = TCHAR_TO_UTF8(*Imported.GetPortGuid().ToString(EGuidFormats::Digits));
		Row["roundtrip_enabled"] = Imported.IsEnabledFlagSet();
		return Row;
	}

	sol::table BuildOutputPortReference(sol::state_view Lua, const FDMXOutputPortConfig& Port, bool bEnabled)
	{
		FDMXOutputPortReference Reference(Port.GetPortGuid(), bEnabled);
		FString ExportedText;
		FDMXOutputPortReference::StaticStruct()->ExportText(ExportedText, &Reference, nullptr, nullptr, PPF_None, nullptr);

		FDMXOutputPortReference Imported;
		FDMXOutputPortReference::StaticStruct()->ImportText(*ExportedText, &Imported, nullptr, PPF_None, nullptr, TEXT("FDMXOutputPortReference"));

		sol::table Row = Lua.create_table();
		Row["port_name"] = TCHAR_TO_UTF8(*Port.GetPortName());
		Row["guid"] = TCHAR_TO_UTF8(*Reference.GetPortGuid().ToString(EGuidFormats::Digits));
		Row["enabled"] = Reference.IsEnabledFlagSet();
		Row["text"] = TCHAR_TO_UTF8(*ExportedText);
		Row["roundtrip_guid"] = TCHAR_TO_UTF8(*Imported.GetPortGuid().ToString(EGuidFormats::Digits));
		Row["roundtrip_enabled"] = Imported.IsEnabledFlagSet();
		return Row;
	}

	sol::table BuildInfo(sol::state_view Lua)
	{
		UDMXProtocolSettings* Settings = GetMutableDefault<UDMXProtocolSettings>();
		sol::table Info = Lua.create_table();
		Info["valid"] = Settings != nullptr;
		if (!Settings)
		{
			return Info;
		}

		Info["sending_refresh_rate"] = static_cast<int32>(Settings->SendingRefreshRate);
		Info["send_enabled"] = Settings->IsSendDMXEnabled();
		Info["receive_enabled"] = Settings->IsReceiveDMXEnabled();
#if WITH_EDITOR
		Info["all_fixture_patches_receive_dmx_in_editor"] = Settings->ShouldAllFixturePatchesReceiveDMXInEditor();
#endif

		sol::table InputPorts = Lua.create_table();
		for (int32 Index = 0; Index < Settings->InputPortConfigs.Num(); ++Index)
		{
			InputPorts[Index + 1] = BuildInputPort(Lua, Settings->InputPortConfigs[Index]);
		}
		Info["input_ports"] = InputPorts;
		Info["input_port_count"] = Settings->InputPortConfigs.Num();

		sol::table OutputPorts = Lua.create_table();
		for (int32 Index = 0; Index < Settings->OutputPortConfigs.Num(); ++Index)
		{
			OutputPorts[Index + 1] = BuildOutputPort(Lua, Settings->OutputPortConfigs[Index]);
		}
		Info["output_ports"] = OutputPorts;
		Info["output_port_count"] = Settings->OutputPortConfigs.Num();

		sol::table Categories = Lua.create_table();
		int32 CategoryIndex = 1;
		for (const FName& Category : Settings->FixtureCategories)
		{
			Categories[CategoryIndex++] = TCHAR_TO_UTF8(*Category.ToString());
		}
		Info["fixture_categories"] = Categories;
		Info["fixture_category_count"] = Settings->FixtureCategories.Num();

		sol::table Attributes = Lua.create_table();
		int32 AttributeIndex = 1;
		for (const FDMXAttribute& Attribute : Settings->Attributes)
		{
			sol::table Row = Lua.create_table();
			Row["name"] = TCHAR_TO_UTF8(*Attribute.Name.ToString());
			Row["keywords"] = TCHAR_TO_UTF8(*Attribute.Keywords);
			Attributes[AttributeIndex++] = Row;
		}
		Info["attributes"] = Attributes;
		Info["attribute_count"] = Settings->Attributes.Num();
		return Info;
	}

	FGuid ParseGuidOrNew(sol::table Table)
	{
		if (sol::optional<std::string> GuidStr = Table.get<sol::optional<std::string>>("guid"))
		{
			FGuid Guid;
			if (FGuid::Parse(UTF8_TO_TCHAR(GuidStr->c_str()), Guid) && Guid.IsValid())
			{
				return Guid;
			}
		}
		return FGuid::NewGuid();
	}

	FDMXInputPortConfig MakeInputPort(sol::table Row)
	{
		FDMXInputPortConfigParams Params;
		Params.PortName = StringOpt(Row, "name", TEXT("NSAI Input"));
		Params.ProtocolName = NameOpt(Row, "protocol", FDMXProtocolModule::DefaultProtocolArtNetName);
		Params.CommunicationType = ParseCommunicationType(StringOpt(Row, "communication_type", TEXT("InternalOnly")), EDMXCommunicationType::InternalOnly);
		Params.bAutoCompleteDeviceAddressEnabled = BoolOpt(Row, "auto_complete_device_address_enabled", false);
		Params.AutoCompleteDeviceAddress = StringOpt(Row, "auto_complete_device_address", TEXT("192.*"));
		Params.DeviceAddress = StringOpt(Row, "device_address", TEXT("127.0.0.1"));
		Params.LocalUniverseStart = IntOpt(Row, "local_universe_start", 1, 1);
		Params.NumUniverses = IntOpt(Row, "num_universes", 1, 1);
		Params.ExternUniverseStart = IntOpt(Row, "extern_universe_start", Params.LocalUniverseStart, 0);
		Params.PriorityStrategy = ParsePriorityStrategy(StringOpt(Row, "priority_strategy", TEXT("Highest")), EDMXPortPriorityStrategy::Highest);
		Params.Priority = IntOpt(Row, "priority", 0);

		FDMXInputPortConfig Port(ParseGuidOrNew(Row), Params);
		Port.MakeValid();
		return Port;
	}

	FDMXOutputPortConfig MakeOutputPort(sol::table Row)
	{
		FDMXOutputPortConfigParams Params;
			Params.PortName = StringOpt(Row, "name", TEXT("NSAI Output"));
			Params.ProtocolName = NameOpt(Row, "protocol", FDMXProtocolModule::DefaultProtocolArtNetName);
			Params.CommunicationType = ParseCommunicationType(StringOpt(Row, "communication_type", TEXT("InternalOnly")), EDMXCommunicationType::InternalOnly);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
			Params.TimeToLive = static_cast<uint8>(IntOpt(Row, "time_to_live", 1, 1, 255));
#endif
			Params.bAutoCompleteDeviceAddressEnabled = BoolOpt(Row, "auto_complete_device_address_enabled", false);
		Params.AutoCompleteDeviceAddress = StringOpt(Row, "auto_complete_device_address", TEXT("192.*"));
		Params.DeviceAddress = StringOpt(Row, "device_address", TEXT("127.0.0.1"));
		Params.bLoopbackToEngine = BoolOpt(Row, "loopback_to_engine", true);
		Params.LocalUniverseStart = IntOpt(Row, "local_universe_start", 1, 1);
		Params.NumUniverses = IntOpt(Row, "num_universes", 1, 1);
		Params.ExternUniverseStart = IntOpt(Row, "extern_universe_start", Params.LocalUniverseStart, 0);
		Params.Priority = IntOpt(Row, "priority", 100);
		Params.Delay = FMath::Max(0.0, DoubleOpt(Row, "delay", 0.0));
		Params.DelayFrameRate = ParseFrameRate(Row, FFrameRate(24, 1));

		if (sol::optional<sol::table> Destinations = Row.get<sol::optional<sol::table>>("destination_addresses"))
		{
			for (auto&& Entry : *Destinations)
			{
				if (Entry.second.is<std::string>())
				{
					const FString Address = UTF8_TO_TCHAR(Entry.second.as<std::string>().c_str());
					if (!Address.IsEmpty())
					{
						Params.DestinationAddresses.Add(FDMXOutputPortDestinationAddress(Address));
					}
				}
			}
		}

		FDMXOutputPortConfig Port(ParseGuidOrNew(Row), Params);
		Port.MakeValid();
		return Port;
	}

	void BindDMXProtocolLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("dmx_protocol_settings", [&Session](sol::this_state State) -> sol::object
		{
			sol::state_view LuaView(State);
			sol::table Handle = LuaView.create_table();

			Handle.set_function("info", [](sol::table /*Self*/, sol::this_state S) -> sol::table
			{
				return BuildInfo(sol::state_view(S));
			});

			Handle.set_function("configure", [&Session](sol::table /*Self*/, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaState(S);
				UDMXProtocolSettings* Settings = GetMutableDefault<UDMXProtocolSettings>();
				if (!Settings)
				{
					Session.Log(TEXT("[FAIL] dmx_protocol_settings.configure -> settings unavailable"));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXProtocol", "ConfigureDMXProtocolSettings", "NeoStack: Configure DMX Protocol Settings"));
				bool bChanged = false;

				if (sol::optional<double> Rate = Options.get<sol::optional<double>>("sending_refresh_rate"))
				{
					Settings->SendingRefreshRate = static_cast<uint32>(FMath::Clamp(static_cast<int32>(*Rate), 1, 1000));
					NotifySettingsProperty(Settings, GET_MEMBER_NAME_CHECKED(UDMXProtocolSettings, SendingRefreshRate));
					bChanged = true;
				}
				if (sol::optional<bool> Send = Options.get<sol::optional<bool>>("default_send_enabled"))
				{
					SetSettingsBoolProperty(Settings, UDMXProtocolSettings::GetDefaultSendDMXEnabledPropertyName(), *Send);
					UDMXProtocolBlueprintLibrary::SetSendDMXEnabled(*Send, true);
					bChanged = true;
				}
				if (sol::optional<bool> Receive = Options.get<sol::optional<bool>>("default_receive_enabled"))
				{
					SetSettingsBoolProperty(Settings, UDMXProtocolSettings::GetDefaultReceiveDMXEnabledPropertyName(), *Receive);
					UDMXProtocolBlueprintLibrary::SetReceiveDMXEnabled(*Receive, true);
					bChanged = true;
				}
#if WITH_EDITOR
				if (sol::optional<bool> AllReceive = Options.get<sol::optional<bool>>("all_fixture_patches_receive_dmx_in_editor"))
				{
					SetSettingsBoolProperty(Settings, UDMXProtocolSettings::GetAllFixturePatchesReceiveDMXInEditorPropertyName(), *AllReceive);
					bChanged = true;
				}
#endif
				if (sol::optional<sol::table> Inputs = Options.get<sol::optional<sol::table>>("input_ports"))
				{
					Settings->InputPortConfigs.Reset();
					for (auto&& Entry : *Inputs)
					{
						if (Entry.second.is<sol::table>())
						{
							Settings->InputPortConfigs.Add(MakeInputPort(Entry.second.as<sol::table>()));
						}
					}
					NotifySettingsProperty(Settings, GET_MEMBER_NAME_CHECKED(UDMXProtocolSettings, InputPortConfigs), EPropertyChangeType::ArrayAdd);
					bChanged = true;
				}
				if (sol::optional<sol::table> Outputs = Options.get<sol::optional<sol::table>>("output_ports"))
				{
					Settings->OutputPortConfigs.Reset();
					for (auto&& Entry : *Outputs)
					{
						if (Entry.second.is<sol::table>())
						{
							Settings->OutputPortConfigs.Add(MakeOutputPort(Entry.second.as<sol::table>()));
						}
					}
					NotifySettingsProperty(Settings, GET_MEMBER_NAME_CHECKED(UDMXProtocolSettings, OutputPortConfigs), EPropertyChangeType::ArrayAdd);
					bChanged = true;
				}
				if (sol::optional<sol::table> Categories = Options.get<sol::optional<sol::table>>("fixture_categories"))
				{
					Settings->FixtureCategories.Reset();
					for (auto&& Entry : *Categories)
					{
						if (Entry.second.is<std::string>())
						{
							Settings->FixtureCategories.Add(FName(UTF8_TO_TCHAR(Entry.second.as<std::string>().c_str())));
						}
					}
					NotifySettingsProperty(Settings, GET_MEMBER_NAME_CHECKED(UDMXProtocolSettings, FixtureCategories));
					bChanged = true;
				}
				if (sol::optional<sol::table> Attributes = Options.get<sol::optional<sol::table>>("attributes"))
				{
					Settings->Attributes.Reset();
					for (auto&& Entry : *Attributes)
					{
						if (!Entry.second.is<sol::table>())
						{
							continue;
						}
						sol::table Row = Entry.second.as<sol::table>();
						FDMXAttribute Attribute;
						Attribute.Name = NameOpt(Row, "name", NAME_None);
						Attribute.Keywords = StringOpt(Row, "keywords");
						Attribute.CleanupKeywords();
						if (!Attribute.Name.IsNone())
						{
							Settings->Attributes.Add(Attribute);
						}
					}
					NotifySettingsProperty(Settings, GET_MEMBER_NAME_CHECKED(UDMXProtocolSettings, Attributes));
					bChanged = true;
				}

				if (bChanged)
				{
					Settings->MarkPackageDirty();
				}
				Session.Log(FString::Printf(TEXT("[OK] dmx_protocol_settings.configure -> %s"), bChanged ? TEXT("changed") : TEXT("no changes")));
				return sol::make_object(LuaState, BuildInfo(LuaState));
			});

			Handle.set_function("port_references", [&Session](sol::table /*Self*/, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaState(S);
				const UDMXProtocolSettings* Settings = GetDefault<UDMXProtocolSettings>();
				if (!Settings)
				{
					Session.Log(TEXT("[FAIL] dmx_protocol_settings.port_references -> settings unavailable"));
					return sol::lua_nil;
				}

				const FString InputPortName = StringOpt(Options, "input_port");
				const FString OutputPortName = StringOpt(Options, "output_port");
				const bool bInputEnabled = BoolOpt(Options, "input_enabled", true);
				const bool bOutputEnabled = BoolOpt(Options, "output_enabled", true);

				sol::table Result = LuaState.create_table();
				if (!InputPortName.IsEmpty())
				{
					const FDMXInputPortConfig* InputPort = FindInputPortByName(Settings, InputPortName);
					if (!InputPort)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] dmx_protocol_settings.port_references -> input port not found: %s"), *InputPortName));
						return sol::lua_nil;
					}
					Result["input"] = BuildInputPortReference(LuaState, *InputPort, bInputEnabled);
				}
				if (!OutputPortName.IsEmpty())
				{
					const FDMXOutputPortConfig* OutputPort = FindOutputPortByName(Settings, OutputPortName);
					if (!OutputPort)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] dmx_protocol_settings.port_references -> output port not found: %s"), *OutputPortName));
						return sol::lua_nil;
					}
					Result["output"] = BuildOutputPortReference(LuaState, *OutputPort, bOutputEnabled);
				}

				Session.Log(TEXT("[OK] dmx_protocol_settings.port_references"));
				return sol::make_object(LuaState, Result);
			});

			return sol::make_object(State, Handle);
		});
	}
}

class FNSAI_DMXProtocolModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildDMXProtocolDescriptor());
		Registrar.RegisterLuaBinding(
			DMXProtocolExtensionId,
			TEXT("DMXProtocol"),
			{
				{ TEXT("dmx_protocol_settings()"), TEXT("Open DMX Protocol settings authoring handle"), TEXT("handle") },
			},
			FLuaBindingFunc::CreateStatic(&BindDMXProtocolLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(DMXProtocolExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_DMXProtocolModule, NSAI_DMXProtocol_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDMXProtocolIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDMXProtocolIntegrationUnavailableModule, NSAI_DMXProtocol_Integration)
#endif
