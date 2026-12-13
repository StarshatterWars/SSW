#ifndef WITH_NSAI_DYNAMICMATERIAL_INTEGRATION
#define WITH_NSAI_DYNAMICMATERIAL_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICMATERIAL_INTEGRATION
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"

#include "Components/PrimitiveComponent.h"
#include "Components/DMMaterialComponent.h"
#include "Components/DMMaterialLayer.h"
#include "Components/DMMaterialEffect.h"
#include "Components/DMMaterialEffectFunction.h"
#include "Components/DMMaterialEffectStack.h"
#include "Components/DMMaterialSlot.h"
#include "Components/DMMaterialStage.h"
#include "Components/DMMaterialStageBlend.h"
#include "Components/DMMaterialStageExpression.h"
#include "Components/DMMaterialStageGradient.h"
#include "Components/DMMaterialStageInput.h"
#include "Components/DMMaterialSubStage.h"
#include "Components/MaterialStageGradients/DMMSGLinear.h"
#include "Components/MaterialStageGradients/DMMSGRadial.h"
#include "Components/MaterialStageInputs/DMMSIExpression.h"
#include "Components/MaterialStageInputs/DMMSIFunction.h"
#include "Components/MaterialStageInputs/DMMSIGradient.h"
#include "Components/MaterialStageInputs/DMMSITextureUV.h"
#include "Components/DMMaterialValue.h"
#include "Components/MaterialStageInputs/DMMSIValue.h"
#include "Components/DMRenderTargetRenderer.h"
#include "Components/MaterialValues/DMMaterialValueRenderTarget.h"
#include "Components/MaterialValues/DMMaterialValueTexture.h"
#include "Components/RenderTargetRenderers/DMRenderTargetTextRenderer.h"
#include "Components/RenderTargetRenderers/DMRenderTargetUMGWidgetRenderer.h"
#include "DMMaterialTexture.h"
#include "DMDefs.h"
#include "DMObjectMaterialProperty.h"
#include "DMTextureChannelMask.h"
#include "DMTextureSet.h"
#include "DMTextureSetMaterialProperty.h"
#include "DMValueDefinition.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/Actor.h"
#include "Material/DynamicMaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Model/DynamicMaterialModel.h"
#include "Model/DynamicMaterialModelBase.h"
#include "Model/DynamicMaterialModelEditorOnlyData.h"
#include "Model/IDynamicMaterialModelEditorOnlyDataInterface.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "JsonObjectConverter.h"
#include "UObject/UnrealType.h"
#include "Components/Widget.h"
#include "Utils/DMMaterialInstanceFunctionLibrary.h"
#include "Utils/DMMaterialModelFunctionLibrary.h"
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
#include "Utils/DMTextureSetFunctionLibrary.h"
#endif
#include "Utils/DMMaterialSlotFunctionLibrary.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	UWorld* GetEditorWorld()
	{
		if (!GEditor)
		{
			return nullptr;
		}
		return GEditor->GetEditorWorldContext().World();
	}

	UDynamicMaterialInstance* ResolveDynamicMaterial(sol::table AssetObj)
	{
		sol::object PathObj = AssetObj["path"];
		if (!PathObj.valid() || PathObj == sol::lua_nil || !PathObj.is<std::string>())
		{
			return nullptr;
		}
		return NeoLuaAsset::Resolve<UDynamicMaterialInstance>(NeoLuaStr::ToFString(PathObj.as<std::string>()));
	}

	UDynamicMaterialModelEditorOnlyData* GetEditorOnlyData(UDynamicMaterialInstance* Instance)
	{
		return Instance ? UDynamicMaterialModelEditorOnlyData::Get(Instance) : nullptr;
	}

	UDMTextureSet* ResolveTextureSet(sol::table AssetObj)
	{
		sol::object PathObj = AssetObj["path"];
		if (!PathObj.valid() || PathObj == sol::lua_nil || !PathObj.is<std::string>())
		{
			return nullptr;
		}
		return NeoLuaAsset::ResolveWithRegistry<UDMTextureSet>(NeoLuaStr::ToFString(PathObj.as<std::string>()));
	}

	AActor* ResolveActorFromOptions(sol::table Options)
	{
		sol::object ActorObj = Options["actor"];
		if (!ActorObj.valid() || ActorObj == sol::lua_nil || !ActorObj.is<std::string>())
		{
			return nullptr;
		}

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			return nullptr;
		}

		return NeoLuaActor::FindByNameOrLabel(World, NeoLuaStr::ToFString(ActorObj.as<std::string>()));
	}

	const TCHAR* PropertyToString(EDMMaterialPropertyType Property)
	{
		switch (Property)
		{
		case EDMMaterialPropertyType::BaseColor: return TEXT("BaseColor");
		case EDMMaterialPropertyType::EmissiveColor: return TEXT("EmissiveColor");
		case EDMMaterialPropertyType::Opacity: return TEXT("Opacity");
		case EDMMaterialPropertyType::OpacityMask: return TEXT("OpacityMask");
		case EDMMaterialPropertyType::Roughness: return TEXT("Roughness");
		case EDMMaterialPropertyType::Specular: return TEXT("Specular");
		case EDMMaterialPropertyType::Metallic: return TEXT("Metallic");
		case EDMMaterialPropertyType::Normal: return TEXT("Normal");
		case EDMMaterialPropertyType::PixelDepthOffset: return TEXT("PixelDepthOffset");
		case EDMMaterialPropertyType::WorldPositionOffset: return TEXT("WorldPositionOffset");
		case EDMMaterialPropertyType::AmbientOcclusion: return TEXT("AmbientOcclusion");
		case EDMMaterialPropertyType::Anisotropy: return TEXT("Anisotropy");
		case EDMMaterialPropertyType::Refraction: return TEXT("Refraction");
		case EDMMaterialPropertyType::Tangent: return TEXT("Tangent");
		case EDMMaterialPropertyType::Custom1: return TEXT("Custom1");
		case EDMMaterialPropertyType::Custom2: return TEXT("Custom2");
		case EDMMaterialPropertyType::Custom3: return TEXT("Custom3");
		case EDMMaterialPropertyType::Custom4: return TEXT("Custom4");
		case EDMMaterialPropertyType::Displacement: return TEXT("Displacement");
		case EDMMaterialPropertyType::SubsurfaceColor: return TEXT("SubsurfaceColor");
		case EDMMaterialPropertyType::SurfaceThickness: return TEXT("SurfaceThickness");
		default: return TEXT("None");
		}
	}

	bool ParseMaterialProperty(const FString& InValue, EDMMaterialPropertyType& OutProperty)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		if (Value.Equals(TEXT("basecolor"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("base"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::BaseColor; return true; }
		if (Value.Equals(TEXT("emissivecolor"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("emissive"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::EmissiveColor; return true; }
		if (Value.Equals(TEXT("opacity"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Opacity; return true; }
		if (Value.Equals(TEXT("opacitymask"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("mask"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::OpacityMask; return true; }
		if (Value.Equals(TEXT("roughness"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Roughness; return true; }
		if (Value.Equals(TEXT("specular"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Specular; return true; }
		if (Value.Equals(TEXT("metallic"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Metallic; return true; }
		if (Value.Equals(TEXT("normal"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Normal; return true; }
		if (Value.Equals(TEXT("ambientocclusion"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("ao"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::AmbientOcclusion; return true; }
		if (Value.Equals(TEXT("worldpositionoffset"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("wpo"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::WorldPositionOffset; return true; }
		if (Value.Equals(TEXT("pixeldethoffset"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("pixeldepthoffset"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("pdo"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::PixelDepthOffset; return true; }
		if (Value.Equals(TEXT("anisotropy"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Anisotropy; return true; }
		if (Value.Equals(TEXT("refraction"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Refraction; return true; }
		if (Value.Equals(TEXT("tangent"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Tangent; return true; }
		if (Value.Equals(TEXT("displacement"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Displacement; return true; }
		if (Value.Equals(TEXT("subsurfacecolor"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("subsurface"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::SubsurfaceColor; return true; }
		if (Value.Equals(TEXT("surfacethickness"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::SurfaceThickness; return true; }
		return false;
	}

	const TCHAR* TextureSetPropertyToString(EDMTextureSetMaterialProperty Property)
	{
		switch (Property)
		{
		case EDMTextureSetMaterialProperty::BaseColor: return TEXT("BaseColor");
		case EDMTextureSetMaterialProperty::EmissiveColor: return TEXT("EmissiveColor");
		case EDMTextureSetMaterialProperty::Opacity: return TEXT("Opacity");
		case EDMTextureSetMaterialProperty::OpacityMask: return TEXT("OpacityMask");
		case EDMTextureSetMaterialProperty::Roughness: return TEXT("Roughness");
		case EDMTextureSetMaterialProperty::Specular: return TEXT("Specular");
		case EDMTextureSetMaterialProperty::Metallic: return TEXT("Metallic");
		case EDMTextureSetMaterialProperty::Normal: return TEXT("Normal");
		case EDMTextureSetMaterialProperty::PixelDepthOffset: return TEXT("PixelDepthOffset");
		case EDMTextureSetMaterialProperty::WorldPositionOffset: return TEXT("WorldPositionOffset");
		case EDMTextureSetMaterialProperty::AmbientOcclusion: return TEXT("AmbientOcclusion");
		case EDMTextureSetMaterialProperty::Anisotropy: return TEXT("Anisotropy");
		case EDMTextureSetMaterialProperty::Refraction: return TEXT("Refraction");
		case EDMTextureSetMaterialProperty::Tangent: return TEXT("Tangent");
		case EDMTextureSetMaterialProperty::Displacement: return TEXT("Displacement");
		case EDMTextureSetMaterialProperty::SubsurfaceColor: return TEXT("SubsurfaceColor");
		case EDMTextureSetMaterialProperty::SurfaceThickness: return TEXT("SurfaceThickness");
		default: return TEXT("None");
		}
	}

	bool ParseTextureSetProperty(const FString& InValue, EDMTextureSetMaterialProperty& OutProperty)
	{
		EDMMaterialPropertyType MaterialProperty = EDMMaterialPropertyType::None;
		if (!ParseMaterialProperty(InValue, MaterialProperty))
		{
			return false;
		}

		switch (MaterialProperty)
		{
		case EDMMaterialPropertyType::BaseColor: OutProperty = EDMTextureSetMaterialProperty::BaseColor; return true;
		case EDMMaterialPropertyType::EmissiveColor: OutProperty = EDMTextureSetMaterialProperty::EmissiveColor; return true;
		case EDMMaterialPropertyType::Opacity: OutProperty = EDMTextureSetMaterialProperty::Opacity; return true;
		case EDMMaterialPropertyType::OpacityMask: OutProperty = EDMTextureSetMaterialProperty::OpacityMask; return true;
		case EDMMaterialPropertyType::Roughness: OutProperty = EDMTextureSetMaterialProperty::Roughness; return true;
		case EDMMaterialPropertyType::Specular: OutProperty = EDMTextureSetMaterialProperty::Specular; return true;
		case EDMMaterialPropertyType::Metallic: OutProperty = EDMTextureSetMaterialProperty::Metallic; return true;
		case EDMMaterialPropertyType::Normal: OutProperty = EDMTextureSetMaterialProperty::Normal; return true;
		case EDMMaterialPropertyType::PixelDepthOffset: OutProperty = EDMTextureSetMaterialProperty::PixelDepthOffset; return true;
		case EDMMaterialPropertyType::WorldPositionOffset: OutProperty = EDMTextureSetMaterialProperty::WorldPositionOffset; return true;
		case EDMMaterialPropertyType::AmbientOcclusion: OutProperty = EDMTextureSetMaterialProperty::AmbientOcclusion; return true;
		case EDMMaterialPropertyType::Anisotropy: OutProperty = EDMTextureSetMaterialProperty::Anisotropy; return true;
		case EDMMaterialPropertyType::Refraction: OutProperty = EDMTextureSetMaterialProperty::Refraction; return true;
		case EDMMaterialPropertyType::Tangent: OutProperty = EDMTextureSetMaterialProperty::Tangent; return true;
		case EDMMaterialPropertyType::Displacement: OutProperty = EDMTextureSetMaterialProperty::Displacement; return true;
		case EDMMaterialPropertyType::SubsurfaceColor: OutProperty = EDMTextureSetMaterialProperty::SubsurfaceColor; return true;
		case EDMMaterialPropertyType::SurfaceThickness: OutProperty = EDMTextureSetMaterialProperty::SurfaceThickness; return true;
		default: return false;
		}
	}

	FString TextureChannelToString(EDMTextureChannelMask Channel)
	{
		if (Channel == EDMTextureChannelMask::None)
		{
			return TEXT("none");
		}
		if (Channel == EDMTextureChannelMask::RGB)
		{
			return TEXT("rgb");
		}
		if (Channel == EDMTextureChannelMask::RGBA)
		{
			return TEXT("rgba");
		}

		FString Result;
		if (EnumHasAnyFlags(Channel, EDMTextureChannelMask::Red)) { Result += TEXT("r"); }
		if (EnumHasAnyFlags(Channel, EDMTextureChannelMask::Green)) { Result += TEXT("g"); }
		if (EnumHasAnyFlags(Channel, EDMTextureChannelMask::Blue)) { Result += TEXT("b"); }
		if (EnumHasAnyFlags(Channel, EDMTextureChannelMask::Alpha)) { Result += TEXT("a"); }
		return Result.IsEmpty() ? TEXT("none") : Result;
	}

	bool ParseTextureChannel(const FString& InValue, EDMTextureChannelMask& OutChannel)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT("")).Replace(TEXT("|"), TEXT("")).Replace(TEXT(","), TEXT("")).ToLower();
		if (Value.IsEmpty() || Value == TEXT("rgba") || Value == TEXT("all"))
		{
			OutChannel = EDMTextureChannelMask::RGBA;
			return true;
		}
		if (Value == TEXT("none"))
		{
			OutChannel = EDMTextureChannelMask::None;
			return true;
		}
		if (Value == TEXT("rgb"))
		{
			OutChannel = EDMTextureChannelMask::RGB;
			return true;
		}
		if (Value == TEXT("red") || Value == TEXT("r"))
		{
			OutChannel = EDMTextureChannelMask::Red;
			return true;
		}
		if (Value == TEXT("green") || Value == TEXT("g"))
		{
			OutChannel = EDMTextureChannelMask::Green;
			return true;
		}
		if (Value == TEXT("blue") || Value == TEXT("b"))
		{
			OutChannel = EDMTextureChannelMask::Blue;
			return true;
		}
		if (Value == TEXT("alpha") || Value == TEXT("a"))
		{
			OutChannel = EDMTextureChannelMask::Alpha;
			return true;
		}

		EDMTextureChannelMask Channel = EDMTextureChannelMask::None;
		for (TCHAR Char : Value)
		{
			if (Char == TCHAR('r')) { Channel |= EDMTextureChannelMask::Red; }
			else if (Char == TCHAR('g')) { Channel |= EDMTextureChannelMask::Green; }
			else if (Char == TCHAR('b')) { Channel |= EDMTextureChannelMask::Blue; }
			else if (Char == TCHAR('a')) { Channel |= EDMTextureChannelMask::Alpha; }
			else { return false; }
		}
		OutChannel = Channel;
		return true;
	}

	bool ParseValueType(const FString& InValue, EDMValueType& OutValueType)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		if (Value.Equals(TEXT("bool"), ESearchCase::IgnoreCase)) { OutValueType = EDMValueType::VT_Bool; return true; }
		if (Value.Equals(TEXT("float"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("float1"), ESearchCase::IgnoreCase)) { OutValueType = EDMValueType::VT_Float1; return true; }
		if (Value.Equals(TEXT("float2"), ESearchCase::IgnoreCase)) { OutValueType = EDMValueType::VT_Float2; return true; }
		if (Value.Equals(TEXT("float3"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("rgb"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("float3rgb"), ESearchCase::IgnoreCase)) { OutValueType = EDMValueType::VT_Float3_RGB; return true; }
		if (Value.Equals(TEXT("float4"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("rgba"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("float4rgba"), ESearchCase::IgnoreCase)) { OutValueType = EDMValueType::VT_Float4_RGBA; return true; }
		if (Value.Equals(TEXT("texture"), ESearchCase::IgnoreCase)) { OutValueType = EDMValueType::VT_Texture; return true; }
		return false;
	}

	FString ValueTypeToString(EDMValueType ValueType)
	{
		switch (ValueType)
		{
		case EDMValueType::VT_Bool: return TEXT("bool");
		case EDMValueType::VT_Float1: return TEXT("float1");
		case EDMValueType::VT_Float2: return TEXT("float2");
		case EDMValueType::VT_Float3_RPY: return TEXT("float3_rpy");
		case EDMValueType::VT_Float3_RGB: return TEXT("float3_rgb");
		case EDMValueType::VT_Float3_XYZ: return TEXT("float3_xyz");
		case EDMValueType::VT_Float4_RGBA: return TEXT("float4_rgba");
		case EDMValueType::VT_Texture: return TEXT("texture");
		case EDMValueType::VT_ColorAtlas: return TEXT("color_atlas");
		default: return TEXT("none");
		}
	}

	TSubclassOf<UDMMaterialStageGradient> ResolveGradientClass(const FString& InValue)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		if (Value.IsEmpty() || Value.Equals(TEXT("linear"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("DMMaterialStageGradientLinear"), ESearchCase::IgnoreCase))
		{
			return UDMMaterialStageGradientLinear::StaticClass();
		}
		if (Value.Equals(TEXT("radial"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("DMMaterialStageGradientRadial"), ESearchCase::IgnoreCase))
		{
			return UDMMaterialStageGradientRadial::StaticClass();
		}

		return nullptr;
	}

	FString LinearGradientTilingToString(ELinearGradientTileType InType)
	{
		switch (InType)
		{
		case ELinearGradientTileType::Tile:
			return TEXT("Tile");
		case ELinearGradientTileType::TileAndMirror:
			return TEXT("TileAndMirror");
		case ELinearGradientTileType::NoTile:
		default:
			return TEXT("NoTile");
		}
	}

	ELinearGradientTileType ParseLinearGradientTiling(const FString& InValue, ELinearGradientTileType DefaultValue)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		if (Value.Equals(TEXT("tile"), ESearchCase::IgnoreCase))
		{
			return ELinearGradientTileType::Tile;
		}
		if (Value.Equals(TEXT("tileandmirror"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("mirror"), ESearchCase::IgnoreCase))
		{
			return ELinearGradientTileType::TileAndMirror;
		}
		if (Value.Equals(TEXT("notile"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("none"), ESearchCase::IgnoreCase))
		{
			return ELinearGradientTileType::NoTile;
		}
		return DefaultValue;
	}

	FString DomainToString(EMaterialDomain Domain)
	{
		switch (Domain)
		{
		case EMaterialDomain::MD_Surface: return TEXT("Surface");
		case EMaterialDomain::MD_DeferredDecal: return TEXT("DeferredDecal");
		case EMaterialDomain::MD_LightFunction: return TEXT("LightFunction");
		case EMaterialDomain::MD_Volume: return TEXT("Volume");
		case EMaterialDomain::MD_PostProcess: return TEXT("PostProcess");
		case EMaterialDomain::MD_UI: return TEXT("UI");
		case EMaterialDomain::MD_RuntimeVirtualTexture: return TEXT("RuntimeVirtualTexture");
		default: return TEXT("Unknown");
		}
	}

	bool ParseDomain(const FString& InValue, EMaterialDomain& OutDomain)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		if (Value.Equals(TEXT("surface"), ESearchCase::IgnoreCase)) { OutDomain = EMaterialDomain::MD_Surface; return true; }
		if (Value.Equals(TEXT("deferreddecal"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("decal"), ESearchCase::IgnoreCase)) { OutDomain = EMaterialDomain::MD_DeferredDecal; return true; }
		if (Value.Equals(TEXT("lightfunction"), ESearchCase::IgnoreCase)) { OutDomain = EMaterialDomain::MD_LightFunction; return true; }
		if (Value.Equals(TEXT("volume"), ESearchCase::IgnoreCase)) { OutDomain = EMaterialDomain::MD_Volume; return true; }
		if (Value.Equals(TEXT("postprocess"), ESearchCase::IgnoreCase)) { OutDomain = EMaterialDomain::MD_PostProcess; return true; }
		if (Value.Equals(TEXT("ui"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("userinterface"), ESearchCase::IgnoreCase)) { OutDomain = EMaterialDomain::MD_UI; return true; }
		return false;
	}

	FString BlendModeToString(EBlendMode BlendMode)
	{
		switch (BlendMode)
		{
		case EBlendMode::BLEND_Opaque: return TEXT("Opaque");
		case EBlendMode::BLEND_Masked: return TEXT("Masked");
		case EBlendMode::BLEND_Translucent: return TEXT("Translucent");
		case EBlendMode::BLEND_Additive: return TEXT("Additive");
		case EBlendMode::BLEND_Modulate: return TEXT("Modulate");
		case EBlendMode::BLEND_AlphaComposite: return TEXT("AlphaComposite");
		case EBlendMode::BLEND_AlphaHoldout: return TEXT("AlphaHoldout");
		case EBlendMode::BLEND_TranslucentColoredTransmittance: return TEXT("TranslucentColoredTransmittance");
		default: return TEXT("Unknown");
		}
	}

	bool ParseBlendMode(const FString& InValue, EBlendMode& OutBlendMode)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		if (Value.Equals(TEXT("opaque"), ESearchCase::IgnoreCase)) { OutBlendMode = EBlendMode::BLEND_Opaque; return true; }
		if (Value.Equals(TEXT("masked"), ESearchCase::IgnoreCase)) { OutBlendMode = EBlendMode::BLEND_Masked; return true; }
		if (Value.Equals(TEXT("translucent"), ESearchCase::IgnoreCase)) { OutBlendMode = EBlendMode::BLEND_Translucent; return true; }
		if (Value.Equals(TEXT("additive"), ESearchCase::IgnoreCase)) { OutBlendMode = EBlendMode::BLEND_Additive; return true; }
		if (Value.Equals(TEXT("modulate"), ESearchCase::IgnoreCase)) { OutBlendMode = EBlendMode::BLEND_Modulate; return true; }
		if (Value.Equals(TEXT("alphacomposite"), ESearchCase::IgnoreCase)) { OutBlendMode = EBlendMode::BLEND_AlphaComposite; return true; }
		if (Value.Equals(TEXT("alphaholdout"), ESearchCase::IgnoreCase)) { OutBlendMode = EBlendMode::BLEND_AlphaHoldout; return true; }
		if (Value.Equals(TEXT("translucentcoloredtransmittance"), ESearchCase::IgnoreCase)) { OutBlendMode = EBlendMode::BLEND_TranslucentColoredTransmittance; return true; }
		return false;
	}

	FString ShadingModelToString(EDMMaterialShadingModel ShadingModel)
	{
		switch (ShadingModel)
		{
		case EDMMaterialShadingModel::Unlit: return TEXT("Unlit");
		case EDMMaterialShadingModel::DefaultLit: return TEXT("DefaultLit");
		default: return TEXT("Unknown");
		}
	}

	bool ParseShadingModel(const FString& InValue, EDMMaterialShadingModel& OutShadingModel)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		if (Value.Equals(TEXT("unlit"), ESearchCase::IgnoreCase)) { OutShadingModel = EDMMaterialShadingModel::Unlit; return true; }
		if (Value.Equals(TEXT("defaultlit"), ESearchCase::IgnoreCase)) { OutShadingModel = EDMMaterialShadingModel::DefaultLit; return true; }
		return false;
	}

	FString StageTypeToString(EDMMaterialLayerStage StageType)
	{
		switch (StageType)
		{
		case EDMMaterialLayerStage::Base: return TEXT("base");
		case EDMMaterialLayerStage::Mask: return TEXT("mask");
		default: return TEXT("unknown");
		}
	}

	FString EffectTargetToString(EDMMaterialEffectTarget Target)
	{
		switch (Target)
		{
		case EDMMaterialEffectTarget::BaseStage: return TEXT("BaseStage");
		case EDMMaterialEffectTarget::MaskStage: return TEXT("MaskStage");
		case EDMMaterialEffectTarget::TextureUV: return TEXT("TextureUV");
		case EDMMaterialEffectTarget::Slot: return TEXT("Slot");
		default: return TEXT("None");
		}
	}

	void RequestBuildAndDirty(UDynamicMaterialInstance* Instance, UDynamicMaterialModelEditorOnlyData* EditorData)
	{
		if (EditorData)
		{
		#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
			EditorData->RequestMaterialBuild(EDMBuildRequestType::Preview);
		#else
			EditorData->RequestMaterialBuild(false);
		#endif
		}
		if (Instance)
		{
			Instance->MarkPackageDirty();
		}
	}

	void RequestImmediateMaterialBuild(UDynamicMaterialModelEditorOnlyData* EditorData)
	{
		if (!EditorData)
		{
			return;
		}
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		EditorData->RequestMaterialBuild(EDMBuildRequestType::Immediate);
	#else
		EditorData->RequestMaterialBuild(true);
	#endif
	}

	bool AddTextureSetToModelCompat(UDynamicMaterialModelEditorOnlyData* EditorData, UDMTextureSet* TextureSet, bool bReplaceSlots)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		return UDMTextureSetFunctionLibrary::AddTextureSetToModel(EditorData, TextureSet, bReplaceSlots);
	#else
		return EditorData && EditorData->AddTextureSet(TextureSet, bReplaceSlots);
	#endif
	}

	UMaterialInterface* GetObjectMaterialCompat(const FDMObjectMaterialProperty& MaterialProperty)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		return MaterialProperty.GetMaterialInterface();
	#else
		return MaterialProperty.GetMaterial();
	#endif
	}

	UObject* GetMaterialEffectAssetCompat(UDMMaterialEffect* Effect)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		return Effect ? Effect->GetAsset() : nullptr;
	#else
		if (UDMMaterialEffectFunction* FunctionEffect = Cast<UDMMaterialEffectFunction>(Effect))
		{
			return FunctionEffect->GetMaterialFunction();
		}
		return nullptr;
	#endif
	}

	bool SetDisplacementCompat(UDynamicMaterialModelEditorOnlyData* EditorData, TOptional<float> Center, TOptional<float> Magnitude)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		if (Center.IsSet()) EditorData->SetDisplacementCenter(Center.GetValue());
		if (Magnitude.IsSet()) EditorData->SetDisplacementMagnitude(Magnitude.GetValue());
		return true;
	#else
		return !Center.IsSet() && !Magnitude.IsSet();
	#endif
	}

	FString SerializeLayerToString(UDMMaterialLayerObject* Layer)
	{
		if (!Layer)
		{
			return FString();
		}

		TSharedPtr<FJsonObject> LayerJson = MakeShared<FJsonObject>();
		FJsonObjectConverter::UStructToJsonObject(UDMMaterialLayerObject::StaticClass(), Layer, LayerJson.ToSharedRef(), 0, CPF_Deprecated | CPF_Transient | CPF_TextExportTransient);

		FString SerializedString;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&SerializedString);
		FJsonSerializer::Serialize(LayerJson.ToSharedRef(), Writer);
		return SerializedString;
	}

	bool AppendLayerObject(UDMMaterialSlot* Slot, UDMMaterialLayerObject* Layer)
	{
		if (!Slot || !Layer)
		{
			return false;
		}

		FArrayProperty* LayerObjectsProperty = FindFProperty<FArrayProperty>(UDMMaterialSlot::StaticClass(), TEXT("LayerObjects"));
		FObjectPropertyBase* LayerObjectProperty = LayerObjectsProperty ? CastField<FObjectPropertyBase>(LayerObjectsProperty->Inner) : nullptr;
		if (!LayerObjectsProperty || !LayerObjectProperty)
		{
			return false;
		}

		FScriptArrayHelper LayerObjects(LayerObjectsProperty, LayerObjectsProperty->ContainerPtrToValuePtr<void>(Slot));
		const int32 NewIndex = LayerObjects.AddValue();
		LayerObjectProperty->SetObjectPropertyValue(LayerObjects.GetRawPtr(NewIndex), Layer);
		return true;
	}

	bool PasteLayerViaExportedState(UDMMaterialSlot* Slot, UDMMaterialLayerObject* Layer, EDMMaterialPropertyType Property)
	{
		if (!Slot || !Layer || Property == EDMMaterialPropertyType::None)
		{
			return false;
		}

		UDynamicMaterialModelEditorOnlyData* EditorData = Slot->GetMaterialModelEditorOnlyData();
		if (!EditorData)
		{
			return false;
		}

		UDynamicMaterialModel* MaterialModel = EditorData->GetMaterialModel();
		{
			const FDMUpdateGuard Guard;
			Layer->SetMaterialProperty(Property);
			if (!AppendLayerObject(Slot, Layer))
			{
				return false;
			}
			Layer->PostEditorDuplicate(MaterialModel, Slot);
		}

		if (Slot->IsComponentAdded())
		{
			Layer->SetComponentState(EDMComponentLifetimeState::Added);
		}

		if (UDMMaterialStage* Stage = Layer->GetFirstEnabledStage(EDMMaterialLayerStage::All))
		{
			Stage->Update(Slot, EDMUpdateType::Structure);
		}
		else
		{
			Slot->Update(Slot, EDMUpdateType::Structure);
		}

		return true;
	}

	sol::table BuildMaterialInfoTable(sol::state_view Lua, UDynamicMaterialInstance* Instance, UDynamicMaterialModelEditorOnlyData* EditorData)
	{
		sol::table Result = Lua.create_table();
		if (!Instance || !EditorData)
		{
			return Result;
		}

		Result["class_name"] = TCHAR_TO_UTF8(*Instance->GetClass()->GetName());
		Result["class_path"] = TCHAR_TO_UTF8(*Instance->GetClass()->GetPathName());
		Result["slot_count"] = EditorData->GetSlots().Num();
		Result["domain"] = static_cast<int32>(EditorData->GetDomain().GetValue());
		Result["domain_name"] = TCHAR_TO_UTF8(*DomainToString(EditorData->GetDomain().GetValue()));
		Result["blend_mode"] = static_cast<int32>(EditorData->GetBlendMode().GetValue());
		Result["blend_mode_name"] = TCHAR_TO_UTF8(*BlendModeToString(EditorData->GetBlendMode().GetValue()));
		Result["shading_model"] = static_cast<int32>(EditorData->GetShadingModel());
		Result["shading_model_name"] = TCHAR_TO_UTF8(*ShadingModelToString(EditorData->GetShadingModel()));
		Result["is_two_sided"] = EditorData->HasGeneralFlag(EDMMaterialFlagsGeneral::TwoSided);
		Result["has_pixel_animation"] = EditorData->HasMotionFlag(EDMMaterialFlagsMotion::PixelAnimation);
		Result["output_translucent_velocity"] = EditorData->HasMotionFlag(EDMMaterialFlagsMotion::OutputTranslucentVelocity);
		Result["nanite_tessellation"] = EditorData->HasUsageFlag(EDMMaterialFlagsUsage::DMMFU_Nanite);
		Result["responsive_aa"] = EditorData->HasMotionFlag(EDMMaterialFlagsMotion::ResponsiveAA);
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		Result["displacement_center"] = EditorData->GetDisplacementCenter();
		Result["displacement_magnitude"] = EditorData->GetDisplacementMagnitude();
	#else
		Result["displacement_center"] = 0.0;
		Result["displacement_magnitude"] = 0.0;
	#endif
		Result["has_generated_material"] = EditorData->GetGeneratedMaterial() != nullptr;

		int32 LayerCount = 0;
		for (UDMMaterialSlot* Slot : EditorData->GetSlots())
		{
			if (Slot)
			{
				LayerCount += Slot->GetLayers().Num();
			}
		}
		Result["layer_count"] = LayerCount;
		return Result;
	}

	sol::table BuildSlotTable(sol::state_view Lua, UDynamicMaterialModelEditorOnlyData* EditorData, UDMMaterialSlot* Slot)
	{
		sol::table Entry = Lua.create_table();
		if (!EditorData || !Slot)
		{
			return Entry;
		}

		Entry["index"] = Slot->GetIndex() + 1;
		Entry["description"] = TCHAR_TO_UTF8(*Slot->GetDescription().ToString());
		Entry["layer_count"] = Slot->GetLayers().Num();

		sol::table Properties = Lua.create_table();
		int32 PropertyIndex = 1;
		for (EDMMaterialPropertyType Property : EditorData->GetMaterialPropertiesForSlot(Slot))
		{
			Properties[PropertyIndex++] = TCHAR_TO_UTF8(PropertyToString(Property));
		}
		Entry["material_property_count"] = PropertyIndex - 1;
		Entry["material_properties"] = Properties;
		return Entry;
	}

	sol::table BuildTextureSetTextureTable(sol::state_view Lua, EDMTextureSetMaterialProperty Property, const FDMMaterialTexture& MaterialTexture)
	{
		sol::table Entry = Lua.create_table();
		Entry["property"] = TCHAR_TO_UTF8(TextureSetPropertyToString(Property));
		Entry["has_texture"] = !MaterialTexture.Texture.IsNull();
		Entry["texture_path"] = TCHAR_TO_UTF8(*MaterialTexture.Texture.ToSoftObjectPath().ToString());
		Entry["channel"] = TCHAR_TO_UTF8(*TextureChannelToString(MaterialTexture.TextureChannel));
		if (UTexture* Texture = MaterialTexture.Texture.Get())
		{
			Entry["texture_name"] = TCHAR_TO_UTF8(*Texture->GetName());
			Entry["loaded_texture_path"] = TCHAR_TO_UTF8(*Texture->GetPathName());
		}
		return Entry;
	}

	sol::table BuildTextureSetInfoTable(sol::state_view Lua, UDMTextureSet* TextureSet)
	{
		sol::table Result = Lua.create_table();
		if (!TextureSet)
		{
			return Result;
		}

		Result["class_name"] = TCHAR_TO_UTF8(*TextureSet->GetClass()->GetName());
		Result["class_path"] = TCHAR_TO_UTF8(*TextureSet->GetClass()->GetPathName());
		Result["texture_count"] = TextureSet->GetTextures().Num();

		sol::table Textures = Lua.create_table();
		int32 TextureIndex = 1;
		int32 AssignedCount = 0;
		for (const TPair<EDMTextureSetMaterialProperty, FDMMaterialTexture>& Pair : TextureSet->GetTextures())
		{
			if (!Pair.Value.Texture.IsNull())
			{
				++AssignedCount;
			}
			Textures[TextureIndex++] = BuildTextureSetTextureTable(Lua, Pair.Key, Pair.Value);
		}
		Result["assigned_texture_count"] = AssignedCount;
		Result["textures"] = Textures;
		return Result;
	}

	sol::table BuildColorTable(sol::state_view Lua, const FLinearColor& Color);

	TArray<FName> ReadParameterNames(sol::optional<sol::table> Options, const char* Key)
	{
		TArray<FName> Names;
		if (!Options.has_value())
		{
			return Names;
		}

		sol::object NamesObj = Options.value()[Key];
		if (!NamesObj.valid() || NamesObj == sol::lua_nil || !NamesObj.is<sol::table>())
		{
			return Names;
		}

		sol::table NamesTable = NamesObj.as<sol::table>();
		for (int32 Index = 1; NamesTable[Index].valid(); ++Index)
		{
			sol::object NameObj = NamesTable[Index];
			if (NameObj.is<std::string>())
			{
				Names.Add(FName(UTF8_TO_TCHAR(NameObj.as<std::string>().c_str())));
			}
		}
		return Names;
	}

	sol::table BuildActorMaterialPropertyTable(
		sol::state_view Lua,
		const FDMObjectMaterialProperty& MaterialProperty,
		const TArray<FName>& ScalarParameterNames = TArray<FName>(),
		const TArray<FName>& VectorParameterNames = TArray<FName>(),
		const TArray<FName>& TextureParameterNames = TArray<FName>())
	{
		sol::table Result = Lua.create_table();
		UObject* Outer = MaterialProperty.GetOuter();
		Result["index"] = MaterialProperty.GetIndex() + 1;
		Result["engine_index"] = MaterialProperty.GetIndex();
		Result["property_name"] = TCHAR_TO_UTF8(*MaterialProperty.GetPropertyName(/* bInIgnoreNewStatus */ true).ToString());
		Result["is_property"] = MaterialProperty.IsProperty();
		Result["is_element"] = MaterialProperty.IsElement();
		Result["outer_name"] = Outer ? TCHAR_TO_UTF8(*Outer->GetName()) : "";
		Result["outer_class"] = Outer ? TCHAR_TO_UTF8(*Outer->GetClass()->GetName()) : "";

		UMaterialInterface* Material = GetObjectMaterialCompat(MaterialProperty);
		Result["has_material"] = Material != nullptr;
		Result["material_class"] = Material ? TCHAR_TO_UTF8(*Material->GetClass()->GetName()) : "";
		Result["material_path"] = Material ? TCHAR_TO_UTF8(*Material->GetPathName()) : "";
		Result["is_dynamic_material"] = Cast<UDynamicMaterialInstance>(Material) != nullptr;

		if (ScalarParameterNames.Num() > 0)
		{
			sol::table Scalars = Lua.create_table();
			if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Material))
			{
				int32 ScalarIndex = 1;
				for (const FName& ParameterName : ScalarParameterNames)
				{
					sol::table Entry = Lua.create_table();
					Entry["name"] = TCHAR_TO_UTF8(*ParameterName.ToString());
					Entry["value"] = MID->K2_GetScalarParameterValue(ParameterName);
					Scalars[ScalarIndex++] = Entry;
					Scalars[TCHAR_TO_UTF8(*ParameterName.ToString())] = Entry;
				}
			}
			Result["scalar_parameters"] = Scalars;
		}

		if (VectorParameterNames.Num() > 0)
		{
			sol::table Vectors = Lua.create_table();
			if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Material))
			{
				int32 VectorIndex = 1;
				for (const FName& ParameterName : VectorParameterNames)
				{
					const FLinearColor Value = MID->K2_GetVectorParameterValue(ParameterName);
					sol::table Entry = Lua.create_table();
					Entry["name"] = TCHAR_TO_UTF8(*ParameterName.ToString());
					Entry["value"] = BuildColorTable(Lua, Value);
					Vectors[VectorIndex++] = Entry;
					Vectors[TCHAR_TO_UTF8(*ParameterName.ToString())] = Entry;
				}
			}
			Result["vector_parameters"] = Vectors;
		}

		if (TextureParameterNames.Num() > 0)
		{
			sol::table Textures = Lua.create_table();
			if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Material))
			{
				int32 TextureIndex = 1;
				for (const FName& ParameterName : TextureParameterNames)
				{
					UTexture* Texture = MID->K2_GetTextureParameterValue(ParameterName);
					sol::table Entry = Lua.create_table();
					Entry["name"] = TCHAR_TO_UTF8(*ParameterName.ToString());
					Entry["has_texture"] = Texture != nullptr;
					Entry["texture_name"] = Texture ? TCHAR_TO_UTF8(*Texture->GetName()) : "";
					Entry["texture_path"] = Texture ? TCHAR_TO_UTF8(*Texture->GetPathName()) : "";
					Textures[TextureIndex++] = Entry;
					Textures[TCHAR_TO_UTF8(*ParameterName.ToString())] = Entry;
				}
			}
			Result["texture_parameters"] = Textures;
		}

		return Result;
	}

	sol::table BuildExportedMaterialTable(sol::state_view Lua, UMaterial* Material)
	{
		sol::table Result = Lua.create_table();
		if (!Material)
		{
			return Result;
		}

		Result["class_name"] = TCHAR_TO_UTF8(*Material->GetClass()->GetName());
		Result["class_path"] = TCHAR_TO_UTF8(*Material->GetClass()->GetPathName());
		Result["path"] = TCHAR_TO_UTF8(*Material->GetPathName());
		Result["package_path"] = TCHAR_TO_UTF8(*Material->GetPackage()->GetName());
		Result["object_name"] = TCHAR_TO_UTF8(*Material->GetName());
		Result["blend_mode"] = static_cast<int32>(Material->GetBlendMode());
		Result["blend_mode_name"] = TCHAR_TO_UTF8(*BlendModeToString(Material->GetBlendMode()));
		Result["domain"] = static_cast<int32>(Material->MaterialDomain.GetValue());
		Result["domain_name"] = TCHAR_TO_UTF8(*DomainToString(Material->MaterialDomain.GetValue()));
		Result["is_two_sided"] = Material->IsTwoSided();
		Result["is_asset"] = Material->HasAnyFlags(RF_Public | RF_Standalone);
		Result["is_dirty"] = Material->GetPackage() ? Material->GetPackage()->IsDirty() : false;
		return Result;
	}

	sol::table BuildColorTable(sol::state_view Lua, const FLinearColor& Color)
	{
		sol::table Result = Lua.create_table();
		Result["r"] = Color.R;
		Result["g"] = Color.G;
		Result["b"] = Color.B;
		Result["a"] = Color.A;
		return Result;
	}

	sol::table BuildVector2DTable(sol::state_view Lua, const FVector2D& Value)
	{
		sol::table Result = Lua.create_table();
		Result["x"] = Value.X;
		Result["y"] = Value.Y;
		return Result;
	}

	sol::table BuildRenderTargetValueTable(sol::state_view Lua, UDMMaterialValueRenderTarget* RenderTargetValue)
	{
		sol::table Result = Lua.create_table();
		if (!RenderTargetValue)
		{
			return Result;
		}

		const FIntPoint& TextureSize = RenderTargetValue->GetTextureSize();
		Result["render_target_width"] = TextureSize.X;
		Result["render_target_height"] = TextureSize.Y;
		Result["render_target_format"] = static_cast<int32>(RenderTargetValue->GetTextureFormat());
		Result["render_target_clear_color"] = BuildColorTable(Lua, RenderTargetValue->GetClearColor());
		Result["has_render_target_texture"] = RenderTargetValue->GetRenderTarget() != nullptr;

		UDMRenderTargetRenderer* Renderer = RenderTargetValue->GetRenderer();
		Result["renderer_class"] = Renderer ? TCHAR_TO_UTF8(*Renderer->GetClass()->GetName()) : "";
		Result["renderer_class_path"] = Renderer ? TCHAR_TO_UTF8(*Renderer->GetClass()->GetPathName()) : "";
		Result["renderer_is_updating"] = Renderer ? Renderer->IsUpdating() : false;

		if (UDMRenderTargetTextRenderer* TextRenderer = Cast<UDMRenderTargetTextRenderer>(Renderer))
		{
			Result["renderer_type"] = "text";
			Result["text"] = TCHAR_TO_UTF8(*TextRenderer->GetText().ToString());
			Result["text_color"] = BuildColorTable(Lua, TextRenderer->GetTextColor());
			Result["has_shadow"] = TextRenderer->GetHasShadow();
			Result["shadow_color"] = BuildColorTable(Lua, TextRenderer->GetShadowColor());
			Result["shadow_offset"] = BuildVector2DTable(Lua, TextRenderer->GetShadowOffset());
			Result["auto_wrap_text"] = TextRenderer->GetAutoWrapText();
			Result["wrap_text_at"] = TextRenderer->GetWrapTextAt();
			Result["line_height"] = TextRenderer->GetLineHeight();
			Result["padding_left"] = TextRenderer->GetPaddingLeft();
			Result["padding_right"] = TextRenderer->GetPaddingRight();
			Result["padding_top"] = TextRenderer->GetPaddingTop();
			Result["padding_bottom"] = TextRenderer->GetPaddingBottom();
			Result["override_render_target_size"] = TextRenderer->IsOverridingRenderTargetSize();
		}
		else if (UDMRenderTargetUMGWidgetRenderer* WidgetRenderer = Cast<UDMRenderTargetUMGWidgetRenderer>(Renderer))
		{
			Result["renderer_type"] = "umg_widget";
			UClass* WidgetClass = WidgetRenderer->GetWidgetClass();
			Result["has_widget_class"] = WidgetClass != nullptr;
			Result["widget_class_name"] = WidgetClass ? TCHAR_TO_UTF8(*WidgetClass->GetName()) : "";
			Result["widget_class_path"] = WidgetClass ? TCHAR_TO_UTF8(*WidgetClass->GetPathName()) : "";

			UObject* WidgetInstance = nullptr;
			if (FObjectPropertyBase* WidgetInstanceProperty = FindFProperty<FObjectPropertyBase>(UDMRenderTargetUMGWidgetRenderer::StaticClass(), TEXT("WidgetInstance")))
			{
				WidgetInstance = WidgetInstanceProperty->GetObjectPropertyValue(WidgetInstanceProperty->ContainerPtrToValuePtr<void>(WidgetRenderer));
			}
			Result["has_widget_instance"] = WidgetInstance != nullptr;
			Result["widget_instance_class_name"] = WidgetInstance ? TCHAR_TO_UTF8(*WidgetInstance->GetClass()->GetName()) : "";
			Result["widget_instance_class_path"] = WidgetInstance ? TCHAR_TO_UTF8(*WidgetInstance->GetClass()->GetPathName()) : "";
		}
		else
		{
			Result["renderer_type"] = Renderer ? "unknown" : "";
		}

		return Result;
	}

	void AppendStageSourceDetails(sol::table Entry, UDMMaterialStageSource* Source)
	{
		if (!Source)
		{
			return;
		}

		if (UDMMaterialStageInputValue* ValueInput = Cast<UDMMaterialStageInputValue>(Source))
		{
			if (UDMMaterialValue* Value = ValueInput->GetValue())
			{
				Entry["value_class"] = TCHAR_TO_UTF8(*Value->GetClass()->GetName());
				Entry["value_type"] = TCHAR_TO_UTF8(*ValueTypeToString(Value->GetType()));
				Entry["value_is_local"] = Value->IsLocal();
				Entry["value_parameter_name"] = TCHAR_TO_UTF8(*Value->GetMaterialParameterName().ToString());
				if (UDMMaterialValueRenderTarget* RenderTargetValue = Cast<UDMMaterialValueRenderTarget>(Value))
				{
					sol::state_view Lua = Entry.lua_state();
					Entry["render_target"] = BuildRenderTargetValueTable(Lua, RenderTargetValue);
				}
				if (UDMMaterialValueTexture* TextureValue = Cast<UDMMaterialValueTexture>(Value))
				{
					if (UTexture* Texture = TextureValue->GetValue())
					{
						Entry["texture_name"] = TCHAR_TO_UTF8(*Texture->GetName());
						Entry["texture_path"] = TCHAR_TO_UTF8(*Texture->GetPathName());
					}
				}
			}
		}

		if (UDMMaterialStageInputTextureUV* TextureUVInput = Cast<UDMMaterialStageInputTextureUV>(Source))
		{
			Entry["has_texture_uv"] = TextureUVInput->GetTextureUV() != nullptr;
		}

		if (UDMMaterialStageInputFunction* FunctionInput = Cast<UDMMaterialStageInputFunction>(Source))
		{
			if (UMaterialFunctionInterface* Function = FunctionInput->GetMaterialFunction())
			{
				Entry["material_function_path"] = TCHAR_TO_UTF8(*Function->GetPathName());
				Entry["material_function_name"] = TCHAR_TO_UTF8(*Function->GetName());
			}
		}

		if (UDMMaterialStageInputExpression* ExpressionInput = Cast<UDMMaterialStageInputExpression>(Source))
		{
			if (UDMMaterialStageExpression* Expression = ExpressionInput->GetMaterialStageExpression())
			{
				Entry["expression_class"] = TCHAR_TO_UTF8(*Expression->GetClass()->GetName());
			}
			if (UDMMaterialSubStage* SubStage = ExpressionInput->GetSubStage())
			{
				Entry["has_substage"] = true;
			}
		}

		if (UDMMaterialStageInputGradient* GradientInput = Cast<UDMMaterialStageInputGradient>(Source))
		{
			if (UClass* GradientClass = GradientInput->GetMaterialStageGradientClass())
			{
				Entry["gradient_class"] = TCHAR_TO_UTF8(*GradientClass->GetName());
			}
			if (UDMMaterialStageGradientLinear* LinearGradient = Cast<UDMMaterialStageGradientLinear>(GradientInput->GetMaterialStageGradient()))
			{
				Entry["gradient_tiling"] = TCHAR_TO_UTF8(*LinearGradientTilingToString(LinearGradient->GetTilingType()));
			}
		}

		if (UDMMaterialStageGradient* GradientSource = Cast<UDMMaterialStageGradient>(Source))
		{
			Entry["gradient_class"] = TCHAR_TO_UTF8(*GradientSource->GetClass()->GetName());
			if (UDMMaterialStageGradientLinear* LinearGradient = Cast<UDMMaterialStageGradientLinear>(GradientSource))
			{
				Entry["gradient_tiling"] = TCHAR_TO_UTF8(*LinearGradientTilingToString(LinearGradient->GetTilingType()));
			}
		}
	}

	sol::table BuildStageTable(sol::state_view Lua, UDMMaterialStage* Stage, const FString& StageTypeName, int32 StageIndex)
	{
		sol::table StageEntry = Lua.create_table();
		if (!Stage)
		{
			return StageEntry;
		}

		StageEntry["index"] = StageIndex;
		StageEntry["enabled"] = Stage->IsEnabled();
		StageEntry["stage_type"] = TCHAR_TO_UTF8(*StageTypeName);
		if (UDMMaterialStageSource* Source = Stage->GetSource())
		{
			StageEntry["source_class"] = TCHAR_TO_UTF8(*Source->GetClass()->GetName());
			AppendStageSourceDetails(StageEntry, Source);
		}

		sol::table Inputs = Lua.create_table();
		int32 InputIndex = 1;
		for (UDMMaterialStageInput* Input : Stage->GetInputs())
		{
			if (!Input)
			{
				continue;
			}
				sol::table InputEntry = Lua.create_table();
				InputEntry["index"] = InputIndex;
				InputEntry["input_class"] = TCHAR_TO_UTF8(*Input->GetClass()->GetName());
				AppendStageSourceDetails(InputEntry, Input);
				if (UDMMaterialStageInputExpression* ExpressionInput = Cast<UDMMaterialStageInputExpression>(Input))
				{
					if (UDMMaterialSubStage* SubStage = ExpressionInput->GetSubStage())
					{
						InputEntry["substage"] = BuildStageTable(Lua, SubStage, TEXT("substage"), 1);
				}
			}
			Inputs[InputIndex++] = InputEntry;
		}
		StageEntry["input_count"] = InputIndex - 1;
		StageEntry["inputs"] = Inputs;
		return StageEntry;
	}

	sol::table BuildEffectTable(sol::state_view Lua, UDMMaterialEffect* Effect)
	{
		sol::table Entry = Lua.create_table();
		if (!Effect)
		{
			return Entry;
		}

		Entry["index"] = Effect->FindIndex() + 1;
		Entry["class_name"] = TCHAR_TO_UTF8(*Effect->GetClass()->GetName());
		Entry["class_path"] = TCHAR_TO_UTF8(*Effect->GetClass()->GetPathName());
		Entry["enabled"] = Effect->IsEnabled();
		Entry["target"] = TCHAR_TO_UTF8(*EffectTargetToString(Effect->GetEffectTarget()));
		Entry["name"] = TCHAR_TO_UTF8(*Effect->GetEffectName().ToString());
		Entry["description"] = TCHAR_TO_UTF8(*Effect->GetEffectDescription().ToString());

		if (UObject* Asset = GetMaterialEffectAssetCompat(Effect))
		{
			Entry["asset_path"] = TCHAR_TO_UTF8(*Asset->GetPathName());
		}
		else
		{
			Entry["asset_path"] = "";
		}

		if (UDMMaterialEffectFunction* FunctionEffect = Cast<UDMMaterialEffectFunction>(Effect))
		{
			UMaterialFunctionInterface* Function = FunctionEffect->GetMaterialFunction();
			Entry["material_function_path"] = Function ? TCHAR_TO_UTF8(*Function->GetPathName()) : "";
			Entry["material_function_name"] = Function ? TCHAR_TO_UTF8(*Function->GetName()) : "";

			sol::table Inputs = Lua.create_table();
			int32 InputIndex = 1;
			for (UDMMaterialValue* Value : FunctionEffect->BP_GetInputValues())
			{
				sol::table InputEntry = Lua.create_table();
				InputEntry["index"] = InputIndex;
				InputEntry["has_value"] = Value != nullptr;
				if (Value)
				{
					InputEntry["value_class"] = TCHAR_TO_UTF8(*Value->GetClass()->GetName());
					InputEntry["value_type"] = TCHAR_TO_UTF8(*ValueTypeToString(Value->GetType()));
					InputEntry["value_is_local"] = Value->IsLocal();
				}
				Inputs[InputIndex++] = InputEntry;
			}
			Entry["input_count"] = InputIndex - 1;
			Entry["inputs"] = Inputs;
		}
		else
		{
			Entry["material_function_path"] = "";
			Entry["material_function_name"] = "";
			Entry["input_count"] = 0;
			Entry["inputs"] = Lua.create_table();
		}

		return Entry;
	}

	sol::table BuildEffectStackTable(sol::state_view Lua, UDMMaterialEffectStack* EffectStack)
	{
		sol::table Entry = Lua.create_table();
		Entry["effect_stack_enabled"] = EffectStack ? EffectStack->IsEnabled() : false;
		sol::table Effects = Lua.create_table();
		int32 EffectIndex = 1;
		if (EffectStack)
		{
			for (UDMMaterialEffect* Effect : EffectStack->BP_GetEffects())
			{
				if (!Effect)
				{
					continue;
				}
				Effects[EffectIndex++] = BuildEffectTable(Lua, Effect);
			}
		}
		Entry["effect_count"] = EffectIndex - 1;
		Entry["effects"] = Effects;
		return Entry;
	}

	sol::table BuildLayerTable(sol::state_view Lua, UDMMaterialLayerObject* Layer)
	{
		sol::table Entry = Lua.create_table();
		if (!Layer)
		{
			return Entry;
		}

		Entry["index"] = Layer->FindIndex() + 1;
		Entry["name"] = TCHAR_TO_UTF8(*Layer->GetLayerName().ToString());
		Entry["enabled"] = Layer->IsEnabled();
		Entry["material_property"] = TCHAR_TO_UTF8(PropertyToString(Layer->GetMaterialProperty()));
		Entry["texture_uv_linked"] = Layer->IsTextureUVLinkEnabled();

		sol::table Stages = Lua.create_table();
		int32 StageIndex = 1;
		for (UDMMaterialStage* Stage : Layer->GetStages(EDMMaterialLayerStage::All, false))
		{
			if (!Stage)
			{
				continue;
			}
			Stages[StageIndex] = BuildStageTable(Lua, Stage, StageTypeToString(Layer->GetStageType(Stage)), StageIndex);
			++StageIndex;
		}
		Entry["stage_count"] = StageIndex - 1;
		Entry["stages"] = Stages;
		sol::table EffectState = BuildEffectStackTable(Lua, Layer->GetEffectStack());
		Entry["effect_stack_enabled"] = EffectState["effect_stack_enabled"];
		Entry["effect_count"] = EffectState["effect_count"];
		Entry["effects"] = EffectState["effects"];
		return Entry;
	}

	UDMMaterialSlot* ResolveSlot(UDynamicMaterialModelEditorOnlyData* EditorData, EDMMaterialPropertyType Property, bool bCreate)
	{
		if (!EditorData)
		{
			return nullptr;
		}
		UDMMaterialSlot* Slot = EditorData->GetSlotForMaterialProperty(Property);
		if (!Slot && bCreate)
		{
			Slot = EditorData->AddSlotForMaterialProperty(Property);
		}
		return Slot;
	}

	UDMMaterialLayerObject* ResolveLayerFromOptions(UDynamicMaterialModelEditorOnlyData* EditorData, sol::table Options, EDMMaterialPropertyType& OutProperty, int32& OutIndex)
	{
		const std::string PropertyString = Options.get_or<std::string>("property", "BaseColor");
		OutProperty = EDMMaterialPropertyType::BaseColor;
		if (!ParseMaterialProperty(NeoLuaStr::ToFString(PropertyString), OutProperty))
		{
			return nullptr;
		}

		OutIndex = FMath::Max(Options.get_or("layer_index", Options.get_or("index", 1)), 1) - 1;
		UDMMaterialSlot* Slot = ResolveSlot(EditorData, OutProperty, false);
		return Slot ? Slot->GetLayer(OutIndex) : nullptr;
	}

	UDMMaterialStage* ResolveStageFromOptions(UDynamicMaterialModelEditorOnlyData* EditorData, sol::table Options, EDMMaterialPropertyType& OutProperty, int32& OutLayerIndex, int32& OutStageIndex)
	{
		UDMMaterialLayerObject* Layer = ResolveLayerFromOptions(EditorData, Options, OutProperty, OutLayerIndex);
		if (!Layer)
		{
			return nullptr;
		}

		sol::object StageTypeObj = Options["stage_type"];
		if (StageTypeObj.valid() && StageTypeObj != sol::lua_nil && StageTypeObj.is<std::string>())
		{
			const FString StageType = NeoLuaStr::ToFString(StageTypeObj.as<std::string>()).ToLower();
			if (StageType == TEXT("base"))
			{
				OutStageIndex = 0;
				return Layer->GetStage(EDMMaterialLayerStage::Base);
			}
			if (StageType == TEXT("mask"))
			{
				OutStageIndex = 1;
				return Layer->GetStage(EDMMaterialLayerStage::Mask);
			}
			return nullptr;
		}

		OutStageIndex = FMath::Max(Options.get_or("stage_index", 1), 1) - 1;
		const TArray<UDMMaterialStage*> Stages = Layer->GetStages(EDMMaterialLayerStage::All, false);
		return Stages.IsValidIndex(OutStageIndex) ? Stages[OutStageIndex] : nullptr;
	}

	UDMMaterialStageSource* ChangeStageSourceByType(UDMMaterialStage* Stage, const FString& SourceType, EDMValueType ValueType, TSubclassOf<UDMMaterialStageGradient> GradientClass = nullptr)
	{
		if (!Stage)
		{
			return nullptr;
		}

		TSubclassOf<UDMMaterialValue> ValueClass = UDMValueDefinitionLibrary::GetValueDefinition(ValueType).GetValueClass();
		if (SourceType == TEXT("localvalue") || SourceType == TEXT("local"))
		{
			return UDMMaterialStageInputValue::ChangeStageSource_NewLocalValue(Stage, ValueClass);
		}
		if (SourceType == TEXT("globalvalue") || SourceType == TEXT("global"))
		{
			return UDMMaterialStageInputValue::ChangeStageSource_NewValue(Stage, ValueClass);
		}
		if (SourceType == TEXT("uv") || SourceType == TEXT("textureuv"))
		{
			return UDMMaterialStageInputTextureUV::ChangeStageSource_UV(Stage, true);
		}
		if (SourceType == TEXT("gradient") || SourceType == TEXT("lineargradient") || SourceType == TEXT("radialgradient"))
		{
			if (!GradientClass)
			{
				GradientClass = SourceType == TEXT("radialgradient")
				? UDMMaterialStageGradientRadial::StaticClass()
				: UDMMaterialStageGradientLinear::StaticClass();
			}
			return UDMMaterialStageGradient::ChangeStageSource_Gradient(Stage, GradientClass);
		}
		return nullptr;
	}

	UDMMaterialStageInput* ChangeStageInputByType(UDMMaterialStage* Stage, int32 InputIndex, int32 InputChannel, int32 OutputChannel, const FString& SourceType, EDMValueType ValueType, TSubclassOf<UDMMaterialStageGradient> GradientClass = nullptr)
	{
		if (!Stage)
		{
			return nullptr;
		}

		TSubclassOf<UDMMaterialValue> ValueClass = UDMValueDefinitionLibrary::GetValueDefinition(ValueType).GetValueClass();
		if (SourceType == TEXT("localvalue") || SourceType == TEXT("local"))
		{
			return UDMMaterialStageInputValue::ChangeStageInput_NewLocalValue(Stage, InputIndex, InputChannel, ValueClass, OutputChannel);
		}
		if (SourceType == TEXT("globalvalue") || SourceType == TEXT("global"))
		{
			return UDMMaterialStageInputValue::ChangeStageInput_NewValue(Stage, InputIndex, InputChannel, ValueClass, OutputChannel);
		}
		if (SourceType == TEXT("uv") || SourceType == TEXT("textureuv"))
		{
			return UDMMaterialStageInputTextureUV::ChangeStageInput_UV(Stage, InputIndex, InputChannel, OutputChannel);
		}
		if (SourceType == TEXT("gradient") || SourceType == TEXT("lineargradient") || SourceType == TEXT("radialgradient"))
		{
			if (!GradientClass)
			{
				GradientClass = SourceType == TEXT("radialgradient")
				? UDMMaterialStageGradientRadial::StaticClass()
				: UDMMaterialStageGradientLinear::StaticClass();
			}
			return UDMMaterialStageInputGradient::ChangeStageInput_Gradient(Stage, GradientClass, InputIndex, InputChannel, OutputChannel);
		}
		return nullptr;
	}

	void ApplyGradientOptions(UDMMaterialStageSource* Source, const sol::table& Options)
	{
		UDMMaterialStageGradient* Gradient = Cast<UDMMaterialStageGradient>(Source);
		if (!Gradient)
		{
			if (UDMMaterialStageInputGradient* GradientInput = Cast<UDMMaterialStageInputGradient>(Source))
			{
				Gradient = GradientInput->GetMaterialStageGradient();
			}
		}
		if (!Gradient)
		{
			return;
		}

		if (UDMMaterialStageGradientLinear* LinearGradient = Cast<UDMMaterialStageGradientLinear>(Gradient))
		{
			if (sol::optional<std::string> Tiling = Options.get<sol::optional<std::string>>("gradient_tiling"))
			{
				LinearGradient->SetTilingType(ParseLinearGradientTiling(NeoLuaStr::ToFString(*Tiling), LinearGradient->GetTilingType()));
			}
		}
	}

	UDMMaterialValueRenderTarget* FindRenderTargetValue(UDMMaterialStage* Stage)
	{
		if (!Stage)
		{
			return nullptr;
		}

		for (UDMMaterialStageInput* Input : Stage->GetInputs())
		{
			if (!Input)
			{
				continue;
			}

			if (UDMMaterialStageInputValue* ValueInput = Cast<UDMMaterialStageInputValue>(Input))
			{
				if (UDMMaterialValueRenderTarget* RenderTargetValue = Cast<UDMMaterialValueRenderTarget>(ValueInput->GetValue()))
				{
					return RenderTargetValue;
				}
			}

			if (UDMMaterialStageInputExpression* ExpressionInput = Cast<UDMMaterialStageInputExpression>(Input))
			{
				if (UDMMaterialValueRenderTarget* RenderTargetValue = FindRenderTargetValue(ExpressionInput->GetSubStage()))
				{
					return RenderTargetValue;
				}
			}
		}

		return nullptr;
	}

	UDMMaterialValueRenderTarget* FindRenderTargetValue(UDMMaterialLayerObject* Layer)
	{
		if (!Layer)
		{
			return nullptr;
		}

		for (UDMMaterialStage* Stage : Layer->GetStages(EDMMaterialLayerStage::All, false))
		{
			if (UDMMaterialValueRenderTarget* RenderTargetValue = FindRenderTargetValue(Stage))
			{
				return RenderTargetValue;
			}
		}

		return nullptr;
	}

	bool ReadIntPoint(sol::table Options, const char* Key, FIntPoint& OutValue)
	{
		sol::object ValueObj = Options[Key];
		if (!ValueObj.valid() || ValueObj == sol::lua_nil || !ValueObj.is<sol::table>())
		{
			return false;
		}
		sol::table Value = ValueObj.as<sol::table>();
		OutValue.X = Value.get_or("x", Value.get_or("w", Value.get_or(1, OutValue.X)));
		OutValue.Y = Value.get_or("y", Value.get_or("h", Value.get_or(2, OutValue.Y)));
		return true;
	}

	bool ReadVector2D(sol::table Options, const char* Key, FVector2D& OutValue)
	{
		sol::object ValueObj = Options[Key];
		if (!ValueObj.valid() || ValueObj == sol::lua_nil || !ValueObj.is<sol::table>())
		{
			return false;
		}
		sol::table Value = ValueObj.as<sol::table>();
		OutValue.X = Value.get_or("x", Value.get_or(1, OutValue.X));
		OutValue.Y = Value.get_or("y", Value.get_or(2, OutValue.Y));
		return true;
	}

	bool ReadLinearColor(sol::table Options, const char* Key, FLinearColor& OutValue)
	{
		sol::object ValueObj = Options[Key];
		if (!ValueObj.valid() || ValueObj == sol::lua_nil || !ValueObj.is<sol::table>())
		{
			return false;
		}
		sol::table Value = ValueObj.as<sol::table>();
		OutValue.R = Value.get_or("r", Value.get_or(1, OutValue.R));
		OutValue.G = Value.get_or("g", Value.get_or(2, OutValue.G));
		OutValue.B = Value.get_or("b", Value.get_or(3, OutValue.B));
		OutValue.A = Value.get_or("a", Value.get_or(4, OutValue.A));
		return true;
	}
}

static TArray<FLuaFunctionDoc> DynamicMaterialDocs = {};

REGISTER_LUA_BINDING(DynamicMaterial, DynamicMaterialDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("_enrich_dm_texture_set", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);

		AssetObj["help"] = []()
		{
			return "DMTextureSet enrichment:\n"
				"  info()\n"
				"  list('textures')\n"
				"  configure('texture', {property='BaseColor', texture='/Engine/EngineResources/DefaultTexture', channel='rgb|rgba|r|g|b|a'})\n"
				"  remove('texture', {property='BaseColor'})";
		};

		AssetObj["info"] = [&Session](sol::table Self, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDMTextureSet* TextureSet = ResolveTextureSet(Self);
			if (!TextureSet)
			{
				Session.Log(TEXT("[FAIL] texture_set info -> asset no longer valid"));
				return sol::lua_nil;
			}

			sol::table Result = BuildTextureSetInfoTable(InnerLua, TextureSet);
			Session.Log(FString::Printf(TEXT("[OK] texture_set info() -> %d assigned textures"), Result.get<int32>("assigned_texture_count")));
			return sol::make_object(InnerLua, Result);
		};

		AssetObj["list"] = [&Session](sol::table Self, const std::string& What, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDMTextureSet* TextureSet = ResolveTextureSet(Self);
			if (!TextureSet)
			{
				Session.Log(TEXT("[FAIL] texture_set list -> asset no longer valid"));
				return sol::lua_nil;
			}

			const FString FWhat = NeoLuaStr::ToFString(What).ToLower();
			if (FWhat != TEXT("textures"))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] texture_set list(\"%s\") -> expected 'textures'"), *FWhat));
				return sol::lua_nil;
			}

			sol::table Result = InnerLua.create_table();
			int32 OutIndex = 1;
			for (const TPair<EDMTextureSetMaterialProperty, FDMMaterialTexture>& Pair : TextureSet->GetTextures())
			{
				Result[OutIndex++] = BuildTextureSetTextureTable(InnerLua, Pair.Key, Pair.Value);
			}
			Session.Log(FString::Printf(TEXT("[OK] texture_set list(\"textures\") -> %d"), OutIndex - 1));
			return sol::make_object(InnerLua, Result);
		};

		AssetObj["configure"] = [&Session](sol::table Self, const std::string& What, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDMTextureSet* TextureSet = ResolveTextureSet(Self);
			if (!TextureSet)
			{
				Session.Log(TEXT("[FAIL] texture_set configure -> asset no longer valid"));
				return sol::lua_nil;
			}

			const FString FWhat = NeoLuaStr::ToFString(What).ToLower();
			if (FWhat != TEXT("texture"))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] texture_set configure(\"%s\") -> expected 'texture'"), *FWhat));
				return sol::lua_nil;
			}

			const std::string PropertyString = Options.get_or<std::string>("property", "");
			EDMTextureSetMaterialProperty Property = EDMTextureSetMaterialProperty::None;
			if (PropertyString.empty() || !ParseTextureSetProperty(NeoLuaStr::ToFString(PropertyString), Property))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] texture_set configure(\"texture\") -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
				return sol::lua_nil;
			}

			const std::string TexturePathString = Options.get_or<std::string>("texture", "");
			UTexture* Texture = TexturePathString.empty()
				? nullptr
				: NeoLuaAsset::ResolveWithRegistry<UTexture>(NeoLuaStr::ToFString(TexturePathString));
			if (!Texture)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] texture_set configure(\"texture\") -> texture not found: %s"), *NeoLuaStr::ToFString(TexturePathString)));
				return sol::lua_nil;
			}

			const std::string ChannelString = Options.get_or<std::string>("channel", "rgba");
			EDMTextureChannelMask Channel = EDMTextureChannelMask::RGBA;
			if (!ParseTextureChannel(NeoLuaStr::ToFString(ChannelString), Channel))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] texture_set configure(\"texture\") -> unknown channel mask '%s'"), *NeoLuaStr::ToFString(ChannelString)));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Configure Texture Set")));
			TextureSet->Modify();
			FDMMaterialTexture MaterialTexture;
			MaterialTexture.Texture = Texture;
			MaterialTexture.TextureChannel = Channel;
			TextureSet->SetMaterialTexture(Property, MaterialTexture);
			TextureSet->MarkPackageDirty();

			Session.Log(FString::Printf(TEXT("[OK] texture_set configure(\"texture\") -> %s = %s"), TextureSetPropertyToString(Property), *Texture->GetPathName()));
			return sol::make_object(InnerLua, BuildTextureSetTextureTable(InnerLua, Property, MaterialTexture));
		};

		AssetObj["remove"] = [&Session](sol::table Self, const std::string& What, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDMTextureSet* TextureSet = ResolveTextureSet(Self);
			if (!TextureSet)
			{
				Session.Log(TEXT("[FAIL] texture_set remove -> asset no longer valid"));
				return sol::lua_nil;
			}

			const FString FWhat = NeoLuaStr::ToFString(What).ToLower();
			if (FWhat != TEXT("texture"))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] texture_set remove(\"%s\") -> expected 'texture'"), *FWhat));
				return sol::lua_nil;
			}

			const std::string PropertyString = Options.get_or<std::string>("property", "");
			EDMTextureSetMaterialProperty Property = EDMTextureSetMaterialProperty::None;
			if (PropertyString.empty() || !ParseTextureSetProperty(NeoLuaStr::ToFString(PropertyString), Property))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] texture_set remove(\"texture\") -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Remove Texture Set Texture")));
			TextureSet->Modify();
			FDMMaterialTexture EmptyTexture;
			TextureSet->SetMaterialTexture(Property, EmptyTexture);
			TextureSet->MarkPackageDirty();

			sol::table Result = BuildTextureSetTextureTable(InnerLua, Property, EmptyTexture);
			Result["removed"] = true;
			Session.Log(FString::Printf(TEXT("[OK] texture_set remove(\"texture\") -> %s"), TextureSetPropertyToString(Property)));
			return sol::make_object(InnerLua, Result);
		};

		return AssetObj;
	});

	Lua.set_function("_enrich_dynamic_material", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);

		AssetObj["help"] = []()
		{
			return "DynamicMaterial enrichment:\n"
				"  info()\n"
				"  list('slots'|'layers', {property='BaseColor'})\n"
				"  list('effects', {property='BaseColor', layer_index=1})\n"
				"  list('actor_materials', {actor='ActorLabel'})\n"
				"  add('layer', {property='BaseColor', source_type='local_value|global_value|uv|gradient|text_renderer|umg_renderer', value_type='float3_rgb', name='Layer'})\n"
				"  add('effect', {property='BaseColor', layer_index=1, function_path='/DynamicMaterial/MaterialFunctions/Effects/Color/MF_Invert_RGB.MF_Invert_RGB'})\n"
				"  configure('material', {domain='Surface', blend_mode='Translucent', shading_model='Unlit', two_sided=true})\n"
				"  configure('texture_set', {path='/Game/TS', replace_slots=true})\n"
				"  configure('actor_material', {actor='ActorLabel', index=1})\n"
				"  configure('export_generated_material', {path='/Game/M_Exported'})\n"
				"  configure('renderer', {property='BaseColor', layer_index=1, text='Label', widget_class='/Script/UMG.TextBlock', texture_size={x=256,y=128}})\n"
				"  configure('effect', {property='BaseColor', layer_index=1, effect_index=1, enabled=false, new_index=2})\n"
				"  configure('stage_source', {property='BaseColor', layer_index=1, stage_index=1, source_type='local_value|global_value|uv|gradient', value_type='float3_rgb'})\n"
				"  configure('stage_input', {property='BaseColor', layer_index=1, stage_index=1, input_index=2, source_type='local_value|global_value|uv|gradient', value_type='float1'})\n"
				"  configure('slot', {property='Roughness', assign_to_property='BaseColor'})\n"
				"  configure('layer', {property='BaseColor', index=1, new_index=2, name='Layer', enabled=true, texture_uv_linked=true})\n"
				"  serialize('layer', {property='BaseColor', index=1})\n"
				"  add('serialized_layer', {property='BaseColor', data='<serialized layer string>'})\n"
				"  remove('slot'|'layer'|'effect', {property='BaseColor', index=1, effect_index=1})";
		};

		AssetObj["info"] = [&Session](sol::table Self, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] info -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			sol::table Result = BuildMaterialInfoTable(InnerLua, Instance, EditorData);

			Session.Log(FString::Printf(TEXT("[OK] info() -> DynamicMaterialInstance, %d slots, %d layers"),
				EditorData->GetSlots().Num(), Result.get<int32>("layer_count")));
			return sol::make_object(InnerLua, Result);
		};

		AssetObj["list"] = [&Session](sol::table Self, const std::string& What, sol::optional<sol::table> Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] list -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const FString FWhat = NeoLuaStr::ToFString(What).ToLower();
			EDMMaterialPropertyType FilterProperty = EDMMaterialPropertyType::None;
			bool bHasPropertyFilter = false;
			if (Options.has_value())
			{
				sol::object PropertyObj = Options.value()["property"];
				if (PropertyObj.valid() && PropertyObj != sol::lua_nil && PropertyObj.is<std::string>())
				{
					bHasPropertyFilter = ParseMaterialProperty(NeoLuaStr::ToFString(PropertyObj.as<std::string>()), FilterProperty);
				}
			}

			sol::table Result = InnerLua.create_table();
			int32 OutIndex = 1;
			if (FWhat == TEXT("slots"))
			{
				for (UDMMaterialSlot* Slot : EditorData->GetSlots())
				{
					if (!Slot)
					{
						continue;
					}
					if (bHasPropertyFilter && Slot != EditorData->GetSlotForMaterialProperty(FilterProperty))
					{
						continue;
					}
					Result[OutIndex++] = BuildSlotTable(InnerLua, EditorData, Slot);
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"slots\") -> %d"), OutIndex - 1));
				return sol::make_object(InnerLua, Result);
			}

			if (FWhat == TEXT("layers"))
			{
				for (UDMMaterialSlot* Slot : EditorData->GetSlots())
				{
					if (!Slot)
					{
						continue;
					}
					for (UDMMaterialLayerObject* Layer : Slot->GetLayers())
					{
						if (!Layer || (bHasPropertyFilter && Layer->GetMaterialProperty() != FilterProperty))
						{
							continue;
						}
						Result[OutIndex++] = BuildLayerTable(InnerLua, Layer);
					}
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"layers\") -> %d"), OutIndex - 1));
				return sol::make_object(InnerLua, Result);
			}

			if (FWhat == TEXT("effects"))
			{
				if (!Options.has_value())
				{
					Session.Log(TEXT("[FAIL] list(\"effects\") -> options are required"));
					return sol::lua_nil;
				}

				EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
				int32 LayerIndex = INDEX_NONE;
				UDMMaterialLayerObject* Layer = ResolveLayerFromOptions(EditorData, Options.value(), Property, LayerIndex);
				if (!Layer)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"effects\") -> no layer for property/index %d"), LayerIndex + 1));
					return sol::lua_nil;
				}

				sol::table EffectState = BuildEffectStackTable(InnerLua, Layer->GetEffectStack());
				Session.Log(FString::Printf(TEXT("[OK] list(\"effects\") -> %d"), EffectState.get<int32>("effect_count")));
				return sol::make_object(InnerLua, EffectState.get<sol::table>("effects"));
			}

			if (FWhat == TEXT("actormaterials") || FWhat == TEXT("actor_materials"))
			{
				if (!Options.has_value())
				{
					Session.Log(TEXT("[FAIL] list(\"actor_materials\") -> options.actor is required"));
					return sol::lua_nil;
				}

				AActor* Actor = ResolveActorFromOptions(Options.value());
				if (!Actor)
				{
					Session.Log(TEXT("[FAIL] list(\"actor_materials\") -> actor not found"));
					return sol::lua_nil;
				}

				const TArray<FName> ScalarParameterNames = ReadParameterNames(Options, "scalar_parameters");
				const TArray<FName> VectorParameterNames = ReadParameterNames(Options, "vector_parameters");
				const TArray<FName> TextureParameterNames = ReadParameterNames(Options, "texture_parameters");
				TArray<FDMObjectMaterialProperty> ActorProperties = UDMMaterialInstanceFunctionLibrary::GetActorMaterialProperties(Actor);
				for (const FDMObjectMaterialProperty& MaterialProperty : ActorProperties)
				{
					if (!MaterialProperty.IsValid())
					{
						continue;
					}
					Result[OutIndex++] = BuildActorMaterialPropertyTable(InnerLua, MaterialProperty, ScalarParameterNames, VectorParameterNames, TextureParameterNames);
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"actor_materials\") -> %d"), OutIndex - 1));
				return sol::make_object(InnerLua, Result);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> expected 'slots', 'layers', 'effects', or 'actor_materials'"), *FWhat));
			return sol::lua_nil;
		};

		AssetObj["serialize"] = [&Session](sol::table Self, const std::string& What, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] serialize -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const FString FWhat = NeoLuaStr::ToFString(What).ToLower();
			if (FWhat != TEXT("layer"))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] serialize(\"%s\") -> expected 'layer'"), *FWhat));
				return sol::lua_nil;
			}

			EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
			int32 LayerIndex = INDEX_NONE;
			UDMMaterialLayerObject* Layer = ResolveLayerFromOptions(EditorData, Options, Property, LayerIndex);
			if (!Layer)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] serialize(\"layer\") -> no %s layer at index %d"), PropertyToString(Property), LayerIndex + 1));
				return sol::lua_nil;
			}

			const FString SerializedString = SerializeLayerToString(Layer);
			if (SerializedString.IsEmpty())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] serialize(\"layer\") -> %s[%d] produced empty data"), PropertyToString(Property), LayerIndex + 1));
				return sol::lua_nil;
			}

			sol::table Result = InnerLua.create_table();
			Result["property"] = TCHAR_TO_UTF8(PropertyToString(Property));
			Result["index"] = LayerIndex + 1;
			Result["data"] = TCHAR_TO_UTF8(*SerializedString);
			Result["byte_count"] = SerializedString.Len();
			Result["layer"] = BuildLayerTable(InnerLua, Layer);
			Session.Log(FString::Printf(TEXT("[OK] serialize(\"layer\") -> %s[%d], %d chars"), PropertyToString(Property), LayerIndex + 1, SerializedString.Len()));
			return sol::make_object(InnerLua, Result);
		};

		AssetObj["add"] = [&Session](sol::table Self, const std::string& What, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] add -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const FString FWhat = NeoLuaStr::ToFString(What).ToLower();
			if (FWhat == TEXT("effect"))
				{
					EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
					int32 LayerIndex = INDEX_NONE;
				UDMMaterialLayerObject* Layer = ResolveLayerFromOptions(EditorData, Options, Property, LayerIndex);
				if (!Layer)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"effect\") -> no %s layer at index %d"), PropertyToString(Property), LayerIndex + 1));
					return sol::lua_nil;
				}

				UDMMaterialEffectStack* EffectStack = Layer->GetEffectStack();
				if (!EffectStack)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"effect\") -> %s[%d] has no effect stack"), PropertyToString(Property), LayerIndex + 1));
					return sol::lua_nil;
				}

				std::string FunctionPathString = Options.get_or<std::string>("function_path", "");
				if (FunctionPathString.empty())
				{
					FunctionPathString = Options.get_or<std::string>("material_function", "");
				}
				UMaterialFunctionInterface* Function = FunctionPathString.empty()
					? nullptr
					: NeoLuaAsset::Resolve<UMaterialFunctionInterface>(NeoLuaStr::ToFString(FunctionPathString));
				if (!Function)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"effect\") -> material function not found: %s"), *NeoLuaStr::ToFString(FunctionPathString)));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Add Effect")));
				Instance->Modify();
				EditorData->Modify();
				Layer->Modify();
				EffectStack->Modify();

				UDMMaterialEffect* Effect = UDMMaterialEffect::CreateEffect(EffectStack, UDMMaterialEffectFunction::StaticClass());
				UDMMaterialEffectFunction* FunctionEffect = Cast<UDMMaterialEffectFunction>(Effect);
				if (!FunctionEffect || !FunctionEffect->SetMaterialFunction(Function))
				{
					Session.Log(TEXT("[FAIL] add(\"effect\") -> engine API failed to create effect function"));
					return sol::lua_nil;
				}

				sol::object EnabledObj = Options["enabled"];
				if (EnabledObj.valid() && EnabledObj != sol::lua_nil && EnabledObj.is<bool>())
				{
					FunctionEffect->SetEnabled(EnabledObj.as<bool>());
				}

				if (!EffectStack->AddEffect(FunctionEffect))
				{
					Session.Log(TEXT("[FAIL] add(\"effect\") -> engine API refused to add effect to stack"));
					return sol::lua_nil;
				}

				RequestBuildAndDirty(Instance, EditorData);
				Session.Log(FString::Printf(TEXT("[OK] add(\"effect\") -> %s[%d] %s"), PropertyToString(Property), LayerIndex + 1, *Function->GetPathName()));
				return sol::make_object(InnerLua, BuildEffectTable(InnerLua, FunctionEffect));
			}

			if (FWhat == TEXT("serializedlayer") || FWhat == TEXT("serialized_layer"))
			{
				const std::string PropertyString = Options.get_or<std::string>("property", "BaseColor");
				EDMMaterialPropertyType Property = EDMMaterialPropertyType::BaseColor;
				if (!ParseMaterialProperty(NeoLuaStr::ToFString(PropertyString), Property))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"serialized_layer\") -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
					return sol::lua_nil;
				}

				const std::string SerializedString = Options.get_or<std::string>("data", "");
				if (SerializedString.empty())
				{
					Session.Log(TEXT("[FAIL] add(\"serialized_layer\") -> data is required"));
					return sol::lua_nil;
				}

				UDMMaterialSlot* Slot = ResolveSlot(EditorData, Property, true);
				if (!Slot)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"serialized_layer\") -> could not create or resolve slot for %s"), PropertyToString(Property)));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Paste Serialized Layer")));
				Instance->Modify();
				EditorData->Modify();
				Slot->Modify();
				UDMMaterialLayerObject* PastedLayer = UDMMaterialLayerObject::DeserializeFromString(Slot, NeoLuaStr::ToFString(SerializedString));
				if (!PastedLayer)
				{
					Session.Log(TEXT("[FAIL] add(\"serialized_layer\") -> engine failed to deserialize layer data"));
					return sol::lua_nil;
				}

				PastedLayer->Modify();
				if (!PasteLayerViaExportedState(Slot, PastedLayer, Property))
				{
					PastedLayer->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
					Session.Log(TEXT("[FAIL] add(\"serialized_layer\") -> engine refused to paste layer"));
					return sol::lua_nil;
				}

				RequestBuildAndDirty(Instance, EditorData);
				Session.Log(FString::Printf(TEXT("[OK] add(\"serialized_layer\") -> %s[%d]"), PropertyToString(Property), PastedLayer->FindIndex() + 1));
				return sol::make_object(InnerLua, BuildLayerTable(InnerLua, PastedLayer));
			}

			if (FWhat != TEXT("layer"))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> expected 'layer', 'serialized_layer', or 'effect'"), *FWhat));
				return sol::lua_nil;
			}

			const std::string PropertyString = Options.get_or<std::string>("property", "BaseColor");
			EDMMaterialPropertyType Property = EDMMaterialPropertyType::BaseColor;
			if (!ParseMaterialProperty(NeoLuaStr::ToFString(PropertyString), Property))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] add(\"layer\") -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
				return sol::lua_nil;
			}

			const std::string ValueTypeString = Options.get_or<std::string>("value_type", "float3_rgb");
			EDMValueType ValueType = EDMValueType::VT_Float3_RGB;
			if (!ParseValueType(NeoLuaStr::ToFString(ValueTypeString), ValueType))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] add(\"layer\") -> unknown value_type '%s'"), *NeoLuaStr::ToFString(ValueTypeString)));
				return sol::lua_nil;
			}

			UDMMaterialSlot* Slot = ResolveSlot(EditorData, Property, false);
			const bool bCreatedSlot = Slot == nullptr;
			Slot = ResolveSlot(EditorData, Property, true);
			if (!Slot)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] add(\"layer\") -> could not create or resolve slot for %s"), PropertyToString(Property)));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Add Layer")));
			Instance->Modify();
			EditorData->Modify();
			Slot->Modify();
				const std::string SourceTypeString = Options.get_or<std::string>("source_type", "local_value");
				const FString SourceType = NeoLuaStr::ToFString(SourceTypeString).Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT("")).ToLower();

				UDMMaterialLayerObject* SeededLayer = (bCreatedSlot && Slot->GetLayers().Num() > 0) ? Slot->GetLayer(0) : nullptr;
				UDMMaterialLayerObject* Layer = nullptr;
				if (SeededLayer && SourceType == TEXT("localvalue") && ValueType == EDMValueType::VT_Float1)
				{
					Layer = SeededLayer;
				}
				else if (SeededLayer && (SourceType == TEXT("localvalue") || SourceType == TEXT("local")))
				{
					UDMMaterialStage* BaseStage = SeededLayer->GetStage(EDMMaterialLayerStage::Base);
					if (!BaseStage)
					{
						Session.Log(TEXT("[FAIL] add(\"layer\") -> seeded layer has no base stage"));
						return sol::lua_nil;
					}
					UDMMaterialStageInputValue::ChangeStageInput_NewLocalValue(
						BaseStage,
						UDMMaterialStageBlend::InputB,
						FDMMaterialStageConnectorChannel::WHOLE_CHANNEL,
						ValueType,
						FDMMaterialStageConnectorChannel::WHOLE_CHANNEL);
					Layer = SeededLayer;
				}
				else if (SeededLayer && (SourceType == TEXT("globalvalue") || SourceType == TEXT("global")))
				{
					UDMMaterialStage* BaseStage = SeededLayer->GetStage(EDMMaterialLayerStage::Base);
					if (!BaseStage)
					{
						Session.Log(TEXT("[FAIL] add(\"layer\") -> seeded layer has no base stage"));
						return sol::lua_nil;
					}
					UDMMaterialStageInputValue::ChangeStageInput_NewValue(
						BaseStage,
						UDMMaterialStageBlend::InputB,
						FDMMaterialStageConnectorChannel::WHOLE_CHANNEL,
						UDMValueDefinitionLibrary::GetValueDefinition(ValueType).GetValueClass(),
						FDMMaterialStageConnectorChannel::WHOLE_CHANNEL);
					Layer = SeededLayer;
				}
				else
				{
					if (SourceType == TEXT("localvalue") || SourceType == TEXT("local"))
					{
						Layer = UDMMaterialSlotFunctionLibrary::AddNewLayer_NewLocalValue(Slot, ValueType);
					}
					else if (SourceType == TEXT("globalvalue") || SourceType == TEXT("global"))
					{
						Layer = UDMMaterialSlotFunctionLibrary::AddNewLayer_NewGlobalValue(Slot, ValueType);
					}
					else if (SourceType == TEXT("uv") || SourceType == TEXT("textureuv"))
					{
						Layer = UDMMaterialSlotFunctionLibrary::AddNewLayer_UV(Slot);
					}
					else if (SourceType == TEXT("gradient") || SourceType == TEXT("lineargradient") || SourceType == TEXT("radialgradient"))
					{
						const std::string GradientClassString = Options.get_or<std::string>("gradient_class", SourceType == TEXT("radialgradient") ? "Radial" : "Linear");
						TSubclassOf<UDMMaterialStageGradient> GradientClass = ResolveGradientClass(NeoLuaStr::ToFString(GradientClassString));
						if (!GradientClass)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] add(\"layer\") -> unknown gradient_class '%s'"), *NeoLuaStr::ToFString(GradientClassString)));
							return sol::lua_nil;
						}
						Layer = UDMMaterialSlotFunctionLibrary::AddNewLayer_Gradient(Slot, GradientClass);
					}
					else if (SourceType == TEXT("renderer") || SourceType == TEXT("textrenderer") || SourceType == TEXT("text"))
					{
						Layer = UDMMaterialSlotFunctionLibrary::AddNewLayer_Renderer(Slot, UDMRenderTargetTextRenderer::StaticClass());
					}
					else if (SourceType == TEXT("umgrenderer") || SourceType == TEXT("umg") || SourceType == TEXT("widgetrenderer") || SourceType == TEXT("widget"))
					{
						Layer = UDMMaterialSlotFunctionLibrary::AddNewLayer_Renderer(Slot, UDMRenderTargetUMGWidgetRenderer::StaticClass());
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"layer\") -> unknown source_type '%s'"), *NeoLuaStr::ToFString(SourceTypeString)));
						return sol::lua_nil;
					}
				}
				if (!Layer)
				{
					Session.Log(TEXT("[FAIL] add(\"layer\") -> engine API returned no layer"));
					return sol::lua_nil;
				}
				Layer->Modify();
				Layer->SetMaterialProperty(Property);
				if (UDMMaterialStage* BaseStage = Layer->GetStage(EDMMaterialLayerStage::Base))
				{
					ApplyGradientOptions(BaseStage->GetSource(), Options);
					for (UDMMaterialStageInput* Input : BaseStage->GetInputs())
					{
						ApplyGradientOptions(Input, Options);
					}
				}

				const std::string LayerName = Options.get_or<std::string>("name", "");
			if (!LayerName.empty())
			{
				Layer->SetLayerName(FText::FromString(NeoLuaStr::ToFString(LayerName)));
			}

			RequestBuildAndDirty(Instance, EditorData);
			Session.Log(FString::Printf(TEXT("[OK] add(\"layer\") -> %s[%d]"), PropertyToString(Property), Layer->FindIndex() + 1));
			return sol::make_object(InnerLua, BuildLayerTable(InnerLua, Layer));
		};

		AssetObj["configure"] = [&Session](sol::table Self, const std::string& What, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] configure -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const FString FWhat = NeoLuaStr::ToFString(What).ToLower();
			if (FWhat == TEXT("actormaterial") || FWhat == TEXT("actor_material"))
			{
				AActor* Actor = ResolveActorFromOptions(Options);
				if (!Actor)
				{
					Session.Log(TEXT("[FAIL] configure(\"actor_material\") -> actor not found"));
					return sol::lua_nil;
				}

				const int32 RequestedIndex = Options.get_or("index", 1);
				if (RequestedIndex <= 0)
				{
					Session.Log(TEXT("[FAIL] configure(\"actor_material\") -> index is 1-based and must be greater than zero"));
					return sol::lua_nil;
				}

				TArray<FDMObjectMaterialProperty> ActorProperties = UDMMaterialInstanceFunctionLibrary::GetActorMaterialProperties(Actor);
				const int32 PropertyIndex = RequestedIndex - 1;
				if (!ActorProperties.IsValidIndex(PropertyIndex) || !ActorProperties[PropertyIndex].IsValid())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"actor_material\") -> material slot index %d out of range for %s"), RequestedIndex, *Actor->GetActorLabel()));
					return sol::lua_nil;
				}

				FDMObjectMaterialProperty& MaterialProperty = ActorProperties[PropertyIndex];
				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Assign Actor Material")));
				Actor->Modify();
				if (UObject* Outer = MaterialProperty.GetOuter())
				{
					Outer->Modify();
				}

				const bool bAssigned = UDMMaterialInstanceFunctionLibrary::SetMaterialInObject(MaterialProperty, Instance);
				if (!bAssigned)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"actor_material\") -> engine API failed for %s[%d]"), *Actor->GetActorLabel(), RequestedIndex));
					return sol::lua_nil;
				}

				const TArray<FName> ScalarParameterNames = ReadParameterNames(Options, "scalar_parameters");
				const TArray<FName> VectorParameterNames = ReadParameterNames(Options, "vector_parameters");
				const TArray<FName> TextureParameterNames = ReadParameterNames(Options, "texture_parameters");
				sol::table Result = BuildActorMaterialPropertyTable(InnerLua, MaterialProperty, ScalarParameterNames, VectorParameterNames, TextureParameterNames);
				Result["assigned"] = true;
				Result["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
				Result["dynamic_material_path"] = TCHAR_TO_UTF8(*Instance->GetPathName());
				Session.Log(FString::Printf(TEXT("[OK] configure(\"actor_material\") -> %s[%d] = %s"), *Actor->GetActorLabel(), RequestedIndex, *Instance->GetPathName()));
				return sol::make_object(InnerLua, Result);
			}

			if (FWhat == TEXT("exportgeneratedmaterial") || FWhat == TEXT("export_generated_material"))
			{
				const std::string SavePathString = Options.get_or<std::string>("path", "");
				const FString SavePath = NeoLuaStr::ToFString(SavePathString);
				if (SavePath.IsEmpty() || !SavePath.StartsWith(TEXT("/Game/")))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"export_generated_material\") -> path must be a /Game object path, got '%s'"), *SavePath));
					return sol::lua_nil;
				}

				UDynamicMaterialModelBase* ModelBase = Instance->GetMaterialModelBase();
				if (!ModelBase)
				{
					Session.Log(TEXT("[FAIL] configure(\"export_generated_material\") -> material model not found"));
					return sol::lua_nil;
				}

				RequestImmediateMaterialBuild(EditorData);
				UMaterial* ExportedMaterial = UDMMaterialModelFunctionLibrary::ExportGeneratedMaterial(ModelBase, SavePath);
				if (!ExportedMaterial)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"export_generated_material\") -> engine API failed for %s"), *SavePath));
					return sol::lua_nil;
				}

				ExportedMaterial->MarkPackageDirty();
				sol::table Result = BuildExportedMaterialTable(InnerLua, ExportedMaterial);
				Result["exported"] = true;
				Session.Log(FString::Printf(TEXT("[OK] configure(\"export_generated_material\") -> %s"), *ExportedMaterial->GetPathName()));
				return sol::make_object(InnerLua, Result);
			}

			if (FWhat == TEXT("material"))
			{
				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Configure Material")));
				Instance->Modify();
				EditorData->Modify();

				sol::object DomainObj = Options["domain"];
				if (DomainObj.valid() && DomainObj != sol::lua_nil && DomainObj.is<std::string>())
				{
					EMaterialDomain Domain = EMaterialDomain::MD_Surface;
					if (!ParseDomain(NeoLuaStr::ToFString(DomainObj.as<std::string>()), Domain))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"material\") -> unknown domain '%s'"), *NeoLuaStr::ToFString(DomainObj.as<std::string>())));
						return sol::lua_nil;
					}
					EditorData->SetDomain(Domain);
				}

				sol::object BlendModeObj = Options["blend_mode"];
				if (BlendModeObj.valid() && BlendModeObj != sol::lua_nil && BlendModeObj.is<std::string>())
				{
					EBlendMode BlendMode = EBlendMode::BLEND_Opaque;
					if (!ParseBlendMode(NeoLuaStr::ToFString(BlendModeObj.as<std::string>()), BlendMode))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"material\") -> unknown blend_mode '%s'"), *NeoLuaStr::ToFString(BlendModeObj.as<std::string>())));
						return sol::lua_nil;
					}
					EditorData->SetBlendMode(BlendMode);
				}

				sol::object ShadingModelObj = Options["shading_model"];
				if (ShadingModelObj.valid() && ShadingModelObj != sol::lua_nil && ShadingModelObj.is<std::string>())
				{
					EDMMaterialShadingModel ShadingModel = EDMMaterialShadingModel::DefaultLit;
					if (!ParseShadingModel(NeoLuaStr::ToFString(ShadingModelObj.as<std::string>()), ShadingModel))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"material\") -> unknown shading_model '%s'"), *NeoLuaStr::ToFString(ShadingModelObj.as<std::string>())));
						return sol::lua_nil;
					}
					EditorData->SetShadingModel(ShadingModel);
				}

				sol::object TwoSidedObj = Options["two_sided"];
				if (TwoSidedObj.valid() && TwoSidedObj != sol::lua_nil && TwoSidedObj.is<bool>())
				{
					EditorData->SetGeneralFlag(EDMMaterialFlagsGeneral::TwoSided, TwoSidedObj.as<bool>());
				}
				sol::object PixelAnimationObj = Options["has_pixel_animation"];
				if (PixelAnimationObj.valid() && PixelAnimationObj != sol::lua_nil && PixelAnimationObj.is<bool>())
				{
					EditorData->SetMotionFlag(EDMMaterialFlagsMotion::PixelAnimation, PixelAnimationObj.as<bool>());
				}
				sol::object TranslucentVelocityObj = Options["output_translucent_velocity"];
				if (TranslucentVelocityObj.valid() && TranslucentVelocityObj != sol::lua_nil && TranslucentVelocityObj.is<bool>())
				{
					EditorData->SetMotionFlag(EDMMaterialFlagsMotion::OutputTranslucentVelocity, TranslucentVelocityObj.as<bool>());
				}
				sol::object NaniteTessellationObj = Options["nanite_tessellation"];
				if (NaniteTessellationObj.valid() && NaniteTessellationObj != sol::lua_nil && NaniteTessellationObj.is<bool>())
				{
					EditorData->SetUsageFlag(EDMMaterialFlagsUsage::DMMFU_Nanite, NaniteTessellationObj.as<bool>());
				}
				sol::object ResponsiveAAObj = Options["responsive_aa"];
				if (ResponsiveAAObj.valid() && ResponsiveAAObj != sol::lua_nil && ResponsiveAAObj.is<bool>())
				{
					EditorData->SetMotionFlag(EDMMaterialFlagsMotion::ResponsiveAA, ResponsiveAAObj.as<bool>());
				}
				sol::object DisplacementCenterObj = Options["displacement_center"];
				sol::object DisplacementMagnitudeObj = Options["displacement_magnitude"];
				TOptional<float> DisplacementCenter;
				TOptional<float> DisplacementMagnitude;
				if (DisplacementCenterObj.valid() && DisplacementCenterObj != sol::lua_nil && DisplacementCenterObj.is<double>())
				{
					DisplacementCenter = static_cast<float>(DisplacementCenterObj.as<double>());
				}
				if (DisplacementMagnitudeObj.valid() && DisplacementMagnitudeObj != sol::lua_nil && DisplacementMagnitudeObj.is<double>())
				{
					DisplacementMagnitude = static_cast<float>(DisplacementMagnitudeObj.as<double>());
				}
				if (!SetDisplacementCompat(EditorData, DisplacementCenter, DisplacementMagnitude))
				{
					Session.Log(TEXT("[FAIL] configure(\"material\") -> displacement controls require UE 5.6 or newer"));
					return sol::lua_nil;
				}

				RequestBuildAndDirty(Instance, EditorData);
					Session.Log(TEXT("[OK] configure(\"material\")"));
					return sol::make_object(InnerLua, BuildMaterialInfoTable(InnerLua, Instance, EditorData));
				}

				if (FWhat == TEXT("textureset") || FWhat == TEXT("texture_set"))
				{
					const std::string TextureSetPathString = Options.get_or<std::string>("path", "");
					UDMTextureSet* TextureSet = TextureSetPathString.empty()
						? nullptr
						: NeoLuaAsset::ResolveWithRegistry<UDMTextureSet>(NeoLuaStr::ToFString(TextureSetPathString));
					if (!TextureSet)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"texture_set\") -> texture set not found: %s"), *NeoLuaStr::ToFString(TextureSetPathString)));
						return sol::lua_nil;
					}

					int32 LayerCountBefore = 0;
					for (UDMMaterialSlot* Slot : EditorData->GetSlots())
					{
						if (Slot)
						{
							LayerCountBefore += Slot->GetLayers().Num();
						}
					}

					const bool bReplaceSlots = Options.get_or("replace_slots", false);
					const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Apply Texture Set")));
					Instance->Modify();
					EditorData->Modify();
					const bool bApplied = AddTextureSetToModelCompat(EditorData, TextureSet, bReplaceSlots);
					if (!bApplied)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"texture_set\") -> engine API made no changes for %s"), *TextureSet->GetPathName()));
						return sol::lua_nil;
					}

					RequestBuildAndDirty(Instance, EditorData);
					sol::table Result = BuildMaterialInfoTable(InnerLua, Instance, EditorData);
					Result["applied"] = true;
					Result["texture_set_path"] = TCHAR_TO_UTF8(*TextureSet->GetPathName());
					Result["replace_slots"] = bReplaceSlots;
					Result["layer_count_before"] = LayerCountBefore;
					Session.Log(FString::Printf(TEXT("[OK] configure(\"texture_set\") -> %s"), *TextureSet->GetPathName()));
					return sol::make_object(InnerLua, Result);
				}

				if (FWhat == TEXT("slot"))
				{
				const std::string PropertyString = Options.get_or<std::string>("property", "");
				EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
				if (PropertyString.empty() || !ParseMaterialProperty(NeoLuaStr::ToFString(PropertyString), Property))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"slot\") -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
					return sol::lua_nil;
				}

				sol::object UnassignObj = Options["unassign"];
				if (UnassignObj.valid() && UnassignObj != sol::lua_nil && UnassignObj.is<bool>() && UnassignObj.as<bool>())
				{
					const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Unassign Slot Property")));
					Instance->Modify();
					EditorData->Modify();
					EditorData->UnassignMaterialProperty(Property);
					RequestBuildAndDirty(Instance, EditorData);

					sol::table Result = InnerLua.create_table();
					Result["unassigned"] = true;
					Result["property"] = TCHAR_TO_UTF8(PropertyToString(Property));
					Result["slot_count"] = EditorData->GetSlots().Num();
					Session.Log(FString::Printf(TEXT("[OK] configure(\"slot\") -> unassigned %s"), PropertyToString(Property)));
					return sol::make_object(InnerLua, Result);
				}

				const std::string TargetPropertyString = Options.get_or<std::string>("assign_to_property", "");
				EDMMaterialPropertyType TargetProperty = EDMMaterialPropertyType::None;
				if (TargetPropertyString.empty() || !ParseMaterialProperty(NeoLuaStr::ToFString(TargetPropertyString), TargetProperty))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"slot\") -> unknown assign_to_property '%s'"), *NeoLuaStr::ToFString(TargetPropertyString)));
					return sol::lua_nil;
				}

				UDMMaterialSlot* TargetSlot = ResolveSlot(EditorData, TargetProperty, false);
				if (!TargetSlot)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"slot\") -> no slot for assign_to_property %s"), PropertyToString(TargetProperty)));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Assign Slot Property")));
				Instance->Modify();
				EditorData->Modify();
				TargetSlot->Modify();
				EditorData->AssignMaterialPropertyToSlot(Property, TargetSlot);
				RequestBuildAndDirty(Instance, EditorData);
				Session.Log(FString::Printf(TEXT("[OK] configure(\"slot\") -> assigned %s to slot %d"), PropertyToString(Property), TargetSlot->GetIndex() + 1));
				return sol::make_object(InnerLua, BuildSlotTable(InnerLua, EditorData, TargetSlot));
			}

			if (FWhat == TEXT("renderer") || FWhat == TEXT("rendertarget") || FWhat == TEXT("render_target"))
			{
				EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
				int32 LayerIndex = INDEX_NONE;
				UDMMaterialLayerObject* Layer = ResolveLayerFromOptions(EditorData, Options, Property, LayerIndex);
				if (!Layer)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"renderer\") -> no %s layer at index %d"), PropertyToString(Property), LayerIndex + 1));
					return sol::lua_nil;
				}

				UDMMaterialValueRenderTarget* RenderTargetValue = FindRenderTargetValue(Layer);
				if (!RenderTargetValue)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"renderer\") -> %s[%d] has no render target value"), PropertyToString(Property), LayerIndex + 1));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Configure Render Target Renderer")));
				Instance->Modify();
				EditorData->Modify();
				Layer->Modify();
				RenderTargetValue->Modify();

				FIntPoint TextureSize = RenderTargetValue->GetTextureSize();
				if (ReadIntPoint(Options, "texture_size", TextureSize) || ReadIntPoint(Options, "size", TextureSize))
				{
					TextureSize.X = FMath::Max(TextureSize.X, 1);
					TextureSize.Y = FMath::Max(TextureSize.Y, 1);
					RenderTargetValue->SetTextureSize(TextureSize);
				}

				FLinearColor ClearColor = RenderTargetValue->GetClearColor();
				if (ReadLinearColor(Options, "clear_color", ClearColor))
				{
					RenderTargetValue->SetClearColor(ClearColor);
				}

				if (UDMRenderTargetRenderer* Renderer = RenderTargetValue->GetRenderer())
				{
					Renderer->Modify();
				}

				if (UDMRenderTargetTextRenderer* TextRenderer = Cast<UDMRenderTargetTextRenderer>(RenderTargetValue->GetRenderer()))
				{
					sol::object TextObj = Options["text"];
					if (TextObj.valid() && TextObj != sol::lua_nil && TextObj.is<std::string>())
					{
						TextRenderer->SetText(FText::FromString(NeoLuaStr::ToFString(TextObj.as<std::string>())));
					}

					FLinearColor TextColor = TextRenderer->GetTextColor();
					if (ReadLinearColor(Options, "text_color", TextColor))
					{
						TextRenderer->SetTextColor(TextColor);
					}

					FLinearColor BackgroundColor = TextRenderer->GetBackgroundColor();
					if (ReadLinearColor(Options, "background_color", BackgroundColor))
					{
						TextRenderer->SetBackgroundColor(BackgroundColor);
					}

					sol::object HasShadowObj = Options["has_shadow"];
					if (HasShadowObj.valid() && HasShadowObj != sol::lua_nil && HasShadowObj.is<bool>())
					{
						TextRenderer->SetHasShadow(HasShadowObj.as<bool>());
					}

					FLinearColor ShadowColor = TextRenderer->GetShadowColor();
					if (ReadLinearColor(Options, "shadow_color", ShadowColor))
					{
						TextRenderer->SetShadowColor(ShadowColor);
					}

					FVector2D ShadowOffset = TextRenderer->GetShadowOffset();
					if (ReadVector2D(Options, "shadow_offset", ShadowOffset))
					{
						TextRenderer->SetShadowOffset(ShadowOffset);
					}

					sol::object AutoWrapObj = Options["auto_wrap_text"];
					if (AutoWrapObj.valid() && AutoWrapObj != sol::lua_nil && AutoWrapObj.is<bool>())
					{
						TextRenderer->SetAutoWrapText(AutoWrapObj.as<bool>());
					}

					sol::object WrapTextAtObj = Options["wrap_text_at"];
					if (WrapTextAtObj.valid() && WrapTextAtObj != sol::lua_nil && WrapTextAtObj.is<double>())
					{
						TextRenderer->SetWrapTextAt(static_cast<float>(WrapTextAtObj.as<double>()));
					}

					sol::object LineHeightObj = Options["line_height"];
					if (LineHeightObj.valid() && LineHeightObj != sol::lua_nil && LineHeightObj.is<double>())
					{
						TextRenderer->SetLineHeight(static_cast<float>(LineHeightObj.as<double>()));
					}

					sol::object PaddingLeftObj = Options["padding_left"];
					if (PaddingLeftObj.valid() && PaddingLeftObj != sol::lua_nil && PaddingLeftObj.is<double>())
					{
						TextRenderer->SetPaddingLeft(static_cast<float>(PaddingLeftObj.as<double>()));
					}
					sol::object PaddingRightObj = Options["padding_right"];
					if (PaddingRightObj.valid() && PaddingRightObj != sol::lua_nil && PaddingRightObj.is<double>())
					{
						TextRenderer->SetPaddingRight(static_cast<float>(PaddingRightObj.as<double>()));
					}
					sol::object PaddingTopObj = Options["padding_top"];
					if (PaddingTopObj.valid() && PaddingTopObj != sol::lua_nil && PaddingTopObj.is<double>())
					{
						TextRenderer->SetPaddingTop(static_cast<float>(PaddingTopObj.as<double>()));
					}
					sol::object PaddingBottomObj = Options["padding_bottom"];
					if (PaddingBottomObj.valid() && PaddingBottomObj != sol::lua_nil && PaddingBottomObj.is<double>())
					{
						TextRenderer->SetPaddingBottom(static_cast<float>(PaddingBottomObj.as<double>()));
					}

					sol::object OverrideSizeObj = Options["override_render_target_size"];
					if (OverrideSizeObj.valid() && OverrideSizeObj != sol::lua_nil && OverrideSizeObj.is<bool>())
					{
						TextRenderer->SetOverrideRenderTargetSize(OverrideSizeObj.as<bool>());
					}
				}
				else if (UDMRenderTargetUMGWidgetRenderer* WidgetRenderer = Cast<UDMRenderTargetUMGWidgetRenderer>(RenderTargetValue->GetRenderer()))
				{
					const std::string WidgetClassString = Options.get_or<std::string>("widget_class", "");
					if (!WidgetClassString.empty())
					{
						UClass* WidgetClass = NeoLuaAsset::Resolve<UClass>(NeoLuaStr::ToFString(WidgetClassString));
						if (!WidgetClass || !WidgetClass->IsChildOf(UWidget::StaticClass()))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] configure(\"renderer\") -> widget_class is not a UWidget class: %s"), *NeoLuaStr::ToFString(WidgetClassString)));
							return sol::lua_nil;
						}
						WidgetRenderer->SetWidgetClass(WidgetClass);
					}
				}

				RequestBuildAndDirty(Instance, EditorData);
				sol::table Result = BuildRenderTargetValueTable(InnerLua, RenderTargetValue);
				Result["property"] = TCHAR_TO_UTF8(PropertyToString(Property));
				Result["layer_index"] = LayerIndex + 1;
				Session.Log(FString::Printf(TEXT("[OK] configure(\"renderer\") -> %s[%d]"), PropertyToString(Property), LayerIndex + 1));
				return sol::make_object(InnerLua, Result);
			}

			if (FWhat == TEXT("effect"))
			{
				EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
				int32 LayerIndex = INDEX_NONE;
				UDMMaterialLayerObject* Layer = ResolveLayerFromOptions(EditorData, Options, Property, LayerIndex);
				UDMMaterialEffectStack* EffectStack = Layer ? Layer->GetEffectStack() : nullptr;
				if (!EffectStack)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"effect\") -> no %s layer/effect stack at index %d"), PropertyToString(Property), LayerIndex + 1));
					return sol::lua_nil;
				}

				const int32 EffectIndex = FMath::Max(Options.get_or("effect_index", 1), 1) - 1;
				UDMMaterialEffect* Effect = EffectStack->GetEffect(EffectIndex);
				if (!Effect)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"effect\") -> no effect at index %d"), EffectIndex + 1));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Configure Effect")));
				Instance->Modify();
				EditorData->Modify();
				Layer->Modify();
				EffectStack->Modify();
				Effect->Modify();

				sol::object StackEnabledObj = Options["stack_enabled"];
				if (StackEnabledObj.valid() && StackEnabledObj != sol::lua_nil && StackEnabledObj.is<bool>())
				{
					EffectStack->SetEnabled(StackEnabledObj.as<bool>());
				}

				sol::object EnabledObj = Options["enabled"];
				if (EnabledObj.valid() && EnabledObj != sol::lua_nil && EnabledObj.is<bool>())
				{
					Effect->SetEnabled(EnabledObj.as<bool>());
				}

				sol::object NewIndexObj = Options["new_index"];
				if (NewIndexObj.valid() && NewIndexObj != sol::lua_nil && NewIndexObj.is<int32>())
				{
					const int32 NewIndex = FMath::Max(NewIndexObj.as<int32>(), 1) - 1;
					if (!EffectStack->MoveEffect(EffectIndex, NewIndex))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"effect\") -> engine refused to move effect %d to %d"), EffectIndex + 1, NewIndex + 1));
						return sol::lua_nil;
					}
				}

				RequestBuildAndDirty(Instance, EditorData);
				Session.Log(FString::Printf(TEXT("[OK] configure(\"effect\") -> %s[%d].effect[%d]"), PropertyToString(Property), LayerIndex + 1, EffectIndex + 1));
					return sol::make_object(InnerLua, BuildEffectTable(InnerLua, Effect));
				}

				if (FWhat == TEXT("stagesource") || FWhat == TEXT("stage_source"))
				{
					EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
					int32 LayerIndex = INDEX_NONE;
					int32 StageIndex = INDEX_NONE;
					UDMMaterialStage* Stage = ResolveStageFromOptions(EditorData, Options, Property, LayerIndex, StageIndex);
					if (!Stage)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"stage_source\") -> no %s layer/stage at layer %d stage %d"), PropertyToString(Property), LayerIndex + 1, StageIndex + 1));
						return sol::lua_nil;
					}

					const std::string SourceTypeString = Options.get_or<std::string>("source_type", "local_value");
					const FString SourceType = NeoLuaStr::ToFString(SourceTypeString).Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT("")).ToLower();
					const std::string ValueTypeString = Options.get_or<std::string>("value_type", "float3_rgb");
					EDMValueType ValueType = EDMValueType::VT_Float3_RGB;
					if (!ParseValueType(NeoLuaStr::ToFString(ValueTypeString), ValueType))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"stage_source\") -> unknown value_type '%s'"), *NeoLuaStr::ToFString(ValueTypeString)));
						return sol::lua_nil;
					}

					const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Configure Stage Source")));
					Instance->Modify();
					EditorData->Modify();
					Stage->Modify();
					TSubclassOf<UDMMaterialStageGradient> GradientClass = nullptr;
					if (SourceType.Contains(TEXT("gradient")))
					{
						const std::string GradientClassString = Options.get_or<std::string>("gradient_class", SourceType == TEXT("radialgradient") ? "Radial" : "Linear");
						GradientClass = ResolveGradientClass(NeoLuaStr::ToFString(GradientClassString));
						if (!GradientClass)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] configure(\"stage_source\") -> unknown gradient_class '%s'"), *NeoLuaStr::ToFString(GradientClassString)));
							return sol::lua_nil;
						}
					}
					UDMMaterialStageSource* NewSource = ChangeStageSourceByType(Stage, SourceType, ValueType, GradientClass);
					if (!NewSource)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"stage_source\") -> engine refused source_type '%s'"), *NeoLuaStr::ToFString(SourceTypeString)));
						return sol::lua_nil;
					}
					ApplyGradientOptions(NewSource, Options);

					RequestBuildAndDirty(Instance, EditorData);
					Session.Log(FString::Printf(TEXT("[OK] configure(\"stage_source\") -> %s[%d].stage[%d]"), PropertyToString(Property), LayerIndex + 1, StageIndex + 1));
					return sol::make_object(InnerLua, BuildStageTable(InnerLua, Stage, TEXT("configured"), StageIndex + 1));
				}

				if (FWhat == TEXT("stageinput") || FWhat == TEXT("stage_input"))
				{
					EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
					int32 LayerIndex = INDEX_NONE;
					int32 StageIndex = INDEX_NONE;
					UDMMaterialStage* Stage = ResolveStageFromOptions(EditorData, Options, Property, LayerIndex, StageIndex);
					if (!Stage)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"stage_input\") -> no %s layer/stage at layer %d stage %d"), PropertyToString(Property), LayerIndex + 1, StageIndex + 1));
						return sol::lua_nil;
					}

					const int32 InputIndex = FMath::Max(Options.get_or("input_index", 1), 1) - 1;
					const int32 InputChannel = Options.get_or("input_channel", FDMMaterialStageConnectorChannel::WHOLE_CHANNEL);
					const int32 OutputChannel = Options.get_or("output_channel", FDMMaterialStageConnectorChannel::WHOLE_CHANNEL);
					const std::string SourceTypeString = Options.get_or<std::string>("source_type", "local_value");
					const FString SourceType = NeoLuaStr::ToFString(SourceTypeString).Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT("")).ToLower();
					const std::string ValueTypeString = Options.get_or<std::string>("value_type", "float3_rgb");
					EDMValueType ValueType = EDMValueType::VT_Float3_RGB;
					if (!ParseValueType(NeoLuaStr::ToFString(ValueTypeString), ValueType))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"stage_input\") -> unknown value_type '%s'"), *NeoLuaStr::ToFString(ValueTypeString)));
						return sol::lua_nil;
					}

					const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Configure Stage Input")));
					Instance->Modify();
					EditorData->Modify();
					Stage->Modify();
					TSubclassOf<UDMMaterialStageGradient> GradientClass = nullptr;
					if (SourceType.Contains(TEXT("gradient")))
					{
						const std::string GradientClassString = Options.get_or<std::string>("gradient_class", SourceType == TEXT("radialgradient") ? "Radial" : "Linear");
						GradientClass = ResolveGradientClass(NeoLuaStr::ToFString(GradientClassString));
						if (!GradientClass)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] configure(\"stage_input\") -> unknown gradient_class '%s'"), *NeoLuaStr::ToFString(GradientClassString)));
							return sol::lua_nil;
						}
					}
					UDMMaterialStageInput* NewInput = ChangeStageInputByType(Stage, InputIndex, InputChannel, OutputChannel, SourceType, ValueType, GradientClass);
					if (!NewInput)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"stage_input\") -> engine refused source_type '%s' at input %d"), *NeoLuaStr::ToFString(SourceTypeString), InputIndex + 1));
						return sol::lua_nil;
					}
					ApplyGradientOptions(NewInput, Options);

					RequestBuildAndDirty(Instance, EditorData);
					Session.Log(FString::Printf(TEXT("[OK] configure(\"stage_input\") -> %s[%d].stage[%d].input[%d]"), PropertyToString(Property), LayerIndex + 1, StageIndex + 1, InputIndex + 1));
					return sol::make_object(InnerLua, BuildStageTable(InnerLua, Stage, TEXT("configured"), StageIndex + 1));
				}

				if (FWhat != TEXT("layer"))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> expected 'material', 'slot', 'layer', 'effect', 'stage_source', or 'stage_input'"), *FWhat));
					return sol::lua_nil;
				}

			const std::string PropertyString = Options.get_or<std::string>("property", "BaseColor");
			EDMMaterialPropertyType Property = EDMMaterialPropertyType::BaseColor;
			if (!ParseMaterialProperty(NeoLuaStr::ToFString(PropertyString), Property))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"layer\") -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
				return sol::lua_nil;
			}

			const int32 Index = FMath::Max(Options.get_or("index", 1), 1) - 1;
			UDMMaterialSlot* Slot = ResolveSlot(EditorData, Property, false);
			UDMMaterialLayerObject* Layer = Slot ? Slot->GetLayer(Index) : nullptr;
			if (!Layer)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"layer\") -> no %s layer at index %d"), PropertyToString(Property), Index + 1));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Configure Layer")));
			Instance->Modify();
			EditorData->Modify();
			Layer->Modify();

			sol::object NameObj = Options["name"];
			if (NameObj.valid() && NameObj != sol::lua_nil && NameObj.is<std::string>())
			{
				Layer->SetLayerName(FText::FromString(NeoLuaStr::ToFString(NameObj.as<std::string>())));
			}
			sol::object EnabledObj = Options["enabled"];
			if (EnabledObj.valid() && EnabledObj != sol::lua_nil && EnabledObj.is<bool>())
			{
				Layer->SetEnabled(EnabledObj.as<bool>());
			}
			sol::object UVObj = Options["texture_uv_linked"];
			if (UVObj.valid() && UVObj != sol::lua_nil && UVObj.is<bool>())
			{
				Layer->SetTextureUVLinkEnabled(UVObj.as<bool>());
			}
			sol::object NewIndexObj = Options["new_index"];
			if (NewIndexObj.valid() && NewIndexObj != sol::lua_nil && NewIndexObj.is<int32>())
			{
				const int32 NewIndex = FMath::Max(NewIndexObj.as<int32>(), 1) - 1;
				if (!Slot->MoveLayer(Layer, NewIndex))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"layer\") -> engine refused to move %s[%d] to %d"), PropertyToString(Property), Index + 1, NewIndex + 1));
					return sol::lua_nil;
				}
			}

			RequestBuildAndDirty(Instance, EditorData);
			Session.Log(FString::Printf(TEXT("[OK] configure(\"layer\") -> %s[%d]"), PropertyToString(Property), Index + 1));
			return sol::make_object(InnerLua, BuildLayerTable(InnerLua, Layer));
		};

		AssetObj["remove"] = [&Session](sol::table Self, const std::string& What, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] remove -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const FString FWhat = NeoLuaStr::ToFString(What).ToLower();
			if (FWhat == TEXT("slot"))
			{
				const std::string PropertyString = Options.get_or<std::string>("property", "");
				EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
				if (PropertyString.empty() || !ParseMaterialProperty(NeoLuaStr::ToFString(PropertyString), Property))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"slot\") -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
					return sol::lua_nil;
				}

				UDMMaterialSlot* Slot = EditorData->GetSlotForMaterialProperty(Property);
				if (!Slot)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"slot\") -> no slot for %s"), PropertyToString(Property)));
					return sol::lua_nil;
				}

				const int32 SlotIndex = Slot->GetIndex() + 1;
				const int32 LayerCount = Slot->GetLayers().Num();
				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Remove Slot")));
				Instance->Modify();
				EditorData->Modify();
				Slot->Modify();
				UDMMaterialSlot* RemovedSlot = EditorData->RemoveSlotForMaterialProperty(Property);
				if (!RemovedSlot)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"slot\") -> engine refused to remove %s"), PropertyToString(Property)));
					return sol::lua_nil;
				}

				RequestBuildAndDirty(Instance, EditorData);
				sol::table Result = InnerLua.create_table();
				Result["removed"] = true;
				Result["property"] = TCHAR_TO_UTF8(PropertyToString(Property));
				Result["index"] = SlotIndex;
				Result["removed_layer_count"] = LayerCount;
				Result["slot_count"] = EditorData->GetSlots().Num();
				Session.Log(FString::Printf(TEXT("[OK] remove(\"slot\") -> %s"), PropertyToString(Property)));
				return sol::make_object(InnerLua, Result);
			}

			if (FWhat == TEXT("effect"))
			{
				EDMMaterialPropertyType Property = EDMMaterialPropertyType::None;
				int32 LayerIndex = INDEX_NONE;
				UDMMaterialLayerObject* Layer = ResolveLayerFromOptions(EditorData, Options, Property, LayerIndex);
				UDMMaterialEffectStack* EffectStack = Layer ? Layer->GetEffectStack() : nullptr;
				if (!EffectStack)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"effect\") -> no %s layer/effect stack at index %d"), PropertyToString(Property), LayerIndex + 1));
					return sol::lua_nil;
				}

				const int32 EffectIndex = FMath::Max(Options.get_or("effect_index", 1), 1) - 1;
				UDMMaterialEffect* ExistingEffect = EffectStack->GetEffect(EffectIndex);
				if (!ExistingEffect)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"effect\") -> no effect at index %d"), EffectIndex + 1));
					return sol::lua_nil;
				}

				sol::table RemovedEffect = BuildEffectTable(InnerLua, ExistingEffect);
				const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Remove Effect")));
				Instance->Modify();
				EditorData->Modify();
				Layer->Modify();
				EffectStack->Modify();
				UDMMaterialEffect* Removed = EffectStack->RemoveEffect(EffectIndex);
				if (!Removed)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"effect\") -> engine refused to remove effect %d"), EffectIndex + 1));
					return sol::lua_nil;
				}

				RequestBuildAndDirty(Instance, EditorData);
				sol::table Result = InnerLua.create_table();
				Result["removed"] = true;
				Result["property"] = TCHAR_TO_UTF8(PropertyToString(Property));
				Result["layer_index"] = LayerIndex + 1;
				Result["effect_index"] = EffectIndex + 1;
				Result["effect_count"] = EffectStack->GetEffects().Num();
				Result["effect"] = RemovedEffect;
				Session.Log(FString::Printf(TEXT("[OK] remove(\"effect\") -> %s[%d].effect[%d]"), PropertyToString(Property), LayerIndex + 1, EffectIndex + 1));
				return sol::make_object(InnerLua, Result);
			}

			if (FWhat != TEXT("layer"))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> expected 'slot', 'layer', or 'effect'"), *FWhat));
				return sol::lua_nil;
			}

			const std::string PropertyString = Options.get_or<std::string>("property", "BaseColor");
			EDMMaterialPropertyType Property = EDMMaterialPropertyType::BaseColor;
			if (!ParseMaterialProperty(NeoLuaStr::ToFString(PropertyString), Property))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"layer\") -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
				return sol::lua_nil;
			}

			const int32 Index = FMath::Max(Options.get_or("index", 1), 1) - 1;
			UDMMaterialSlot* Slot = ResolveSlot(EditorData, Property, false);
			UDMMaterialLayerObject* Layer = Slot ? Slot->GetLayer(Index) : nullptr;
			if (!Slot || !Layer)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"layer\") -> no %s layer at index %d"), PropertyToString(Property), Index + 1));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Remove Layer")));
			Instance->Modify();
			EditorData->Modify();
			Slot->Modify();
			const bool bRemoved = Slot->RemoveLayer(Layer);
			if (!bRemoved)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"layer\") -> engine refused to remove %s[%d]"), PropertyToString(Property), Index + 1));
				return sol::lua_nil;
			}

			RequestBuildAndDirty(Instance, EditorData);
			sol::table Result = InnerLua.create_table();
			Result["removed"] = true;
			Result["property"] = TCHAR_TO_UTF8(PropertyToString(Property));
			Result["index"] = Index + 1;
			Result["layer_count"] = Slot->GetLayers().Num();
			Session.Log(FString::Printf(TEXT("[OK] remove(\"layer\") -> %s[%d]"), PropertyToString(Property), Index + 1));
			return sol::make_object(InnerLua, Result);
		};
	});
});

#endif
