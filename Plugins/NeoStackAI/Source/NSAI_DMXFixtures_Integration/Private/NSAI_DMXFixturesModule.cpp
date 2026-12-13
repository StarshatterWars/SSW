#ifndef WITH_NSAI_DMXFIXTURES_INTEGRATION
#define WITH_NSAI_DMXFIXTURES_INTEGRATION 0
#endif
#if WITH_NSAI_DMXFIXTURES_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"

#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "DMXAttribute.h"
#include "DMXFixtureActor.h"
#include "DMXFixtureActorMatrix.h"
#include "DMXFixtureComponentColor.h"
#include "DMXFixtureComponentDouble.h"
#include "DMXFixtureComponentSingle.h"
#include "DMXTypes.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ProceduralMeshComponent.h"
#include "ScopedTransaction.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* DMXFixturesExtensionId = TEXT("neostack.dmx_fixtures");

	FNeoStackExtensionDescriptor BuildDMXFixturesDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DMXFixturesExtensionId;
		Descriptor.DisplayName = TEXT("DMX Fixtures");
		Descriptor.ModuleName = TEXT("NSAI_DMXFixtures_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("dmx");
		Descriptor.Description = TEXT("Author DMX Fixture actors and fixture components from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("dmx"), TEXT("fixtures"), TEXT("actors") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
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

	float FloatOpt(sol::table Table, const char* Key, float DefaultValue)
	{
		return static_cast<float>(Table.get<sol::optional<double>>(Key).value_or(DefaultValue));
	}

	bool BoolOpt(sol::table Table, const char* Key, bool DefaultValue)
	{
		return Table.get<sol::optional<bool>>(Key).value_or(DefaultValue);
	}

	ADMXFixtureActorBase* FindFixtureActor(const FString& ActorId)
	{
		UWorld* World = GetEditorWorld();
		AActor* Actor = World && !ActorId.IsEmpty() ? NeoLuaActor::FindByNameOrLabel(World, ActorId) : nullptr;
		return Cast<ADMXFixtureActorBase>(Actor);
	}

	UDMXFixtureComponent* FindFixtureComponent(ADMXFixtureActorBase* Actor, const FString& ComponentName)
	{
		if (!Actor)
		{
			return nullptr;
		}

		for (UDMXFixtureComponent* Component : TInlineComponentArray<UDMXFixtureComponent*>(Actor))
		{
			if (Component &&
				(Component->GetName().Equals(ComponentName, ESearchCase::IgnoreCase) ||
				Component->GetClass()->GetName().Equals(ComponentName, ESearchCase::IgnoreCase)))
			{
				return Component;
			}
		}
		return nullptr;
	}

	EDMXFixtureQualityLevel ParseQuality(const FString& Value, EDMXFixtureQualityLevel DefaultValue)
	{
		if (Value.Equals(TEXT("low"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("LowQuality"), ESearchCase::IgnoreCase)) return LowQuality;
		if (Value.Equals(TEXT("medium"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("MediumQuality"), ESearchCase::IgnoreCase)) return MediumQuality;
		if (Value.Equals(TEXT("high"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("HighQuality"), ESearchCase::IgnoreCase)) return HighQuality;
		if (Value.Equals(TEXT("ultra"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("UltraQuality"), ESearchCase::IgnoreCase)) return UltraQuality;
		if (Value.Equals(TEXT("custom"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("Custom"), ESearchCase::IgnoreCase)) return Custom;
		return DefaultValue;
	}

	const char* QualityName(EDMXFixtureQualityLevel Quality)
	{
		switch (Quality)
		{
		case LowQuality: return "LowQuality";
		case MediumQuality: return "MediumQuality";
		case HighQuality: return "HighQuality";
		case UltraQuality: return "UltraQuality";
		case Custom: return "Custom";
		default: return "Unknown";
		}
	}

	void SetChannelData(FDMXChannelData& Channel, sol::table Params, const char* Prefix, const TCHAR* DefaultName)
	{
		const FString NameKey = FString::Printf(TEXT("%sname"), ANSI_TO_TCHAR(Prefix));
		const FString MinKey = FString::Printf(TEXT("%smin"), ANSI_TO_TCHAR(Prefix));
		const FString MaxKey = FString::Printf(TEXT("%smax"), ANSI_TO_TCHAR(Prefix));
		const FString DefaultKey = FString::Printf(TEXT("%sdefault"), ANSI_TO_TCHAR(Prefix));

		const FString AttributeName = StringOpt(Params, TCHAR_TO_ANSI(*NameKey), DefaultName);
		Channel.Name = FDMXAttributeName(*AttributeName);
		Channel.MinValue = FloatOpt(Params, TCHAR_TO_ANSI(*MinKey), Channel.MinValue);
		Channel.MaxValue = FloatOpt(Params, TCHAR_TO_ANSI(*MaxKey), Channel.MaxValue);
		Channel.DefaultValue = FloatOpt(Params, TCHAR_TO_ANSI(*DefaultKey), Channel.DefaultValue);
	}

	void SetFixtureCommon(UDMXFixtureComponent* Component, sol::table Params)
	{
		if (Params.get<sol::optional<bool>>("enabled")) Component->bIsEnabled = BoolOpt(Params, "enabled", Component->bIsEnabled);
		if (Params.get<sol::optional<double>>("skip_threshold")) Component->SkipThreshold = FloatOpt(Params, "skip_threshold", Component->SkipThreshold);
		if (Params.get<sol::optional<bool>>("use_interpolation")) Component->bUseInterpolation = BoolOpt(Params, "use_interpolation", Component->bUseInterpolation);
		if (Params.get<sol::optional<double>>("interpolation_scale")) Component->InterpolationScale = FloatOpt(Params, "interpolation_scale", Component->InterpolationScale);
		if (Params.get<sol::optional<bool>>("using_matrix_data")) Component->bUsingMatrixData = BoolOpt(Params, "using_matrix_data", Component->bUsingMatrixData);
	}

	UClass* ComponentClassForType(const FString& Type)
	{
		if (Type.Equals(TEXT("single"), ESearchCase::IgnoreCase)) return UDMXFixtureComponentSingle::StaticClass();
		if (Type.Equals(TEXT("double"), ESearchCase::IgnoreCase)) return UDMXFixtureComponentDouble::StaticClass();
		if (Type.Equals(TEXT("color"), ESearchCase::IgnoreCase)) return UDMXFixtureComponentColor::StaticClass();
		return nullptr;
	}

	const char* ComponentKind(UDMXFixtureComponent* Component)
	{
		if (Cast<UDMXFixtureComponentSingle>(Component)) return "single";
		if (Cast<UDMXFixtureComponentDouble>(Component)) return "double";
		if (Cast<UDMXFixtureComponentColor>(Component)) return "color";
		return "unknown";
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

	sol::table BuildBytePreview(sol::state_view Lua, const TArray<uint8>& Bytes, int32 MaxBytes = 16)
	{
		sol::table Table = Lua.create_table();
		const int32 Count = FMath::Min(Bytes.Num(), MaxBytes);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Table[Index + 1] = static_cast<int32>(Bytes[Index]);
		}
		return Table;
	}

	sol::table BuildComponentInfo(sol::state_view Lua, UDMXFixtureComponent* Component)
	{
		sol::table Info = Lua.create_table();
		if (!Component)
		{
			return Info;
		}

		Info["name"] = TCHAR_TO_UTF8(*Component->GetName());
		Info["class"] = TCHAR_TO_UTF8(*Component->GetClass()->GetName());
		Info["kind"] = ComponentKind(Component);
		Info["enabled"] = Component->bIsEnabled;
		Info["skip_threshold"] = Component->SkipThreshold;
		Info["use_interpolation"] = Component->bUseInterpolation;
		Info["interpolation_scale"] = Component->InterpolationScale;
		Info["using_matrix_data"] = Component->bUsingMatrixData;
		Info["cell_count"] = Component->Cells.Num();
		Info["current_cell_valid"] = Component->CurrentCell != nullptr;

		TArray<FName> Supported;
		Component->GetSupportedDMXAttributes(Supported);
		sol::table SupportedTable = Lua.create_table();
		for (int32 Index = 0; Index < Supported.Num(); ++Index)
		{
			SupportedTable[Index + 1] = TCHAR_TO_UTF8(*Supported[Index].ToString());
		}
		Info["supported_attributes"] = SupportedTable;

		if (UDMXFixtureComponentSingle* Single = Cast<UDMXFixtureComponentSingle>(Component))
		{
			Info["channel_name"] = TCHAR_TO_UTF8(*Single->DMXChannel.Name.Name.ToString());
			Info["min"] = Single->DMXChannel.MinValue;
			Info["max"] = Single->DMXChannel.MaxValue;
			Info["default"] = Single->DMXChannel.DefaultValue;
			Info["target"] = Single->GetDMXTargetValue();
			Info["interpolated"] = Single->GetDMXInterpolatedValue();
			Info["interpolation_done"] = Single->IsDMXInterpolationDone();
		}
		else if (UDMXFixtureComponentDouble* Double = Cast<UDMXFixtureComponentDouble>(Component))
		{
			Info["channel1_name"] = TCHAR_TO_UTF8(*Double->DMXChannel1.Name.Name.ToString());
			Info["channel1_min"] = Double->DMXChannel1.MinValue;
			Info["channel1_max"] = Double->DMXChannel1.MaxValue;
			Info["channel1_default"] = Double->DMXChannel1.DefaultValue;
			Info["channel1_target"] = Double->GetDMXTargetValue(0);
			Info["channel2_name"] = TCHAR_TO_UTF8(*Double->DMXChannel2.Name.Name.ToString());
			Info["channel2_min"] = Double->DMXChannel2.MinValue;
			Info["channel2_max"] = Double->DMXChannel2.MaxValue;
			Info["channel2_default"] = Double->DMXChannel2.DefaultValue;
			Info["channel2_target"] = Double->GetDMXTargetValue(1);
		}
		else if (UDMXFixtureComponentColor* Color = Cast<UDMXFixtureComponentColor>(Component))
		{
			Info["channel1_name"] = TCHAR_TO_UTF8(*Color->DMXChannel1.Name.ToString());
			Info["channel2_name"] = TCHAR_TO_UTF8(*Color->DMXChannel2.Name.ToString());
			Info["channel3_name"] = TCHAR_TO_UTF8(*Color->DMXChannel3.Name.ToString());
			Info["channel4_name"] = TCHAR_TO_UTF8(*Color->DMXChannel4.Name.ToString());
			Info["target_color_count"] = Color->TargetColorArray.Num();
			if (Color->CurrentTargetColorRef)
			{
				Info["target_color"] = BuildColorTable(Lua, *Color->CurrentTargetColorRef);
			}
		}

		return Info;
	}

	sol::table BuildFixtureInfo(sol::state_view Lua, ADMXFixtureActorBase* BaseActor)
	{
		sol::table Info = Lua.create_table();
		if (!BaseActor)
		{
			return Info;
		}

		Info["actor"] = TCHAR_TO_UTF8(*BaseActor->GetActorLabel());
		Info["class"] = TCHAR_TO_UTF8(*BaseActor->GetClass()->GetName());
		Info["is_matrix"] = BaseActor->IsA<ADMXFixtureActorMatrix>();

		if (ADMXFixtureActor* Fixture = Cast<ADMXFixtureActor>(BaseActor))
		{
			Info["quality"] = QualityName(static_cast<EDMXFixtureQualityLevel>(Fixture->QualityLevel.GetValue()));
			Info["beam_quality"] = Fixture->BeamQuality;
			Info["zoom_quality"] = Fixture->ZoomQuality;
			Info["light_intensity_max"] = Fixture->LightIntensityMax;
			Info["light_distance_max"] = Fixture->LightDistanceMax;
			Info["light_color_temp"] = Fixture->LightColorTemp;
			Info["spotlight_intensity_scale"] = Fixture->SpotlightIntensityScale;
			Info["pointlight_intensity_scale"] = Fixture->PointlightIntensityScale;
			Info["light_cast_shadow"] = Fixture->LightCastShadow;
			Info["use_dynamic_occlusion"] = Fixture->UseDynamicOcclusion;
			Info["disable_lights"] = Fixture->DisableLights;
			Info["has_been_initialized"] = Fixture->HasBeenInitialized;

			if (Fixture->SpotLight)
			{
				Info["spotlight_intensity"] = Fixture->SpotLight->Intensity;
				Info["spotlight_attenuation_radius"] = Fixture->SpotLight->AttenuationRadius;
				Info["spotlight_temperature"] = Fixture->SpotLight->Temperature;
				Info["spotlight_cast_shadow"] = Fixture->SpotLight->CastShadows != 0;
				Info["spotlight_visible"] = Fixture->SpotLight->GetVisibleFlag();
			}
			if (Fixture->PointLight)
			{
				Info["pointlight_intensity"] = Fixture->PointLight->Intensity;
				Info["pointlight_attenuation_radius"] = Fixture->PointLight->AttenuationRadius;
				Info["pointlight_temperature"] = Fixture->PointLight->Temperature;
				Info["pointlight_cast_shadow"] = Fixture->PointLight->CastShadows != 0;
				Info["pointlight_visible"] = Fixture->PointLight->GetVisibleFlag();
			}
		}

		if (ADMXFixtureActorMatrix* Matrix = Cast<ADMXFixtureActorMatrix>(BaseActor))
		{
			Info["matrix_width"] = Matrix->MatrixWidth;
			Info["matrix_height"] = Matrix->MatrixHeight;
			Info["matrix_depth"] = Matrix->MatrixDepth;
			Info["ignore_pixel_mapping_distribution"] = Matrix->bIgnorePixelMappingDistributionOfFixturePatch;
			Info["matrix_x_cells"] = Matrix->XCells;
			Info["matrix_y_cells"] = Matrix->YCells;
			Info["matrix_data_size"] = Matrix->MatrixDataSize;
			Info["matrix_data"] = BuildBytePreview(Lua, Matrix->MatrixData);
			Info["matrix_texture_valid"] = Matrix->MatrixDataTexture != nullptr;
			Info["matrix_head_sections"] = Matrix->MatrixHead ? Matrix->MatrixHead->GetNumSections() : 0;
		}

		TArray<FName> Attributes;
		TArray<FName> MatrixAttributes;
		if (ADMXFixtureActor* Fixture = Cast<ADMXFixtureActor>(BaseActor))
		{
			Fixture->OnMVRGetSupportedDMXAttributes_Implementation(Attributes, MatrixAttributes);
		}

		sol::table AttributeTable = Lua.create_table();
		for (int32 Index = 0; Index < Attributes.Num(); ++Index)
		{
			AttributeTable[Index + 1] = TCHAR_TO_UTF8(*Attributes[Index].ToString());
		}
		Info["supported_attributes"] = AttributeTable;

		sol::table MatrixAttributeTable = Lua.create_table();
		for (int32 Index = 0; Index < MatrixAttributes.Num(); ++Index)
		{
			MatrixAttributeTable[Index + 1] = TCHAR_TO_UTF8(*MatrixAttributes[Index].ToString());
		}
		Info["matrix_attributes"] = MatrixAttributeTable;

		sol::table Components = Lua.create_table();
		int32 ComponentIndex = 1;
		for (UDMXFixtureComponent* Component : TInlineComponentArray<UDMXFixtureComponent*>(BaseActor))
		{
			Components[ComponentIndex++] = BuildComponentInfo(Lua, Component);
		}
		Info["component_count"] = ComponentIndex - 1;
		Info["components"] = Components;

		return Info;
	}

	void ConfigureComponentData(UDMXFixtureComponent* Component, sol::table Params)
	{
		SetFixtureCommon(Component, Params);

		if (UDMXFixtureComponentSingle* Single = Cast<UDMXFixtureComponentSingle>(Component))
		{
			SetChannelData(Single->DMXChannel, Params, "channel_", TEXT("Dimmer"));
		}
		else if (UDMXFixtureComponentDouble* Double = Cast<UDMXFixtureComponentDouble>(Component))
		{
			SetChannelData(Double->DMXChannel1, Params, "channel1_", TEXT("Pan"));
			SetChannelData(Double->DMXChannel2, Params, "channel2_", TEXT("Tilt"));
		}
		else if (UDMXFixtureComponentColor* Color = Cast<UDMXFixtureComponentColor>(Component))
		{
			Color->DMXChannel1 = FDMXAttributeName(*StringOpt(Params, "channel1_name", TEXT("Red")));
			Color->DMXChannel2 = FDMXAttributeName(*StringOpt(Params, "channel2_name", TEXT("Green")));
			Color->DMXChannel3 = FDMXAttributeName(*StringOpt(Params, "channel3_name", TEXT("Blue")));
			Color->DMXChannel4 = FDMXAttributeName(*StringOpt(Params, "channel4_name", TEXT("White")));
		}
	}

	void InitializeFixtureComponents(ADMXFixtureActorBase* Actor)
	{
		for (UDMXFixtureComponent* Component : TInlineComponentArray<UDMXFixtureComponent*>(Actor))
		{
			if (Component)
			{
				Component->Initialize();
			}
		}
	}
}

class FNSAI_DMXFixturesModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildDMXFixturesDescriptor());

		BindingHandle = FLuaBindingRegistry::Get().RegisterOwned(
			DMXFixturesExtensionId,
			TEXT("DMXFixtures"),
			{
				{ TEXT("dmx_fixture_actor(actor)"), TEXT("Open a DMX Fixture actor authoring handle by label/name"), TEXT("handle") },
				{ TEXT("dmx_fixture_actor(actor):configure(params)"), TEXT("Configure fixture light, quality, and matrix properties through DMXFixtures APIs"), TEXT("info") },
				{ TEXT("dmx_fixture_actor(actor):add_component(params)"), TEXT("Add a single, double, or color fixture component"), TEXT("component info") },
				{ TEXT("dmx_fixture_actor(actor):configure_component(name, params)"), TEXT("Configure a fixture component's channel and interpolation state"), TEXT("component info") },
				{ TEXT("dmx_fixture_actor(actor):initialize_fixture()"), TEXT("Initialize fixture materials, lights, and fixture components through DMXFixtures APIs"), TEXT("info") },
				{ TEXT("dmx_fixture_actor(actor):generate_editor_matrix_mesh()"), TEXT("Generate a matrix actor's procedural editor mesh"), TEXT("info") },
				{ TEXT("dmx_fixture_actor(actor):push(values)"), TEXT("Push normalized DMX attribute values to the fixture actor"), TEXT("info") },
				{ TEXT("dmx_fixture_actor(actor):info()"), TEXT("Inspect fixture actor, component, light, matrix, and pushed target state"), TEXT("table") }
			},
			FLuaBindingFunc::CreateLambda([](sol::state& Lua, FLuaSessionData& Session)
		{
			Lua.set_function("dmx_fixture_actor", [&Session](const std::string& ActorId, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				ADMXFixtureActorBase* Actor = FindFixtureActor(ToFString(ActorId));
				if (!Actor)
				{
					Session.Log(TEXT("[FAIL] dmx_fixture_actor -> actor not found or is not a DMX fixture actor"));
					return sol::lua_nil;
				}

				sol::table Handle = LuaView.create_table();
				Handle["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());

				Handle.set_function("info", [Actor](sol::table, sol::this_state InnerS) -> sol::table
				{
					return BuildFixtureInfo(sol::state_view(InnerS), Actor);
				});

				Handle.set_function("configure", [&Session, Actor](sol::table, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					ADMXFixtureActor* Fixture = Cast<ADMXFixtureActor>(Actor);
					if (!Fixture)
					{
						Session.Log(TEXT("[FAIL] dmx_fixture_actor:configure -> fixture actor unavailable"));
						return sol::lua_nil;
					}

					const FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXFixtures", "ConfigureFixture", "Configure DMX Fixture Actor"));
					Fixture->Modify();

					if (Params.get<sol::optional<std::string>>("quality"))
					{
						Fixture->QualityLevel = ParseQuality(StringOpt(Params, "quality"), static_cast<EDMXFixtureQualityLevel>(Fixture->QualityLevel.GetValue()));
					}
					if (Params.get<sol::optional<double>>("beam_quality")) Fixture->BeamQuality = FloatOpt(Params, "beam_quality", Fixture->BeamQuality);
					if (Params.get<sol::optional<double>>("zoom_quality")) Fixture->ZoomQuality = FloatOpt(Params, "zoom_quality", Fixture->ZoomQuality);
					if (Params.get<sol::optional<double>>("light_intensity_max")) Fixture->SetLightIntensityMax(FloatOpt(Params, "light_intensity_max", Fixture->LightIntensityMax));
					if (Params.get<sol::optional<double>>("light_distance_max")) Fixture->SetLightDistanceMax(FloatOpt(Params, "light_distance_max", Fixture->LightDistanceMax));
					if (Params.get<sol::optional<double>>("light_color_temp")) Fixture->SetLightColorTemp(FloatOpt(Params, "light_color_temp", Fixture->LightColorTemp));
					if (Params.get<sol::optional<double>>("spotlight_intensity_scale")) Fixture->SetSpotlightIntensityScale(FloatOpt(Params, "spotlight_intensity_scale", Fixture->SpotlightIntensityScale));
					if (Params.get<sol::optional<double>>("pointlight_intensity_scale")) Fixture->SetPointlightIntensityScale(FloatOpt(Params, "pointlight_intensity_scale", Fixture->PointlightIntensityScale));
					if (Params.get<sol::optional<bool>>("light_cast_shadow")) Fixture->SetLightCastShadow(BoolOpt(Params, "light_cast_shadow", Fixture->LightCastShadow));
					if (Params.get<sol::optional<bool>>("use_dynamic_occlusion")) Fixture->UseDynamicOcclusion = BoolOpt(Params, "use_dynamic_occlusion", Fixture->UseDynamicOcclusion);
					if (Params.get<sol::optional<bool>>("disable_lights")) Fixture->DisableLights = BoolOpt(Params, "disable_lights", Fixture->DisableLights);

					if (ADMXFixtureActorMatrix* Matrix = Cast<ADMXFixtureActorMatrix>(Fixture))
					{
						if (Params.get<sol::optional<double>>("matrix_width")) Matrix->MatrixWidth = FloatOpt(Params, "matrix_width", Matrix->MatrixWidth);
						if (Params.get<sol::optional<double>>("matrix_height")) Matrix->MatrixHeight = FloatOpt(Params, "matrix_height", Matrix->MatrixHeight);
						if (Params.get<sol::optional<double>>("matrix_depth")) Matrix->MatrixDepth = FloatOpt(Params, "matrix_depth", Matrix->MatrixDepth);
						if (Params.get<sol::optional<bool>>("ignore_pixel_mapping_distribution")) Matrix->bIgnorePixelMappingDistributionOfFixturePatch = BoolOpt(Params, "ignore_pixel_mapping_distribution", Matrix->bIgnorePixelMappingDistributionOfFixturePatch);
					}

					Fixture->FeedFixtureData();
					Fixture->MarkPackageDirty();
					Session.Log(TEXT("[OK] dmx_fixture_actor:configure"));
					return sol::make_object(LuaInner, BuildFixtureInfo(LuaInner, Fixture));
				});

				Handle.set_function("add_component", [&Session, Actor](sol::table, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					const FString Type = StringOpt(Params, "type");
					UClass* ComponentClass = ComponentClassForType(Type);
					if (!ComponentClass)
					{
						Session.Log(TEXT("[FAIL] dmx_fixture_actor:add_component -> type must be single, double, or color"));
						return sol::lua_nil;
					}

					const FString Name = StringOpt(Params, "name", *MakeUniqueObjectName(Actor, ComponentClass, *FString::Printf(TEXT("NSAI_%s"), *Type)).ToString());
					if (FindFixtureComponent(Actor, Name))
					{
						Session.Log(TEXT("[FAIL] dmx_fixture_actor:add_component -> component name already exists"));
						return sol::lua_nil;
					}

					const FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXFixtures", "AddFixtureComponent", "Add DMX Fixture Component"));
					Actor->Modify();
					UDMXFixtureComponent* Component = NewObject<UDMXFixtureComponent>(Actor, ComponentClass, FName(*Name), RF_Transactional);
					if (!Component)
					{
						Session.Log(TEXT("[FAIL] dmx_fixture_actor:add_component -> NewObject failed"));
						return sol::lua_nil;
					}

					ConfigureComponentData(Component, Params);
					Component->RegisterComponent();
					Actor->AddInstanceComponent(Component);
					Component->Initialize();
					Actor->MarkPackageDirty();
					Session.Log(TEXT("[OK] dmx_fixture_actor:add_component"));
					return sol::make_object(LuaInner, BuildComponentInfo(LuaInner, Component));
				});

				Handle.set_function("configure_component", [&Session, Actor](sol::table, const std::string& ComponentId, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					UDMXFixtureComponent* Component = FindFixtureComponent(Actor, ToFString(ComponentId));
					if (!Component)
					{
						Session.Log(TEXT("[FAIL] dmx_fixture_actor:configure_component -> component not found"));
						return sol::lua_nil;
					}

					const FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXFixtures", "ConfigureFixtureComponent", "Configure DMX Fixture Component"));
					Component->Modify();
					ConfigureComponentData(Component, Params);
					Component->Initialize();
					Actor->MarkPackageDirty();
					Session.Log(TEXT("[OK] dmx_fixture_actor:configure_component"));
					return sol::make_object(LuaInner, BuildComponentInfo(LuaInner, Component));
				});

				Handle.set_function("initialize_components", [Actor](sol::table, sol::this_state InnerS) -> sol::table
				{
					InitializeFixtureComponents(Actor);
					return BuildFixtureInfo(sol::state_view(InnerS), Actor);
				});

				Handle.set_function("initialize_fixture", [Actor](sol::table, sol::this_state InnerS) -> sol::table
				{
					if (ADMXFixtureActorMatrix* Matrix = Cast<ADMXFixtureActorMatrix>(Actor))
					{
						Matrix->InitializeMatrixFixture();
					}
					else if (ADMXFixtureActor* Fixture = Cast<ADMXFixtureActor>(Actor))
					{
						Fixture->InitializeFixture(nullptr, nullptr);
					}
					return BuildFixtureInfo(sol::state_view(InnerS), Actor);
				});

				Handle.set_function("generate_editor_matrix_mesh", [&Session, Actor](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					ADMXFixtureActorMatrix* Matrix = Cast<ADMXFixtureActorMatrix>(Actor);
					if (!Matrix)
					{
						Session.Log(TEXT("[FAIL] dmx_fixture_actor:generate_editor_matrix_mesh -> matrix actor unavailable"));
						return sol::lua_nil;
					}

					const FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXFixtures", "GenerateEditorMatrixMesh", "Generate DMX Matrix Editor Mesh"));
					Matrix->Modify();
					Matrix->GenerateEditorMatrixMesh();
					Matrix->MarkPackageDirty();
					Session.Log(TEXT("[OK] dmx_fixture_actor:generate_editor_matrix_mesh"));
					return sol::make_object(LuaInner, BuildFixtureInfo(LuaInner, Matrix));
				});

				Handle.set_function("push", [&Session, Actor](sol::table, sol::table Values, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					FDMXNormalizedAttributeValueMap ValueMap;
					for (auto&& Pair : Values)
					{
						if (Pair.first.is<std::string>())
						{
							const FString Attribute = ToFString(Pair.first.as<std::string>());
							const float Value = Pair.second.is<double>() ? static_cast<float>(Pair.second.as<double>()) : 0.0f;
							ValueMap.Map.Add(FDMXAttributeName(*Attribute), FMath::Clamp(Value, 0.0f, 1.0f));
						}
					}

					Actor->PushNormalizedValuesPerAttribute(ValueMap);
					Session.Log(TEXT("[OK] dmx_fixture_actor:push"));
					return sol::make_object(LuaInner, BuildFixtureInfo(LuaInner, Actor));
				});

				Handle.set_function("remove_component", [&Session, Actor](sol::table, const std::string& ComponentId, sol::this_state InnerS) -> sol::object
				{
					sol::state_view LuaInner(InnerS);
					UDMXFixtureComponent* Component = FindFixtureComponent(Actor, ToFString(ComponentId));
					if (!Component)
					{
						Session.Log(TEXT("[FAIL] dmx_fixture_actor:remove_component -> component not found"));
						return sol::lua_nil;
					}

					const FScopedTransaction Tx(NSLOCTEXT("NSAI_DMXFixtures", "RemoveFixtureComponent", "Remove DMX Fixture Component"));
					Actor->Modify();
					Actor->RemoveInstanceComponent(Component);
					Component->DestroyComponent();
					Actor->MarkPackageDirty();
					Session.Log(TEXT("[OK] dmx_fixture_actor:remove_component"));
					return sol::make_object(LuaInner, true);
				});

				return sol::make_object(LuaView, Handle);
			});
		}));
	}

	virtual void ShutdownModule() override
	{
		FLuaBindingRegistry::Get().Unregister(BindingHandle.RegistrationId);
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(DMXFixturesExtensionId);
	}

private:
	FNeoStackExtensionHandle BindingHandle;
};

IMPLEMENT_MODULE(FNSAI_DMXFixturesModule, NSAI_DMXFixtures_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDMXFixturesIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDMXFixturesIntegrationUnavailableModule, NSAI_DMXFixtures_Integration)
#endif
