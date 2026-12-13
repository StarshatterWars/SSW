#ifndef WITH_NSAI_INTERCHANGE_INTEGRATION
#define WITH_NSAI_INTERCHANGE_INTEGRATION 0
#endif
#if WITH_NSAI_INTERCHANGE_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "InterchangeExtensionBinding.h"
#include "InterchangeMeshOptions.h"

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaPathSandbox.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"

#include "FileHelpers.h"
#include "InterchangeManager.h"
#include "InterchangeSourceData.h"
#include "InterchangeAssetImportData.h"
#include "InterchangeTranslatorBase.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "AssetImportTask.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "EditorReimportHandler.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Exporters/Exporter.h"
#include "AssetExportTask.h"
#include "Animation/Skeleton.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxFactory.h"
#include "Factories/Factory.h"
#include "Factories/FbxStaticMeshImportData.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "Factories/FbxAnimSequenceImportData.h"
#include "InterchangeGenericAssetsPipeline.h"
#include "InterchangeGenericAssetsPipelineSharedSettings.h"
#include "InterchangeGenericAnimationPipeline.h"
#include "InterchangeGenericMaterialPipeline.h"
#include "InterchangeGenericMeshPipeline.h"
#include "InterchangeGenericTexturePipeline.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// ============================================================================
// HELPERS
// ============================================================================

/**
 * Construct a UAssetImportTask from common parameters.
 * Caller is responsible for executing the task via IAssetTools.
 */
static UAssetImportTask* CreateImportTask(
	const FString& SourcePath,
	const FString& DestPath,
	const FString& DestName,
	bool bReplace,
	bool bAutomated,
	bool bSave)
{
	UAssetImportTask* Task = NewObject<UAssetImportTask>();
	Task->Filename = FPaths::ConvertRelativePathToFull(SourcePath);
	Task->DestinationPath = DestPath;
	if (!DestName.IsEmpty())
	{
		Task->DestinationName = DestName;
	}
	Task->bReplaceExisting = bReplace;
	Task->bReplaceExistingSettings = bReplace;
	Task->bAutomated = bAutomated;
	Task->bSave = bSave;
	Task->bAsync = false;
	return Task;
}

/**
 * Execute a single import task and return results as an array of asset paths.
 */
static bool ExecuteImportTask(UAssetImportTask* Task, TArray<FString>& OutPaths)
{
	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();

	TArray<UAssetImportTask*> Tasks;
	Tasks.Add(Task);
	AssetTools.ImportAssetTasks(Tasks);

	const TArray<UObject*>& Objects = Task->GetObjects();
	for (UObject* Obj : Objects)
	{
		if (Obj)
		{
			OutPaths.Add(Obj->GetPathName());
		}
	}
	return Objects.Num() > 0;
}

/**
 * Build a Lua result table for import operations.
 */
static sol::table MakeImportResult(sol::state_view& Lua, bool bSuccess, const TArray<FString>& Paths)
{
	sol::table Result = Lua.create_table();
	Result["success"] = bSuccess;

	sol::table Assets = Lua.create_table();
	for (int32 i = 0; i < Paths.Num(); i++)
	{
		Assets[i + 1] = TCHAR_TO_UTF8(*Paths[i]);
	}
	Result["imported_assets"] = Assets;
	return Result;
}

// ============================================================================
// TEXTURE PROPERTY HELPERS
// ============================================================================

static TextureCompressionSettings ParseCompressionSetting(const FString& Str)
{
	if (Str.Equals(TEXT("Normalmap"), ESearchCase::IgnoreCase) || Str.Equals(TEXT("TC_Normalmap"), ESearchCase::IgnoreCase)) return TC_Normalmap;
	if (Str.Equals(TEXT("Masks"), ESearchCase::IgnoreCase)) return TC_Masks;
	if (Str.Equals(TEXT("Grayscale"), ESearchCase::IgnoreCase)) return TC_Grayscale;
	if (Str.Equals(TEXT("Displacementmap"), ESearchCase::IgnoreCase)) return TC_Displacementmap;
	if (Str.Equals(TEXT("VectorDisplacementmap"), ESearchCase::IgnoreCase)) return TC_VectorDisplacementmap;
	if (Str.Equals(TEXT("HDR"), ESearchCase::IgnoreCase)) return TC_HDR;
	if (Str.Equals(TEXT("HDR_Compressed"), ESearchCase::IgnoreCase) || Str.Equals(TEXT("HDRCompressed"), ESearchCase::IgnoreCase) || Str.Equals(TEXT("BC6H"), ESearchCase::IgnoreCase)) return TC_HDR_Compressed;
	if (Str.Equals(TEXT("Alpha"), ESearchCase::IgnoreCase) || Str.Equals(TEXT("BC4"), ESearchCase::IgnoreCase)) return TC_Alpha;
	if (Str.Equals(TEXT("BC7"), ESearchCase::IgnoreCase)) return TC_BC7;
	if (Str.Equals(TEXT("HalfFloat"), ESearchCase::IgnoreCase) || Str.Equals(TEXT("R16F"), ESearchCase::IgnoreCase)) return TC_HalfFloat;
	if (Str.Equals(TEXT("SingleFloat"), ESearchCase::IgnoreCase) || Str.Equals(TEXT("R32F"), ESearchCase::IgnoreCase)) return TC_SingleFloat;
	if (Str.Equals(TEXT("DistanceFieldFont"), ESearchCase::IgnoreCase)) return TC_DistanceFieldFont;
	if (Str.Equals(TEXT("Uncompressed"), ESearchCase::IgnoreCase) || Str.Equals(TEXT("RGBA8"), ESearchCase::IgnoreCase)) return TC_EditorIcon;
	if (Str.Equals(TEXT("HDR_F32"), ESearchCase::IgnoreCase) || Str.Equals(TEXT("RGBA32F"), ESearchCase::IgnoreCase)) return TC_HDR_F32;
	return TC_Default;
}

static TextureGroup ParseLODGroup(const FString& Str)
{
	if (Str.Equals(TEXT("World"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_World;
	if (Str.Equals(TEXT("WorldNormalMap"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_WorldNormalMap;
	if (Str.Equals(TEXT("WorldSpecular"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_WorldSpecular;
	if (Str.Equals(TEXT("Character"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Character;
	if (Str.Equals(TEXT("CharacterNormalMap"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_CharacterNormalMap;
	if (Str.Equals(TEXT("CharacterSpecular"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_CharacterSpecular;
	if (Str.Equals(TEXT("Weapon"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Weapon;
	if (Str.Equals(TEXT("WeaponNormalMap"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_WeaponNormalMap;
	if (Str.Equals(TEXT("WeaponSpecular"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_WeaponSpecular;
	if (Str.Equals(TEXT("Vehicle"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Vehicle;
	if (Str.Equals(TEXT("VehicleNormalMap"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_VehicleNormalMap;
	if (Str.Equals(TEXT("VehicleSpecular"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_VehicleSpecular;
	if (Str.Equals(TEXT("Cinematic"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Cinematic;
	if (Str.Equals(TEXT("Effects"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Effects;
	if (Str.Equals(TEXT("EffectsNotFiltered"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_EffectsNotFiltered;
	if (Str.Equals(TEXT("Skybox"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Skybox;
	if (Str.Equals(TEXT("UI"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_UI;
	if (Str.Equals(TEXT("Lightmap"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Lightmap;
	if (Str.Equals(TEXT("RenderTarget"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_RenderTarget;
	if (Str.Equals(TEXT("Shadowmap"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Shadowmap;
	if (Str.Equals(TEXT("ColorLookupTable"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_ColorLookupTable;
	if (Str.Equals(TEXT("Bokeh"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Bokeh;
	if (Str.Equals(TEXT("Pixels2D"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_Pixels2D;
	if (Str.Equals(TEXT("HierarchicalLOD"), ESearchCase::IgnoreCase)) return TEXTUREGROUP_HierarchicalLOD;
	return TEXTUREGROUP_World;
}

static TextureMipGenSettings ParseMipGenSettings(const FString& Str)
{
	if (Str.Equals(TEXT("FromTextureGroup"), ESearchCase::IgnoreCase)) return TMGS_FromTextureGroup;
	if (Str.Equals(TEXT("SimpleAverage"), ESearchCase::IgnoreCase)) return TMGS_SimpleAverage;
	if (Str.Equals(TEXT("NoMipmaps"), ESearchCase::IgnoreCase)) return TMGS_NoMipmaps;
	if (Str.Equals(TEXT("LeaveExistingMips"), ESearchCase::IgnoreCase)) return TMGS_LeaveExistingMips;
	if (Str.Equals(TEXT("Unfiltered"), ESearchCase::IgnoreCase)) return TMGS_Unfiltered;
	if (Str.Equals(TEXT("Angular"), ESearchCase::IgnoreCase)) return TMGS_Angular;
	// Sharpen 0-10
	for (int32 i = 0; i <= 10; i++)
	{
		if (Str.Equals(FString::Printf(TEXT("Sharpen%d"), i), ESearchCase::IgnoreCase))
			return static_cast<TextureMipGenSettings>(TMGS_Sharpen0 + i);
	}
	// Blur 1-5
	for (int32 i = 1; i <= 5; i++)
	{
		if (Str.Equals(FString::Printf(TEXT("Blur%d"), i), ESearchCase::IgnoreCase))
			return static_cast<TextureMipGenSettings>(TMGS_Blur1 + (i - 1));
	}
	return TMGS_FromTextureGroup;
}

/**
 * Apply texture properties from opts table to all imported texture objects.
 * Friendly aliases: srgb, compression, lod_group, max_texture_size, mip_gen_settings
 * Reflection passthrough: `properties={ ... }` applies arbitrary UTexture UPROPERTYs
 * via NeoLuaProperty::ApplyTable — exposes every editable UPROPERTY by authored name.
 */
static void ApplyTextureOptions(const TArray<UObject*>& Objects, const sol::table& Opts, FLuaSessionData& Session)
{
	sol::optional<sol::table> PropsTable = Opts.get<sol::optional<sol::table>>("properties");

	for (UObject* Obj : Objects)
	{
		UTexture* Tex = Cast<UTexture>(Obj);
		if (!Tex) continue;
		Tex->Modify();

		// sRGB
		sol::optional<bool> SRGBOpt = Opts.get<sol::optional<bool>>("srgb");
		if (SRGBOpt.has_value())
		{
			Tex->SRGB = SRGBOpt.value() ? 1 : 0;
		}

		// Compression settings
		sol::optional<std::string> CompOpt = Opts.get<sol::optional<std::string>>("compression");
		if (!CompOpt.has_value()) CompOpt = Opts.get<sol::optional<std::string>>("compression_settings");
		if (CompOpt.has_value())
		{
			FString CompStr = NeoLuaStr::ToFStringOpt(CompOpt);
			Tex->CompressionSettings = ParseCompressionSetting(CompStr);
		}

		// LOD Group
		sol::optional<std::string> LODOpt = Opts.get<sol::optional<std::string>>("lod_group");
		if (LODOpt.has_value())
		{
			FString LODStr = NeoLuaStr::ToFStringOpt(LODOpt);
			Tex->LODGroup = ParseLODGroup(LODStr);
		}

		// Max texture size
		sol::optional<int> MaxSizeOpt = Opts.get<sol::optional<int>>("max_texture_size");
		if (MaxSizeOpt.has_value())
		{
			Tex->MaxTextureSize = FMath::Max(0, MaxSizeOpt.value());
		}

		// Mip gen settings
		sol::optional<std::string> MipOpt = Opts.get<sol::optional<std::string>>("mip_gen_settings");
		if (MipOpt.has_value())
		{
			FString MipStr = NeoLuaStr::ToFStringOpt(MipOpt);
			Tex->MipGenSettings = ParseMipGenSettings(MipStr);
		}

		// Reflection passthrough for any other UTexture UPROPERTY by authored name.
		if (PropsTable.has_value())
		{
			FString ApplyErr;
			TArray<FString> Warnings;
			NeoLuaProperty::ApplyTable(Tex, PropsTable.value(), ApplyErr, &Warnings);
			for (const FString& Warn : Warnings)
			{
				Session.Log(FString::Printf(TEXT("[WARN] import_texture properties -> %s"), *Warn));
			}
			if (!ApplyErr.IsEmpty())
			{
				Session.Log(FString::Printf(TEXT("[WARN] import_texture properties -> %s"), *ApplyErr));
			}
		}

		Tex->PostEditChange();
		Tex->UpdateResource();
		Tex->MarkPackageDirty();
	}
}

// ============================================================================
// FBX IMPORT HELPERS
// ============================================================================

/**
 * Configure a UAssetImportTask with FBX-specific options from the opts table.
 * Creates a UFbxImportUI and attaches it to the task.
 *
 * Friendly aliases: import_animations, import_mesh, import_materials, import_textures,
 *                   skeleton (path), auto_generate_collision, import_as_skeletal, type,
 *                   combine_meshes, build_nanite, rotation, translation, scale,
 *                   convert_scene, convert_scene_unit, force_front_x_axis,
 *                   transform_vertex_to_absolute, bake_pivot_in_vertex.
 *
 * Reflection passthrough: `properties={ ... }` applies arbitrary UFbxImportUI UPROPERTYs
 * (and the same table is forwarded to StaticMeshImportData / SkeletalMeshImportData /
 * AnimSequenceImportData sub-objects) via NeoLuaProperty::ApplyTable — exposes every
 * editable property by authored name. Unknown keys on a given sub-object are logged
 * as warnings and skipped, not fatal.
 */
static void ConfigureFbxOptions(UAssetImportTask* Task, const sol::table& Opts, FLuaSessionData& Session)
{
	// Only create FBX UI if any FBX-specific option is provided
	bool bHasFbxOpts = false;
	static const char* FbxKeys[] = {
		"import_animations", "import_mesh", "import_materials", "import_textures",
		"skeleton", "auto_generate_collision", "import_as_skeletal", "type",
		"combine_meshes", "build_nanite", "rotation", "translation", "scale",
		"convert_scene", "convert_scene_unit", "force_front_x_axis",
		"transform_vertex_to_absolute", "bake_pivot_in_vertex", "properties", nullptr
	};
	for (int32 i = 0; FbxKeys[i]; i++)
	{
		if (Opts.get<sol::optional<sol::object>>(FbxKeys[i]).has_value())
		{
			bHasFbxOpts = true;
			break;
		}
	}
	if (!bHasFbxOpts) return;

	UFbxImportUI* FbxUI = NewObject<UFbxImportUI>();
	// Note: ResetToDefault() is not exported (MinimalAPI class) — but NewObject already
	// initializes all properties to CDO defaults, so the call is unnecessary.

	// Import animations
	sol::optional<bool> ImportAnimOpt = Opts.get<sol::optional<bool>>("import_animations");
	if (ImportAnimOpt.has_value()) FbxUI->bImportAnimations = ImportAnimOpt.value() ? 1 : 0;

	// Import mesh
	sol::optional<bool> ImportMeshOpt = Opts.get<sol::optional<bool>>("import_mesh");
	if (ImportMeshOpt.has_value()) FbxUI->bImportMesh = ImportMeshOpt.value();

	// Import materials
	sol::optional<bool> ImportMatOpt = Opts.get<sol::optional<bool>>("import_materials");
	if (ImportMatOpt.has_value()) FbxUI->bImportMaterials = ImportMatOpt.value() ? 1 : 0;

	// Import textures
	sol::optional<bool> ImportTexOpt = Opts.get<sol::optional<bool>>("import_textures");
	if (ImportTexOpt.has_value()) FbxUI->bImportTextures = ImportTexOpt.value() ? 1 : 0;

	// Whether the caller pinned the mesh type. UFbxFactory::FactoryCreateFile only copies
	// its detected MeshTypeToImport into an override UI when
	// bAutomatedImportShouldDetectType is true (FbxFactory.cpp:345-353, CDO default true
	// at :1242), so detection must stay on unless a type was given here; otherwise a
	// skeletal FBX with e.g. import_materials=false lands as a StaticMesh.
	bool bMeshTypePinned = false;

	// type="skeletal"|"static" shorthand (alternative to import_as_skeletal bool)
	sol::optional<std::string> TypeOpt = Opts.get<sol::optional<std::string>>("type");
	if (TypeOpt.has_value())
	{
		FString TypeStr = NeoLuaStr::ToFStringOpt(TypeOpt);
		if (TypeStr.Equals(TEXT("skeletal"), ESearchCase::IgnoreCase))
		{
			FbxUI->bImportAsSkeletal = true;
			FbxUI->SetMeshTypeToImport();
			bMeshTypePinned = true;
		}
		else if (TypeStr.Equals(TEXT("static"), ESearchCase::IgnoreCase))
		{
			FbxUI->bImportAsSkeletal = false;
			FbxUI->SetMeshTypeToImport();
			bMeshTypePinned = true;
		}
		// "auto" = default behavior, don't override
	}

	// Import as skeletal mesh (explicit bool, overrides type= if both set)
	sol::optional<bool> AsSkeletalOpt = Opts.get<sol::optional<bool>>("import_as_skeletal");
	if (AsSkeletalOpt.has_value())
	{
		FbxUI->bImportAsSkeletal = AsSkeletalOpt.value();
		FbxUI->SetMeshTypeToImport();
		bMeshTypePinned = true;
	}

	// Skeleton path (for skeletal mesh or animation import)
	sol::optional<std::string> SkeletonOpt = Opts.get<sol::optional<std::string>>("skeleton");
	if (SkeletonOpt.has_value())
	{
		FString SkelPath = NeoLuaStr::ToFStringOpt(SkeletonOpt);
		if (!SkelPath.Contains(TEXT(".")))
		{
			FString AssetName = FPaths::GetBaseFilename(SkelPath);
			SkelPath = SkelPath + TEXT(".") + AssetName;
		}
		USkeleton* Skeleton = NeoLuaAsset::Resolve<USkeleton>(SkelPath);
		if (Skeleton)
		{
			FbxUI->Skeleton = Skeleton;
			// If skeleton is provided and not explicitly set as skeletal, assume skeletal mesh import
			if (!AsSkeletalOpt.has_value())
			{
				FbxUI->bImportAsSkeletal = true;
				FbxUI->SetMeshTypeToImport();
				bMeshTypePinned = true;
			}
		}
	}

	// Auto-generate collision (static mesh)
	sol::optional<bool> AutoCollisionOpt = Opts.get<sol::optional<bool>>("auto_generate_collision");
	if (AutoCollisionOpt.has_value() && FbxUI->StaticMeshImportData)
	{
		FbxUI->StaticMeshImportData->bAutoGenerateCollision = AutoCollisionOpt.value() ? 1 : 0;
	}

	// Combine meshes (static mesh)
	sol::optional<bool> CombineMeshesOpt = Opts.get<sol::optional<bool>>("combine_meshes");
	if (CombineMeshesOpt.has_value() && FbxUI->StaticMeshImportData)
	{
		FbxUI->StaticMeshImportData->bCombineMeshes = CombineMeshesOpt.value() ? 1 : 0;
	}

	// Build nanite (static mesh)
	sol::optional<bool> NaniteOpt = Opts.get<sol::optional<bool>>("build_nanite");
	if (NaniteOpt.has_value() && FbxUI->StaticMeshImportData)
	{
		FbxUI->StaticMeshImportData->bBuildNanite = NaniteOpt.value() ? 1 : 0;
	}

	// ---- Transform properties (rotation, translation, scale) ----
	// These are set on BOTH static and skeletal mesh import data sub-objects
	// so the correct one is used regardless of import type.

	// rotation={pitch=-90, yaw=0, roll=0} — e.g. Y-up to Z-up fix for CLO/Marvelous Designer
	sol::optional<sol::table> RotationOpt = Opts.get<sol::optional<sol::table>>("rotation");
	if (RotationOpt.has_value())
	{
		sol::table RT = RotationOpt.value();
		FRotator ImportRotation(
			RT.get_or("pitch", 0.0),
			RT.get_or("yaw", 0.0),
			RT.get_or("roll", 0.0)
		);
		if (FbxUI->StaticMeshImportData)
			FbxUI->StaticMeshImportData->ImportRotation = ImportRotation;
		if (FbxUI->SkeletalMeshImportData)
			FbxUI->SkeletalMeshImportData->ImportRotation = ImportRotation;
		if (FbxUI->AnimSequenceImportData)
			FbxUI->AnimSequenceImportData->ImportRotation = ImportRotation;
	}

	// translation={x=0, y=0, z=100} — offset the imported mesh
	sol::optional<sol::table> TranslationOpt = Opts.get<sol::optional<sol::table>>("translation");
	if (TranslationOpt.has_value())
	{
		sol::table TT = TranslationOpt.value();
		FVector ImportTranslation(
			TT.get_or("x", 0.0),
			TT.get_or("y", 0.0),
			TT.get_or("z", 0.0)
		);
		if (FbxUI->StaticMeshImportData)
			FbxUI->StaticMeshImportData->ImportTranslation = ImportTranslation;
		if (FbxUI->SkeletalMeshImportData)
			FbxUI->SkeletalMeshImportData->ImportTranslation = ImportTranslation;
		if (FbxUI->AnimSequenceImportData)
			FbxUI->AnimSequenceImportData->ImportTranslation = ImportTranslation;
	}

	// scale — uniform scale factor. Accepts number (scale=0.01) or table (scale={x=1,y=1,z=1})
	// FBX importer only supports uniform scale; for table input, uses x component.
	{
		float ImportScale = 0.f;
		bool bHasScale = false;
		sol::object ScaleObj = Opts["scale"];
		if (ScaleObj.is<double>() || ScaleObj.is<int>())
		{
			ImportScale = ScaleObj.is<double>() ? static_cast<float>(ScaleObj.as<double>()) : static_cast<float>(ScaleObj.as<int>());
			bHasScale = true;
		}
		else if (ScaleObj.is<sol::table>())
		{
			sol::table ST = ScaleObj.as<sol::table>();
			ImportScale = static_cast<float>(ST.get_or("x", 1.0));
			bHasScale = true;
		}
		if (bHasScale)
		{
			if (FbxUI->StaticMeshImportData)
				FbxUI->StaticMeshImportData->ImportUniformScale = ImportScale;
			if (FbxUI->SkeletalMeshImportData)
				FbxUI->SkeletalMeshImportData->ImportUniformScale = ImportScale;
			if (FbxUI->AnimSequenceImportData)
				FbxUI->AnimSequenceImportData->ImportUniformScale = ImportScale;
		}
	}

	// convert_scene=true — convert from FBX coordinate system to UE coordinate system
	sol::optional<bool> ConvertSceneOpt = Opts.get<sol::optional<bool>>("convert_scene");
	if (ConvertSceneOpt.has_value())
	{
		bool bVal = ConvertSceneOpt.value();
		if (FbxUI->StaticMeshImportData)
			FbxUI->StaticMeshImportData->bConvertScene = bVal;
		if (FbxUI->SkeletalMeshImportData)
			FbxUI->SkeletalMeshImportData->bConvertScene = bVal;
	}

	// convert_scene_unit=true — convert from FBX unit to UE unit (centimeters)
	sol::optional<bool> ConvertUnitOpt = Opts.get<sol::optional<bool>>("convert_scene_unit");
	if (ConvertUnitOpt.has_value())
	{
		bool bVal = ConvertUnitOpt.value();
		if (FbxUI->StaticMeshImportData)
			FbxUI->StaticMeshImportData->bConvertSceneUnit = bVal;
		if (FbxUI->SkeletalMeshImportData)
			FbxUI->SkeletalMeshImportData->bConvertSceneUnit = bVal;
	}

	// force_front_x_axis=true — force front axis to X instead of -Y
	sol::optional<bool> ForceFrontXOpt = Opts.get<sol::optional<bool>>("force_front_x_axis");
	if (ForceFrontXOpt.has_value())
	{
		bool bVal = ForceFrontXOpt.value();
		if (FbxUI->StaticMeshImportData)
			FbxUI->StaticMeshImportData->bForceFrontXAxis = bVal;
		if (FbxUI->SkeletalMeshImportData)
			FbxUI->SkeletalMeshImportData->bForceFrontXAxis = bVal;
	}

	// transform_vertex_to_absolute=true — apply node absolute transform to mesh vertices
	sol::optional<bool> TransformVertOpt = Opts.get<sol::optional<bool>>("transform_vertex_to_absolute");
	if (TransformVertOpt.has_value() && FbxUI->StaticMeshImportData)
	{
		FbxUI->StaticMeshImportData->bTransformVertexToAbsolute = TransformVertOpt.value();
	}

	// bake_pivot_in_vertex=true — apply inverse node rotation pivot to mesh vertices
	sol::optional<bool> BakePivotOpt = Opts.get<sol::optional<bool>>("bake_pivot_in_vertex");
	if (BakePivotOpt.has_value() && FbxUI->StaticMeshImportData)
	{
		FbxUI->StaticMeshImportData->bBakePivotInVertex = BakePivotOpt.value();
	}

	// Reflection passthrough: apply `properties={...}` against the UI and every
	// populated sub-object so agents can reach UPROPERTYs we don't alias above
	// (e.g. bCreatePhysicsAsset, bUseT0AsRefPose, MorphTargetImportType).
	//
	// Per-property "not found" warnings are suppressed: the same table is fanned
	// out across multiple sub-objects on purpose, so a miss on StaticMeshImportData
	// and a hit on SkeletalMeshImportData is expected — not an error. Only hard
	// errors from ApplyTable surface at [WARN].
	sol::optional<sol::table> PropsTable = Opts.get<sol::optional<sol::table>>("properties");
	if (PropsTable.has_value())
	{
		const sol::table& P = PropsTable.value();
		FString Err;
		NeoLuaProperty::ApplyTable(FbxUI, P, Err, /*OutWarnings=*/nullptr);
		if (FbxUI->StaticMeshImportData)
			NeoLuaProperty::ApplyTable(FbxUI->StaticMeshImportData, P, Err, nullptr);
		if (FbxUI->SkeletalMeshImportData)
			NeoLuaProperty::ApplyTable(FbxUI->SkeletalMeshImportData, P, Err, nullptr);
		if (FbxUI->AnimSequenceImportData)
			NeoLuaProperty::ApplyTable(FbxUI->AnimSequenceImportData, P, Err, nullptr);
		if (!Err.IsEmpty())
		{
			Session.Log(FString::Printf(TEXT("[WARN] fbx properties -> %s"), *Err));
		}
		// An explicit MeshTypeToImport / bImportAsSkeletal through reflection also pins the type.
		if (P.get<sol::optional<sol::object>>("MeshTypeToImport").has_value()
			|| P.get<sol::optional<sol::object>>("bImportAsSkeletal").has_value())
		{
			bMeshTypePinned = true;
		}
	}

	// Only disable the factory's type detection when the caller pinned the type; with a
	// pinned type the factory must not overwrite MeshTypeToImport (FbxFactory.cpp:345-353).
	FbxUI->bAutomatedImportShouldDetectType = !bMeshTypePinned;

	Task->Options = FbxUI;
}

/**
 * FBX-only keys that ConfigureFbxOptions honours but the Interchange route drops. The
 * import_* toggles, type/import_as_skeletal, skeleton, build_nanite, rotation/translation/
 * scale and properties are mapped onto the pipeline by CreateConfiguredPipeline and are
 * therefore not listed here.
 */
static TArray<FString> CollectFbxOnlyKeysIgnoredByInterchange(const sol::table& Opts)
{
	static const char* IgnoredKeys[] = {
		"auto_generate_collision", "combine_meshes", "convert_scene", "convert_scene_unit",
		"force_front_x_axis", "transform_vertex_to_absolute", "bake_pivot_in_vertex", nullptr
	};
	TArray<FString> Present;
	for (int32 Index = 0; IgnoredKeys[Index]; ++Index)
	{
		if (Opts.get<sol::optional<sol::object>>(IgnoredKeys[Index]).has_value())
		{
			Present.Add(UTF8_TO_TCHAR(IgnoredKeys[Index]));
		}
	}
	return Present;
}

/** Append the "ignored on the interchange route" clause to a routing note (no-op when none apply). */
static void AppendIgnoredFbxKeysNote(const sol::table& Opts, FString& Note)
{
	const TArray<FString> Ignored = CollectFbxOnlyKeysIgnoredByInterchange(Opts);
	if (Ignored.Num() == 0)
	{
		return;
	}
	if (!Note.IsEmpty())
	{
		Note += TEXT("; ");
	}
	Note += FString::Printf(TEXT("ignored on the interchange route (FBX-only keys, use importer='legacy' or the Interchange aliases): %s"), *FString::Join(Ignored, TEXT(", ")));
}

// ============================================================================
// IMPORTER ROUTING
// ============================================================================

/**
 * Routing facts (UE 5.5-5.8): with no UFactory forced, IAssetTools::ImportAssetTasks
 * already routes FBX through Interchange (AssetTools.cpp:3567-3569
 * bUseInterchangeFramework = IsInterchangeImportEnabled() && SpecifiedFactory == nullptr)
 * and converts the UFbxImportUI options through UInterchangeFbxAssetImportDataConverter.
 * So "legacy" here means Task->Factory = UFbxFactory (the only way to bypass Interchange),
 * "interchange" means our own UInterchangeGenericAssetsPipeline via ImportAssetWithResult,
 * and "auto" keeps the default per-extension routing. See NSAIInterchange::ResolveImporter.
 */
struct FMeshImportRouting
{
	NSAIInterchange::FMeshImportOptions Options;
	NSAIInterchange::EImporterRoute Route = NSAIInterchange::EImporterRoute::Auto;
	FString Note;
	bool bHasOpts = false;
};

/** Parse mesh options + resolve route. Returns false with Error before any engine object is touched. */
static bool PrepareMeshImport(const FString& FilePath, const sol::optional<sol::table>& OptsOpt, FMeshImportRouting& Out, FString& Error)
{
	Out.bHasOpts = OptsOpt.has_value();
	if (OptsOpt.has_value() && !NSAIInterchange::ParseAndStageMeshOptions(OptsOpt.value(), Out.Options, Error))
	{
		return false;
	}
	if (!NSAIInterchange::ResolveImporter(FilePath, Out.Options, Out.Route, Out.Note, Error))
	{
		return false;
	}
	if (Out.Route == NSAIInterchange::EImporterRoute::Interchange && OptsOpt.has_value())
	{
		AppendIgnoredFbxKeysNote(OptsOpt.value(), Out.Note);
	}
	return true;
}

/** Build a refusal result shared by every mesh verb. */
static sol::table MakeRefusal(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Error)
{
	Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
	sol::table R = Lua.create_table();
	R["success"] = false;
	R["ok"] = false;
	R["error"] = TCHAR_TO_UTF8(*Error);
	R["imported_assets"] = Lua.create_table();
	R["meshes"] = Lua.create_table();
	return R;
}

/** Attach importer/meshes/note fields to a mesh verb result. */
static void DecorateMeshResult(sol::table& Result, sol::state_view& Lua, const TArray<FString>& Paths, NSAIInterchange::EImporterRoute Route, const FString& Note)
{
	Result["importer"] = TCHAR_TO_UTF8(NSAIInterchange::ImporterToString(Route));
	Result["meshes"] = NSAIInterchange::DescribeImportedMeshes(Paths, Lua);
	if (!Note.IsEmpty())
	{
		Result["note"] = TCHAR_TO_UTF8(*Note);
	}
}

/** importer='legacy': force UFbxFactory so AssetTools skips Interchange (AssetTools.cpp:3569). */
static void ForceLegacyFbxFactory(UAssetImportTask* Task, const NSAIInterchange::FMeshImportOptions& Options, FLuaSessionData& Session)
{
	UFbxFactory* Factory = NewObject<UFbxFactory>(GetTransientPackage());
	Task->Factory = Factory;
	UFbxImportUI* FbxUI = Cast<UFbxImportUI>(Task->Options);
	if (!FbxUI && Options.HasAnyPipelineOption())
	{
		// Fresh UI with no type pinned: leave bAutomatedImportShouldDetectType at its CDO
		// default (true, FbxFactory.cpp:1242) so FactoryCreateFile copies the detected
		// MeshTypeToImport into this override UI (FbxFactory.cpp:345-353).
		FbxUI = NewObject<UFbxImportUI>();
		Task->Options = FbxUI;
	}
	if (FbxUI)
	{
		NSAIInterchange::ApplyMeshOptionsToFbxImportUI(FbxUI, Options);
	}
	Session.Log(TEXT("[INFO] importer=legacy -> Task->Factory = UFbxFactory (Interchange bypassed)"));
}

// ============================================================================
// INTERCHANGE IMPORT (GLB, OBJ, USD, and FBX when routed explicitly)
// ============================================================================

/**
 * Build the UInterchangeGenericAssetsPipeline used by both the real import and the
 * dry-run plan verb. Order: transform/type/skeleton/build_nanite aliases, then the
 * validated mesh aliases (ApplyMeshOptions), then the properties={} reflection
 * passthrough so an explicit UPROPERTY name still wins over an alias.
 */
UInterchangeGenericAssetsPipeline* NSAIInterchangeExtension::CreateConfiguredPipeline(
	const sol::table* OptsPtr,
	const NSAIInterchange::FMeshImportOptions& MeshOptions,
	FLuaSessionData& Session)
{
	UInterchangeGenericAssetsPipeline* Pipeline = NewObject<UInterchangeGenericAssetsPipeline>(GetTransientPackage());
	if (!OptsPtr)
	{
		NSAIInterchange::ApplyMeshOptions(Pipeline, MeshOptions);
		return Pipeline;
	}
	const sol::table& Opts = *OptsPtr;

	// Rotation offset: rotation={pitch=-90, yaw=0, roll=0}
	sol::optional<sol::table> RotOpt = Opts.get<sol::optional<sol::table>>("rotation");
	if (RotOpt.has_value())
	{
		sol::table RT = RotOpt.value();
		Pipeline->ImportOffsetRotation = FRotator(
			RT.get_or("pitch", 0.0),
			RT.get_or("yaw", 0.0),
			RT.get_or("roll", 0.0));
	}

	// Translation offset: translation={x=0, y=0, z=0}
	sol::optional<sol::table> TransOpt = Opts.get<sol::optional<sol::table>>("translation");
	if (TransOpt.has_value())
	{
		sol::table TT = TransOpt.value();
		Pipeline->ImportOffsetTranslation = FVector(
			TT.get_or("x", 0.0),
			TT.get_or("y", 0.0),
			TT.get_or("z", 0.0));
	}

	// Uniform scale
	sol::object ScaleObj = Opts["scale"];
	if (ScaleObj.is<double>() || ScaleObj.is<int>())
	{
		Pipeline->ImportOffsetUniformScale = ScaleObj.is<double>()
			? static_cast<float>(ScaleObj.as<double>())
			: static_cast<float>(ScaleObj.as<int>());
	}
	else if (ScaleObj.is<sol::table>())
	{
		Pipeline->ImportOffsetUniformScale = static_cast<float>(ScaleObj.as<sol::table>().get_or("x", 1.0));
	}

	// Force mesh type: type="skeletal"|"static" or import_as_skeletal=true
	bool bForceSkeletal = false;
	bool bForceStatic = false;

	sol::optional<std::string> TypeOpt = Opts.get<sol::optional<std::string>>("type");
	if (TypeOpt.has_value())
	{
		FString TypeStr = NeoLuaStr::ToFStringOpt(TypeOpt);
		if (TypeStr.Equals(TEXT("skeletal"), ESearchCase::IgnoreCase))
			bForceSkeletal = true;
		else if (TypeStr.Equals(TEXT("static"), ESearchCase::IgnoreCase))
			bForceStatic = true;
	}

	sol::optional<bool> AsSkeletalOpt = Opts.get<sol::optional<bool>>("import_as_skeletal");
	if (AsSkeletalOpt.has_value() && AsSkeletalOpt.value())
		bForceSkeletal = true;

	if (Pipeline->CommonMeshesProperties)
	{
		if (bForceSkeletal)
			Pipeline->CommonMeshesProperties->ForceAllMeshAsType = EInterchangeForceMeshType::IFMT_SkeletalMesh;
		else if (bForceStatic)
			Pipeline->CommonMeshesProperties->ForceAllMeshAsType = EInterchangeForceMeshType::IFMT_StaticMesh;
	}

	// Skeleton binding
	sol::optional<std::string> SkelOpt = Opts.get<sol::optional<std::string>>("skeleton");
	if (SkelOpt.has_value() && Pipeline->CommonSkeletalMeshesAndAnimationsProperties)
	{
		FString SkelPath = NeoLuaStr::ToFStringOpt(SkelOpt);
		if (!SkelPath.Contains(TEXT(".")))
		{
			FString AssetName = FPaths::GetBaseFilename(SkelPath);
			SkelPath = SkelPath + TEXT(".") + AssetName;
		}
		USkeleton* Skeleton = NeoLuaAsset::Resolve<USkeleton>(SkelPath);
		if (Skeleton)
		{
			Pipeline->CommonSkeletalMeshesAndAnimationsProperties->Skeleton = Skeleton;
			// If skeleton provided and type not explicitly set, default to skeletal
			if (!bForceSkeletal && !bForceStatic && Pipeline->CommonMeshesProperties)
			{
				Pipeline->CommonMeshesProperties->ForceAllMeshAsType = EInterchangeForceMeshType::IFMT_SkeletalMesh;
			}
		}
		else
		{
			Session.Log(FString::Printf(TEXT("[WARN] Interchange -> skeleton not found: %s"), *SkelPath));
		}
	}

	// Nanite
	sol::optional<bool> NaniteOpt = Opts.get<sol::optional<bool>>("build_nanite");
	if (NaniteOpt.has_value() && Pipeline->MeshPipeline)
	{
		Pipeline->MeshPipeline->bBuildNanite = NaniteOpt.value();
	}

	// FBX import_* toggles mapped onto the pipeline chain so they survive the auto ->
	// interchange upgrade (5.8 lines; present on 5.5-5.7 too):
	//   import_materials  -> UInterchangeGenericMaterialPipeline::bImportMaterials (:85)
	//   import_textures   -> UInterchangeGenericTexturePipeline::bImportTextures (:32)
	//   import_animations -> UInterchangeGenericAnimationPipeline::bImportAnimations (:69)
	//   import_mesh       -> UInterchangeGenericMeshPipeline::bImportStaticMeshes (:73) and bImportSkeletalMeshes (:204)
	sol::optional<bool> ImportMaterialsOpt = Opts.get<sol::optional<bool>>("import_materials");
	if (ImportMaterialsOpt.has_value() && Pipeline->MaterialPipeline)
	{
		Pipeline->MaterialPipeline->bImportMaterials = ImportMaterialsOpt.value();
	}
	sol::optional<bool> ImportTexturesOpt = Opts.get<sol::optional<bool>>("import_textures");
	if (ImportTexturesOpt.has_value() && Pipeline->MaterialPipeline && Pipeline->MaterialPipeline->TexturePipeline)
	{
		Pipeline->MaterialPipeline->TexturePipeline->bImportTextures = ImportTexturesOpt.value();
	}
	sol::optional<bool> ImportAnimationsOpt = Opts.get<sol::optional<bool>>("import_animations");
	if (ImportAnimationsOpt.has_value() && Pipeline->AnimationPipeline)
	{
		Pipeline->AnimationPipeline->bImportAnimations = ImportAnimationsOpt.value();
	}
	sol::optional<bool> ImportMeshOpt = Opts.get<sol::optional<bool>>("import_mesh");
	if (ImportMeshOpt.has_value() && Pipeline->MeshPipeline)
	{
		Pipeline->MeshPipeline->bImportStaticMeshes = ImportMeshOpt.value();
		Pipeline->MeshPipeline->bImportSkeletalMeshes = ImportMeshOpt.value();
	}

	// Validated mesh aliases (collision*, import_lods, lod_group, lod_screen_sizes,
	// create_physics_asset). Already staged by ParseAndStageMeshOptions.
	NSAIInterchange::ApplyMeshOptions(Pipeline, MeshOptions);

	// Reflection passthrough: apply `properties={...}` against the pipeline and every
	// populated sub-object. Agents reach UPROPERTYs like bSceneNameSubFolder, bImportLods,
	// bImportStaticMeshes, bGenerateLightmapUVs, bImportOnlyAnimations, and any other
	// editable option on the pipeline chain. Per-property "not found" warnings are
	// suppressed because the same table is fanned across multiple sub-objects by design.
	sol::optional<sol::table> PropsTable = Opts.get<sol::optional<sol::table>>("properties");
	if (PropsTable.has_value())
	{
		const sol::table& P = PropsTable.value();
		FString Err;
		NeoLuaProperty::ApplyTable(Pipeline, P, Err, /*OutWarnings=*/nullptr);
		if (Pipeline->MeshPipeline)
			NeoLuaProperty::ApplyTable(Pipeline->MeshPipeline, P, Err, nullptr);
		if (Pipeline->CommonMeshesProperties)
			NeoLuaProperty::ApplyTable(Pipeline->CommonMeshesProperties, P, Err, nullptr);
		if (Pipeline->CommonSkeletalMeshesAndAnimationsProperties)
			NeoLuaProperty::ApplyTable(Pipeline->CommonSkeletalMeshesAndAnimationsProperties, P, Err, nullptr);
		if (!Err.IsEmpty())
		{
			Session.Log(FString::Printf(TEXT("[WARN] interchange pipeline properties -> %s"), *Err));
		}
	}

	return Pipeline;
}

/**
 * Import a file via Interchange with full pipeline control.
 * Handles GLB, OBJ, USD, GLTF, FBX and any format with a registered translator.
 *
 * @param bSave — if true, save the packages containing every imported object after the
 *                import settles. This mirrors the IAssetTools path where
 *                ImportTask->bSave triggers UEditorLoadingAndSavingUtils::SavePackages;
 *                the direct Interchange path bypasses that, so we run it manually here.
 */
static bool ExecuteInterchangeImport(
	const FString& SourcePath,
	const FString& DestPath,
	const FString& DestName,
	bool bSave,
	const sol::table* OptsPtr,
	const NSAIInterchange::FMeshImportOptions& MeshOptions,
	TArray<FString>& OutPaths,
	FLuaSessionData& Session)
{
	UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();

	FString FullPath = FPaths::ConvertRelativePathToFull(SourcePath);
	UInterchangeSourceData* SourceData = NewObject<UInterchangeSourceData>();
	SourceData->SetFilename(FullPath);

	// Create + configure the pipeline (shared with interchange_plan_import).
	UInterchangeGenericAssetsPipeline* Pipeline = NSAIInterchangeExtension::CreateConfiguredPipeline(OptsPtr, MeshOptions, Session);

	// Build import parameters
	FImportAssetParameters ImportParams;
	ImportParams.bIsAutomated = true;
	ImportParams.bReplaceExisting = OptsPtr ? OptsPtr->get_or("replace", true) : true;
	if (!DestName.IsEmpty())
	{
		ImportParams.DestinationName = DestName;
	}
	ImportParams.OverridePipelines.Add(FSoftObjectPath(Pipeline));

	// Synchronous import
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	UE::Interchange::FAssetImportResultRef Result = Manager.ImportAssetWithResult(DestPath, SourceData, ImportParams);
	Result->WaitUntilDone();

	TArray<UObject*> ImportedObjects = Result->GetImportedObjects();
	for (UObject* Obj : ImportedObjects)
	{
		if (Obj)
		{
			OutPaths.Add(Obj->GetPathName());
		}
	}

	// Save packages if requested — the direct Interchange path has no equivalent of
	// UAssetImportTask::bSave, so we run SavePackages ourselves.
	if (bSave && ImportedObjects.Num() > 0)
	{
		TArray<UPackage*> Packages;
		for (UObject* Obj : ImportedObjects)
		{
			if (Obj)
			{
				Packages.AddUnique(Obj->GetOutermost());
			}
		}
		if (Packages.Num() > 0)
		{
			bool bCanSave = true;
			for (UPackage* Package : Packages)
			{
				bCanSave &= Session.EnsurePackageEditable(
					Package,
					TEXT("interchange save"),
					/*bForceRefresh=*/true);
			}
			if (!bCanSave ||
				!UEditorLoadingAndSavingUtils::SavePackages(Packages, /*bOnlyDirty=*/true))
			{
				return false;
			}
		}
	}

	return ImportedObjects.Num() > 0;
#else
	bool bSuccess = Manager.ImportAsset(DestPath, SourceData, ImportParams);
	return bSuccess;
#endif
}

// ============================================================================
// BINDING
// ============================================================================

static TArray<FLuaFunctionDoc> AssetImportDocs = {
	{ TEXT("import_asset(source_path, dest_path, opts?)"), TEXT("Import a file into the project. importer='auto'(default: FBX via UFbxImportUI+AssetTools, others via Interchange)|'interchange'|'legacy'(UFbxFactory, FBX only). opts: rotation, translation, scale, skeleton, type, import_animations, save, properties={...}, plus validated Interchange mesh aliases collision, collision_by_name, one_convex_hull_per_ucx, collision_type (Box|Sphere|Capsule|Convex10DOP_X|Convex10DOP_Y|Convex10DOP_Z|Convex18DOP|Convex26DOP|None), force_collision_primitives (5.6+), import_lods, lod_group, lod_screen_sizes={...}, create_physics_asset. A bad key/type/enum refuses the whole call before anything is written. Mesh aliases on an FBX upgrade importer='auto' to 'interchange' (result.note)."), TEXT("{success, imported_assets, importer, meshes={ {path, class, lod_count, has_collision, collision_shapes, ...} }, note?, error?}") },
	{ TEXT("import_assets(files_array, dest_path, opts?)"), TEXT("Batch import multiple files. Routes each file with the same importer rules as import_asset; importer is the shared route or 'mixed' and routes={[file]=route} lists each file. opts: same as import_asset."), TEXT("{success, count, imported_assets, importer, routes, meshes, note?}") },
	{ TEXT("reimport_asset(asset_path)"), TEXT("Reimport an asset from its original source file"), TEXT("{success, source_file}") },
	{ TEXT("reimport_assets(asset_paths_array)"), TEXT("Batch reimport multiple assets from their original source files"), TEXT("{success, count}") },
	{ TEXT("can_import(source_path)"), TEXT("Check if Interchange can import the given file format"), TEXT("bool") },
	{ TEXT("can_reimport(asset_path)"), TEXT("Check if an asset can be reimported. Returns source file paths."), TEXT("{can_reimport, source_files}") },
	{ TEXT("can_translate_with_payload_interface(source_path, payload_interface_class)"), TEXT("Check if a translator supporting a given payload interface can translate the source"), TEXT("bool") },
	{ TEXT("get_import_data(asset_path)"), TEXT("Get import metadata for an asset — source files, display labels, per-source timestamps/hashes, plus Interchange pipeline classes, factory node IDs, translator settings, and interchange.mesh_factory_nodes (per mesh factory node: lod_data_count and per-LOD collision counts, same shape as interchange_plan_import) so a recorded import can be diffed against a plan"), TEXT("table") },
	{ TEXT("interchange_plan_import(source_path, opts?)"), TEXT("Dry run: translate the file with its registered Interchange translator and run the generic assets pipeline pre-import stage on a transient node container with the same opts as import_mesh (collision*, import_lods, lod_group, lod_screen_sizes, create_physics_asset, rotation/translation/scale/type/skeleton/build_nanite, properties={...}). Reports what would be created without importing anything: factory_nodes={ {uid, label, class='static'|'skeletal'|'geometry_cache', lod_data_count, lods={ {index, mesh_count, collision={box,sphere,capsule,convex,total}, import_collision, collision_type} }, collision_total, lod_group?, create_physics_asset?} }. Refuses while an import is running (FBX translation is not thread safe)."), TEXT("{ok, source, translator, translated, node_count, mesh_factory_node_count, factory_nodes, messages={ {type, text, class} }, error_count, engine_version, error?}") },
	{ TEXT("get_supported_formats()"), TEXT("List all file formats supported by Interchange import (Assets + Scenes + Actors translator types)"), TEXT("string[]") },
	{ TEXT("get_supported_asset_type_formats(asset_type, translator_type?)"), TEXT("List formats for a specific asset type (textures|materials|meshes|animations|sounds|grooms), optionally filtered by translator type (assets|actors|scenes)"), TEXT("string[]") },
	{ TEXT("get_supported_formats_for_object(asset_path, source_file_index?)"), TEXT("List source extensions valid for reimporting a specific asset"), TEXT("string[]") },
	{ TEXT("resolve_import_filename(relative_path, asset_or_package_path)"), TEXT("Resolve an AssetImportData-relative source path to absolute"), TEXT("string") },
	{ TEXT("sanitize_import_filename(abs_path, asset_or_package_path)"), TEXT("Normalize an absolute source path relative to an asset's package"), TEXT("string") },
	{ TEXT("import_texture(source_path, dest_path, opts?)"), TEXT("Import a texture with post-import property overrides (srgb, compression, lod_group, mip_gen_settings, max_texture_size) plus properties={...} reflection passthrough"), TEXT("{success, imported_assets}") },
	{ TEXT("import_mesh(source_path, dest_path, opts?)"), TEXT("Import a mesh (FBX/GLB/OBJ/USD). opts: type='skeletal'|'static', rotation={pitch,yaw,roll}, translation={x,y,z}, scale, skeleton, build_nanite, save, properties={...}, importer='auto'|'interchange'|'legacy', and the validated Interchange mesh aliases: collision, collision_by_name, one_convex_hull_per_ucx, collision_type, force_collision_primitives (5.6+), import_lods, lod_group, lod_screen_sizes, create_physics_asset. Result echoes lod_count/collision_shapes per imported mesh (read from the UStaticMesh/USkeletalMesh; the same numbers open_asset(path):info() reports). Preview first with interchange_plan_import(source, opts)."), TEXT("{success, imported_assets, importer, meshes, note?, error?}") },
	{ TEXT("import_skeletal_mesh(source_path, dest_path, opts?)"), TEXT("Import as skeletal mesh (FBX/GLB/OBJ/USD). Auto-forces skeletal type. opts: skeleton, rotation={pitch,yaw,roll}, translation={x,y,z}, scale, save, properties={...}, importer, import_lods, create_physics_asset (and the other mesh aliases; collision ones only matter for static meshes)."), TEXT("{success, imported_assets, importer, meshes, note?, error?}") },
	{ TEXT("import_audio(source_path, dest_path, opts?)"), TEXT("Import an audio file (WAV, OGG, etc.)"), TEXT("{success, imported_assets}") },
	{ TEXT("import_scene(source_path, dest_path, opts?)"), TEXT("Import an entire scene (GLB/USD/FBX) via Interchange — imports assets with transforms. opts: rotation, translation, scale, replace, save, properties={...}"), TEXT("{success, imported_assets}") },
	{ TEXT("import_with_options(source_path, dest_path, factory_class, options_object_path)"), TEXT("Import using a specific UFactory class and options object. Pass an empty options_object_path to use factory defaults; a non-empty path that fails to resolve is a hard failure."), TEXT("{success, imported_assets}") },
	{ TEXT("export_asset(asset_path, file_path, opts?)"), TEXT("Export an asset to disk — format determined by file extension. Paths are sandboxed to project_dir() and user temp dir; external paths are rejected."), TEXT("{success, errors}") },
	{ TEXT("update_reimport_path(asset_path, source_file_path)"), TEXT("Update the source file path for reimporting an asset"), TEXT("{success}") },
};

static void BindAssetImport(sol::state& Lua, FLuaSessionData& Session)
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("InterchangeImport")))
	{
		Session.Log(TEXT("[WARN] Interchange plugin is not loaded. Enable it in Edit > Plugins to use this feature."));
		return;
	}
	// ================================================================
	// 1. import_asset(source_path, dest_path, opts?)
	// ================================================================
	Lua.set_function("import_asset", [&Session](
		const std::string& SourcePath,
		const std::string& DestPath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FSrc = NeoLuaStr::ToFString(SourcePath);
		FString FDest = NeoLuaStr::ToFString(DestPath);

		if (!FPaths::FileExists(FPaths::ConvertRelativePathToFull(FSrc)))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] import_asset -> source file not found: %s. Retry with an absolute disk path or list_files() the parent directory first to confirm the file exists."), *FSrc));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		FString DestName;
		bool bReplace = true;
		bool bAutomated = true;
		bool bSave = true;

		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			sol::optional<std::string> NameOpt = Opts.get<sol::optional<std::string>>("name");
			if (NameOpt.has_value()) DestName = NeoLuaStr::ToFStringOpt(NameOpt);
			if (Opts.get<sol::optional<bool>>("replace").has_value()) bReplace = Opts.get<bool>("replace");
			if (Opts.get<sol::optional<bool>>("automated").has_value()) bAutomated = Opts.get<bool>("automated");
			if (Opts.get<sol::optional<bool>>("save").has_value()) bSave = Opts.get<bool>("save");
		}

		// Validate mesh aliases + resolve the importer before any engine object is created.
		FMeshImportRouting Routing;
		FString RouteError;
		if (!PrepareMeshImport(FSrc, OptsOpt, Routing, RouteError))
		{
			return MakeRefusal(LuaView, Session, TEXT("import_asset"), RouteError);
		}
		if (!Routing.Note.IsEmpty())
		{
			Session.Log(FString::Printf(TEXT("[WARN] import_asset -> %s"), *Routing.Note));
		}

		TArray<FString> ImportedPaths;
		bool bSuccess = false;

		using NSAIInterchange::EImporterRoute;
		if (Routing.Route == EImporterRoute::Interchange && (Routing.bHasOpts || Routing.Options.bImporterExplicit))
		{
			// Direct Interchange pipeline so rotation/translation/scale/skeleton/type and the
			// mesh aliases are applied on our own UInterchangeGenericAssetsPipeline.
			bSuccess = ExecuteInterchangeImport(FSrc, FDest, DestName, bSave,
				Routing.bHasOpts ? &OptsOpt.value() : nullptr, Routing.Options, ImportedPaths, Session);
		}
		else if (Routing.Route == EImporterRoute::Interchange)
		{
			// Non-FBX with no opts — default task (IAssetTools delegates to Interchange internally)
			UAssetImportTask* Task = CreateImportTask(FSrc, FDest, DestName, bReplace, bAutomated, bSave);
			bSuccess = ExecuteImportTask(Task, ImportedPaths);
		}
		else
		{
			// FBX — UFbxImportUI options through AssetTools ('auto', converted to Interchange by
			// the engine) or forced UFbxFactory ('legacy').
			UAssetImportTask* Task = CreateImportTask(FSrc, FDest, DestName, bReplace, bAutomated, bSave);
			if (OptsOpt.has_value())
			{
				ConfigureFbxOptions(Task, OptsOpt.value(), Session);
			}
			if (Routing.Route == EImporterRoute::Legacy)
			{
				ForceLegacyFbxFactory(Task, Routing.Options, Session);
			}
			bSuccess = ExecuteImportTask(Task, ImportedPaths);
		}

		Session.Log(FString::Printf(TEXT("[%s] import_asset -> %d asset(s) from %s (importer=%s)"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"), ImportedPaths.Num(), *FPaths::GetCleanFilename(FSrc),
			NSAIInterchange::ImporterToString(Routing.Route)));

		sol::table Result = MakeImportResult(LuaView, bSuccess, ImportedPaths);
		DecorateMeshResult(Result, LuaView, ImportedPaths, Routing.Route, Routing.Note);
		return Result;
	});

	// ================================================================
	// 2. import_assets(files_array, dest_path, opts?)
	// ================================================================
	Lua.set_function("import_assets", [&Session](
		sol::table FilesArray,
		const std::string& DestPath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FDest = NeoLuaStr::ToFString(DestPath);

		FString DestName;
		bool bReplace = true;
		bool bAutomated = true;
		bool bSave = true;

		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			sol::optional<std::string> NameOpt = Opts.get<sol::optional<std::string>>("name");
			if (NameOpt.has_value()) DestName = NeoLuaStr::ToFStringOpt(NameOpt);
			if (Opts.get<sol::optional<bool>>("replace").has_value()) bReplace = Opts.get<bool>("replace");
			if (Opts.get<sol::optional<bool>>("automated").has_value()) bAutomated = Opts.get<bool>("automated");
			if (Opts.get<sol::optional<bool>>("save").has_value()) bSave = Opts.get<bool>("save");
		}

		// Validate mesh aliases once (they are shared by every file in the batch); the
		// route is resolved per file below.
		NSAIInterchange::FMeshImportOptions MeshOptions;
		{
			FString OptionError;
			if (OptsOpt.has_value() && !NSAIInterchange::ParseAndStageMeshOptions(OptsOpt.value(), MeshOptions, OptionError))
			{
				sol::table R = MakeRefusal(LuaView, Session, TEXT("import_assets"), OptionError);
				R["count"] = 0;
				return R;
			}
		}

		TArray<UAssetImportTask*> LegacyTasks;
		TArray<FString> InterchangeFiles;
		TArray<FString> RouteNotes;
		TArray<FString> DistinctRoutes;
		sol::table Routes = LuaView.create_table(); // {[file] = route} for every file that was routed
		int32 FileCount = 0;

		for (const auto& Pair : FilesArray)
		{
			sol::optional<std::string> FileOpt = Pair.second.as<sol::optional<std::string>>();
			if (!FileOpt.has_value()) continue;

			FString FSrc = NeoLuaStr::ToFStringOpt(FileOpt);
			if (!FPaths::FileExists(FPaths::ConvertRelativePathToFull(FSrc)))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_assets -> source file not found (skipped): %s. Retry with absolute disk paths or list_files() the parent first."), *FSrc));
				continue;
			}

			NSAIInterchange::EImporterRoute Route;
			FString Note, RouteError;
			if (!NSAIInterchange::ResolveImporter(FSrc, MeshOptions, Route, Note, RouteError))
			{
				sol::table R = MakeRefusal(LuaView, Session, TEXT("import_assets"), RouteError);
				R["count"] = 0;
				return R;
			}
			if (Route == NSAIInterchange::EImporterRoute::Interchange && OptsOpt.has_value())
			{
				AppendIgnoredFbxKeysNote(OptsOpt.value(), Note);
			}
			if (!Note.IsEmpty())
			{
				RouteNotes.AddUnique(Note);
			}
			const FString RouteName = NSAIInterchange::ImporterToString(Route);
			DistinctRoutes.AddUnique(RouteName);
			Routes[std::string(TCHAR_TO_UTF8(*FSrc))] = std::string(TCHAR_TO_UTF8(*RouteName));

			using NSAIInterchange::EImporterRoute;
			if (Route == EImporterRoute::Interchange && OptsOpt.has_value())
			{
				InterchangeFiles.Add(FSrc);
			}
			else
			{
				UAssetImportTask* Task = CreateImportTask(FSrc, FDest, DestName, bReplace, bAutomated, bSave);
				if (Route != EImporterRoute::Interchange && OptsOpt.has_value())
				{
					ConfigureFbxOptions(Task, OptsOpt.value(), Session);
				}
				if (Route == EImporterRoute::Legacy)
				{
					ForceLegacyFbxFactory(Task, MeshOptions, Session);
				}
				LegacyTasks.Add(Task);
			}
			FileCount++;
		}

		if (FileCount == 0)
		{
			Session.Log(TEXT("[FAIL] import_assets -> no valid source files provided. Pass an array of absolute disk paths (e.g. { 'C:/a.fbx', 'C:/b.glb' }) and verify each exists on disk first."));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["count"] = 0;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		TArray<FString> AllImported;

		// Execute legacy tasks in batch
		if (LegacyTasks.Num() > 0)
		{
			IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
			AssetTools.ImportAssetTasks(LegacyTasks);

			for (UAssetImportTask* Task : LegacyTasks)
			{
				const TArray<UObject*>& Objects = Task->GetObjects();
				for (UObject* Obj : Objects)
				{
					if (Obj)
					{
						AllImported.Add(Obj->GetPathName());
					}
				}
			}
		}

		// Execute Interchange imports individually (each needs its own pipeline)
		for (const FString& FSrc : InterchangeFiles)
		{
			TArray<FString> Paths;
			if (ExecuteInterchangeImport(FSrc, FDest, DestName, bSave, &OptsOpt.value(), MeshOptions, Paths, Session))
			{
				AllImported.Append(Paths);
			}
		}

		bool bSuccess = AllImported.Num() > 0;
		Session.Log(FString::Printf(TEXT("[%s] import_assets -> %d asset(s) imported from %d file(s)"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"), AllImported.Num(), FileCount));

		sol::table Result = MakeImportResult(LuaView, bSuccess, AllImported);
		Result["count"] = AllImported.Num();
		// One route for the whole batch, or 'mixed' when files resolved differently
		// (e.g. .fbx -> auto, .glb -> interchange); result.routes has the per-file answer.
		if (DistinctRoutes.Num() == 1)
		{
			Result["importer"] = TCHAR_TO_UTF8(*DistinctRoutes[0]);
		}
		else
		{
			Result["importer"] = DistinctRoutes.Num() == 0 ? "auto" : "mixed";
		}
		Result["routes"] = Routes;
		Result["meshes"] = NSAIInterchange::DescribeImportedMeshes(AllImported, LuaView);
		if (RouteNotes.Num() > 0)
		{
			Result["note"] = TCHAR_TO_UTF8(*FString::Join(RouteNotes, TEXT("; ")));
		}
		return Result;
	});

	// ================================================================
	// 3. reimport_asset(asset_path)
	// ================================================================
	Lua.set_function("reimport_asset", [&Session](
		const std::string& AssetPath,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		FString FPath = NeoLuaStr::ToFString(AssetPath);

		UObject* Asset = NeoLuaAsset::Resolve<UObject>(FPath);
		if (!Asset)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] reimport_asset -> could not load asset: %s. Pass a /Game object path (e.g. /Game/Meshes/Cube.Cube) and verify with find_assets() first."), *FPath));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			return R;
		}

		// Get source file before reimport
		FString SourceFile;
		UAssetImportData* ImportData = nullptr;

		// Check for Interchange import data first
		UInterchangeAssetImportData* InterchangeData = UInterchangeAssetImportData::GetFromObject(Asset);
		if (InterchangeData)
		{
			ImportData = InterchangeData;
		}
		else
		{
			// Fall back to general asset import data by searching sub-objects
			TArray<UObject*> SubObjects;
			GetObjectsWithOuter(Asset, SubObjects);
			for (UObject* SubObj : SubObjects)
			{
				if (UAssetImportData* FoundData = Cast<UAssetImportData>(SubObj))
				{
					ImportData = FoundData;
					break;
				}
			}
		}

		if (ImportData)
		{
			SourceFile = ImportData->GetFirstFilename();
		}

		bool bSuccess = FReimportManager::Instance()->Reimport(
			Asset,
			/*bAskForNewFileIfMissing=*/ false,
			/*bShowNotification=*/ true,
			/*PreferredReimportFile=*/ TEXT(""),
			/*SpecifiedReimportHandler=*/ nullptr,
			/*SourceFileIndex=*/ INDEX_NONE,
			/*bForceNewFile=*/ false,
			/*bAutomated=*/ true
		);

		sol::table Result = LuaView.create_table();
		Result["success"] = bSuccess;
		if (!SourceFile.IsEmpty())
		{
			Result["source_file"] = TCHAR_TO_UTF8(*SourceFile);
		}

		Session.Log(FString::Printf(TEXT("[%s] reimport_asset -> %s%s"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"),
			*Asset->GetName(),
			SourceFile.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (source: %s)"), *FPaths::GetCleanFilename(SourceFile))));

		return Result;
	});

	// ================================================================
	// 4. can_import(source_path)
	// ================================================================
	Lua.set_function("can_import", [&Session](
		const std::string& SourcePath,
		sol::this_state S) -> bool
	{
		FString FSrc = FPaths::ConvertRelativePathToFull(NeoLuaStr::ToFString(SourcePath));

		if (!UInterchangeManager::IsInterchangeImportEnabled())
		{
			Session.Log(TEXT("[FAIL] can_import -> Interchange is disabled. Enable the Interchange plugin in Edit > Plugins (and the Interchange Editor/Pipelines sub-plugins), restart the editor, then retry."));
			return false;
		}

		UInterchangeSourceData* SourceData = NewObject<UInterchangeSourceData>();
		SourceData->SetFilename(FSrc);

		UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();
		bool bCan = Manager.CanTranslateSourceData(SourceData);

		Session.Log(FString::Printf(TEXT("[OK] can_import(\"%s\") -> %s"),
			*FPaths::GetCleanFilename(FSrc), bCan ? TEXT("true") : TEXT("false")));

		return bCan;
	});

	// ================================================================
	// 5. get_import_data(asset_path)
	// ================================================================
	Lua.set_function("get_import_data", [&Session](
		const std::string& AssetPath,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		FString FPath = NeoLuaStr::ToFString(AssetPath);

		UObject* Asset = NeoLuaAsset::Resolve<UObject>(FPath);
		if (!Asset)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] get_import_data -> could not load asset: %s. Pass a /Game object path (e.g. /Game/Textures/Foo.Foo) and verify with find_assets() first."), *FPath));
			return sol::lua_nil;
		}

		sol::table Result = LuaView.create_table();
		bool bHasInterchangeData = false;
		TArray<FString> SourceFiles;
		TArray<FString> DisplayLabels;
		int32 SourceFileCount = 0;

		UAssetImportData* ImportData = nullptr;
		UInterchangeAssetImportData* InterchangeData = UInterchangeAssetImportData::GetFromObject(Asset);
		if (InterchangeData)
		{
			bHasInterchangeData = true;
			ImportData = InterchangeData;
		}
		else
		{
			TArray<UObject*> SubObjects;
			GetObjectsWithOuter(Asset, SubObjects);
			for (UObject* SubObj : SubObjects)
			{
				if (UAssetImportData* FoundData = Cast<UAssetImportData>(SubObj))
				{
					ImportData = FoundData;
					break;
				}
			}
		}

		if (ImportData)
		{
			SourceFiles = ImportData->ExtractFilenames();
			ImportData->ExtractDisplayLabels(DisplayLabels);
			SourceFileCount = ImportData->GetSourceFileCount();
		}

		Result["has_interchange_data"] = bHasInterchangeData;
		Result["source_file_count"] = SourceFileCount;

		sol::table FilesTable = LuaView.create_table();
		for (int32 i = 0; i < SourceFiles.Num(); i++)
		{
			FilesTable[i + 1] = TCHAR_TO_UTF8(*SourceFiles[i]);
		}
		Result["source_files"] = FilesTable;

		sol::table LabelsTable = LuaView.create_table();
		for (int32 i = 0; i < DisplayLabels.Num(); i++)
		{
			LabelsTable[i + 1] = TCHAR_TO_UTF8(*DisplayLabels[i]);
		}
		Result["display_labels"] = LabelsTable;

		// Per-source metadata: timestamp, MD5 hash, display label. Populated from
		// FAssetImportInfo::SourceFiles so agents can reason about staleness and
		// multi-source imports (FBX with secondary materials, etc.).
		if (ImportData)
		{
			const FAssetImportInfo& SourceData = ImportData->GetSourceData();
			sol::table SourcesTable = LuaView.create_table();
			for (int32 i = 0; i < SourceData.SourceFiles.Num(); i++)
			{
				const FAssetImportInfo::FSourceFile& SF = SourceData.SourceFiles[i];
				sol::table Entry = LuaView.create_table();
				Entry["relative_filename"] = TCHAR_TO_UTF8(*SF.RelativeFilename);
				Entry["display_label"] = TCHAR_TO_UTF8(*SF.DisplayLabelName);
				Entry["timestamp"] = TCHAR_TO_UTF8(*SF.Timestamp.ToIso8601());
				Entry["file_hash"] = TCHAR_TO_UTF8(*LexToString(SF.FileHash));
				SourcesTable[i + 1] = Entry;
			}
			Result["sources"] = SourcesTable;
		}

		// Interchange-specific enrichment: pipeline class paths, translator settings,
		// factory/translated node unique IDs. Gives agents enough context to inspect
		// *how* the asset was imported (not just from where).
		if (InterchangeData)
		{
			sol::table InterchangeTable = LuaView.create_table();

			InterchangeTable["node_unique_id"] = TCHAR_TO_UTF8(*InterchangeData->NodeUniqueID);

			sol::table PipelineClasses = LuaView.create_table();
			const TArray<UObject*> Pipelines = InterchangeData->GetPipelines();
			for (int32 i = 0; i < Pipelines.Num(); i++)
			{
				if (Pipelines[i])
				{
					PipelineClasses[i + 1] = TCHAR_TO_UTF8(*Pipelines[i]->GetClass()->GetPathName());
				}
			}
			InterchangeTable["pipeline_classes"] = PipelineClasses;
			InterchangeTable["pipeline_count"] = InterchangeData->GetNumberOfPipelines();

			if (const UInterchangeTranslatorSettings* TranslatorSettings = InterchangeData->GetTranslatorSettings())
			{
				InterchangeTable["translator_settings_class"] = TCHAR_TO_UTF8(*TranslatorSettings->GetClass()->GetPathName());
			}

			if (const UInterchangeBaseNodeContainer* NodeContainer = InterchangeData->GetNodeContainer())
			{
				TArray<FString> FactoryNodeIds;
				NodeContainer->IterateNodesOfType<UInterchangeFactoryBaseNode>(
					[&FactoryNodeIds](const FString& Uid, UInterchangeFactoryBaseNode* Node)
					{
						FactoryNodeIds.Add(Uid);
					});
				sol::table FactoryIdsTable = LuaView.create_table();
				for (int32 i = 0; i < FactoryNodeIds.Num(); i++)
				{
					FactoryIdsTable[i + 1] = TCHAR_TO_UTF8(*FactoryNodeIds[i]);
				}
				InterchangeTable["factory_node_ids"] = FactoryIdsTable;

				TArray<FString> AllNodeIds;
				NodeContainer->GetNodes(UInterchangeBaseNode::StaticClass(), AllNodeIds);
				InterchangeTable["node_count"] = AllNodeIds.Num();

				// Per mesh factory node LOD/collision summary (same summarizer as
				// interchange_plan_import) so a recorded import diffs against a plan.
				int32 MeshFactoryNodeCount = 0;
				InterchangeTable["mesh_factory_nodes"] = NSAIInterchange::SummarizeMeshFactoryNodes(NodeContainer, LuaView, &MeshFactoryNodeCount);
				InterchangeTable["mesh_factory_node_count"] = MeshFactoryNodeCount;
			}

			Result["interchange"] = InterchangeTable;
		}

		Session.Log(FString::Printf(TEXT("[OK] get_import_data(\"%s\") -> %d source file(s), interchange=%s"),
			*Asset->GetName(), SourceFiles.Num(),
			bHasInterchangeData ? TEXT("true") : TEXT("false")));

		return Result;
	});

	// ================================================================
	// 6. get_supported_formats()
	// ================================================================
	Lua.set_function("get_supported_formats", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		if (!UInterchangeManager::IsInterchangeImportEnabled())
		{
			Session.Log(TEXT("[FAIL] get_supported_formats -> Interchange is disabled. Enable the Interchange plugin in Edit > Plugins, restart the editor, then retry."));
			return sol::lua_nil;
		}

		UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();

		// Engine semantics: UInterchangeManager::GetSupportedFormats uses EnumHasAllFlags,
		// so Assets = (type & Assets) == Assets, Scenes = (type & Scenes) == Scenes, etc.
		// An Actors-only translator (type == Actors) matches neither Assets nor Scenes, so
		// we must query Actors explicitly to avoid omitting actor-only translators.
		TArray<FString> AllFormats = Manager.GetSupportedFormats(EInterchangeTranslatorType::Assets);
		for (const FString& Fmt : Manager.GetSupportedFormats(EInterchangeTranslatorType::Scenes))
		{
			AllFormats.AddUnique(Fmt);
		}
		for (const FString& Fmt : Manager.GetSupportedFormats(EInterchangeTranslatorType::Actors))
		{
			AllFormats.AddUnique(Fmt);
		}

		AllFormats.Sort();

		sol::table Result = LuaView.create_table();
		for (int32 i = 0; i < AllFormats.Num(); i++)
		{
			Result[i + 1] = TCHAR_TO_UTF8(*AllFormats[i]);
		}

		Session.Log(FString::Printf(TEXT("[OK] get_supported_formats -> %d format(s)"), AllFormats.Num()));
		return Result;
	});

	// ================================================================
	// 6b. get_supported_asset_type_formats(asset_type, translator_type?)
	// ================================================================
	Lua.set_function("get_supported_asset_type_formats", [&Session](
		const std::string& AssetTypeStr,
		sol::optional<std::string> TranslatorTypeOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		if (!UInterchangeManager::IsInterchangeImportEnabled())
		{
			Session.Log(TEXT("[FAIL] get_supported_asset_type_formats -> Interchange is disabled. Enable the Interchange plugin in Edit > Plugins, restart the editor, then retry."));
			return sol::lua_nil;
		}

		// Parse asset type
		FString TypeStr = NeoLuaStr::ToFString(AssetTypeStr);
		EInterchangeTranslatorAssetType AssetType = EInterchangeTranslatorAssetType::None;
		if (TypeStr.Equals(TEXT("textures"), ESearchCase::IgnoreCase))       AssetType = EInterchangeTranslatorAssetType::Textures;
		else if (TypeStr.Equals(TEXT("materials"), ESearchCase::IgnoreCase)) AssetType = EInterchangeTranslatorAssetType::Materials;
		else if (TypeStr.Equals(TEXT("meshes"), ESearchCase::IgnoreCase))    AssetType = EInterchangeTranslatorAssetType::Meshes;
		else if (TypeStr.Equals(TEXT("animations"), ESearchCase::IgnoreCase)) AssetType = EInterchangeTranslatorAssetType::Animations;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		else if (TypeStr.Equals(TEXT("sounds"), ESearchCase::IgnoreCase))    AssetType = EInterchangeTranslatorAssetType::Sounds;
		else if (TypeStr.Equals(TEXT("grooms"), ESearchCase::IgnoreCase))    AssetType = EInterchangeTranslatorAssetType::Grooms;
#endif
		else
		{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
			Session.Log(FString::Printf(TEXT("[FAIL] get_supported_asset_type_formats -> unknown asset_type: %s. Pass one of: textures, materials, meshes, animations, sounds, grooms."), *TypeStr));
#else
			Session.Log(FString::Printf(TEXT("[FAIL] get_supported_asset_type_formats -> unknown asset_type: %s. Pass one of: textures, materials, meshes, animations (sounds/grooms require UE 5.7+)."), *TypeStr));
#endif
			return sol::lua_nil;
		}

		// Optional translator type filter
		EInterchangeTranslatorType TranslatorType = EInterchangeTranslatorType::Invalid;
		if (TranslatorTypeOpt.has_value())
		{
			FString TTStr = NeoLuaStr::ToFStringOpt(TranslatorTypeOpt);
			if (TTStr.Equals(TEXT("assets"), ESearchCase::IgnoreCase))      TranslatorType = EInterchangeTranslatorType::Assets;
			else if (TTStr.Equals(TEXT("actors"), ESearchCase::IgnoreCase)) TranslatorType = EInterchangeTranslatorType::Actors;
			else if (TTStr.Equals(TEXT("scenes"), ESearchCase::IgnoreCase)) TranslatorType = EInterchangeTranslatorType::Scenes;
			else
			{
				Session.Log(FString::Printf(TEXT("[FAIL] get_supported_asset_type_formats -> unknown translator_type: %s. Pass one of: assets, actors, scenes (or omit for any)."), *TTStr));
				return sol::lua_nil;
			}
		}

		UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		TArray<FString> Formats = Manager.GetSupportedAssetTypeFormats(AssetType, TranslatorType, /*bStrictMatchTranslatorType=*/false);
#else
		// Pre-5.7: GetSupportedAssetTypeFormats took only the asset type (no translator filter).
		(void)TranslatorType;
		TArray<FString> Formats = Manager.GetSupportedAssetTypeFormats(AssetType);
#endif
		Formats.Sort();

		sol::table Result = LuaView.create_table();
		for (int32 i = 0; i < Formats.Num(); i++)
		{
			Result[i + 1] = TCHAR_TO_UTF8(*Formats[i]);
		}

		Session.Log(FString::Printf(TEXT("[OK] get_supported_asset_type_formats(%s%s) -> %d format(s)"),
			*TypeStr,
			TranslatorTypeOpt.has_value() ? *FString::Printf(TEXT(", %s"), *NeoLuaStr::ToFStringOpt(TranslatorTypeOpt)) : TEXT(""),
			Formats.Num()));
		return Result;
	});

	// ================================================================
	// 6c. get_supported_formats_for_object(asset_path, source_file_index?)
	// ================================================================
	Lua.set_function("get_supported_formats_for_object", [&Session](
		const std::string& AssetPath,
		sol::optional<int> SourceFileIndexOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		FString FPath = NeoLuaStr::ToFString(AssetPath);

		UObject* Asset = NeoLuaAsset::Resolve<UObject>(FPath);
		if (!Asset)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] get_supported_formats_for_object -> could not load asset: %s. Pass a /Game object path (e.g. /Game/Textures/Foo.Foo)."), *FPath));
			return sol::lua_nil;
		}

		if (!UInterchangeManager::IsInterchangeImportEnabled())
		{
			Session.Log(TEXT("[FAIL] get_supported_formats_for_object -> Interchange is disabled. Enable the Interchange plugin in Edit > Plugins, restart the editor, then retry."));
			return sol::lua_nil;
		}

		UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();
		const int32 Idx = SourceFileIndexOpt.has_value() ? SourceFileIndexOpt.value() : 0;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		TArray<FString> Formats = Manager.GetSupportedFormatsForObject(Asset, Idx);
#else
		// Pre-5.7: signature differs across 5.4/5.5/5.6 and the per-object format query
		// is not part of the stable surface. Surface an empty list rather than try to
		// match every minor-version overload.
		(void)Asset; (void)Idx;
		TArray<FString> Formats;
#endif
		Formats.Sort();

		sol::table Result = LuaView.create_table();
		for (int32 i = 0; i < Formats.Num(); i++)
		{
			Result[i + 1] = TCHAR_TO_UTF8(*Formats[i]);
		}

		Session.Log(FString::Printf(TEXT("[OK] get_supported_formats_for_object(%s, %d) -> %d format(s)"),
			*Asset->GetName(), Idx, Formats.Num()));
		return Result;
	});

	// ================================================================
	// 6d. can_translate_with_payload_interface(source_path, payload_interface_class)
	// ================================================================
	Lua.set_function("can_translate_with_payload_interface", [&Session](
		const std::string& SourcePath,
		const std::string& PayloadInterfaceClassName,
		sol::this_state S) -> bool
	{
		FString FSrc = FPaths::ConvertRelativePathToFull(NeoLuaStr::ToFString(SourcePath));
		FString FIfaceName = NeoLuaStr::ToFString(PayloadInterfaceClassName);

		if (!UInterchangeManager::IsInterchangeImportEnabled())
		{
			Session.Log(TEXT("[FAIL] can_translate_with_payload_interface -> Interchange is disabled. Enable the Interchange plugin in Edit > Plugins, restart the editor, then retry."));
			return false;
		}

		UClass* IfaceClass = FindObject<UClass>(nullptr, *FIfaceName);
		if (!IfaceClass)
		{
			IfaceClass = FindFirstObject<UClass>(*FIfaceName, EFindFirstObjectOptions::NativeFirst);
		}
		if (!IfaceClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] can_translate_with_payload_interface -> payload interface class not found: %s. Pass a full class path such as /Script/InterchangeImport.InterchangeStaticMeshPayloadInterface."), *FIfaceName));
			return false;
		}

		UInterchangeSourceData* SourceData = NewObject<UInterchangeSourceData>();
		SourceData->SetFilename(FSrc);

		UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();
		bool bCan = Manager.CanTranslateSourceDataWithPayloadInterface(SourceData, IfaceClass);

		Session.Log(FString::Printf(TEXT("[OK] can_translate_with_payload_interface(\"%s\", %s) -> %s"),
			*FPaths::GetCleanFilename(FSrc), *FIfaceName, bCan ? TEXT("true") : TEXT("false")));
		return bCan;
	});

	// ================================================================
	// 6e. resolve_import_filename(relative_path, asset_path_or_package)
	// ================================================================
	Lua.set_function("resolve_import_filename", [&Session](
		const std::string& RelativePath,
		const std::string& AssetOrPackagePath,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		FString FRel = NeoLuaStr::ToFString(RelativePath);
		FString FOuter = NeoLuaStr::ToFString(AssetOrPackagePath);

		FString Resolved = UAssetImportData::ResolveImportFilename(FStringView(*FRel), FStringView(*FOuter));

		Session.Log(FString::Printf(TEXT("[OK] resolve_import_filename(%s, %s) -> %s"),
			*FRel, *FOuter, *Resolved));
		return sol::make_object(LuaView, TCHAR_TO_UTF8(*Resolved));
	});

	// ================================================================
	// 6f. sanitize_import_filename(abs_path, asset_path_or_package)
	// ================================================================
	Lua.set_function("sanitize_import_filename", [&Session](
		const std::string& AbsPath,
		const std::string& AssetOrPackagePath,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		FString FAbs = NeoLuaStr::ToFString(AbsPath);
		FString FOuter = NeoLuaStr::ToFString(AssetOrPackagePath);

		FString Sanitized = UAssetImportData::SanitizeImportFilename(FAbs, FOuter);

		Session.Log(FString::Printf(TEXT("[OK] sanitize_import_filename(%s, %s) -> %s"),
			*FAbs, *FOuter, *Sanitized));
		return sol::make_object(LuaView, TCHAR_TO_UTF8(*Sanitized));
	});

	// ================================================================
	// 7. import_texture(source_path, dest_path, opts?)
	// ================================================================
	Lua.set_function("import_texture", [&Session](
		const std::string& SourcePath,
		const std::string& DestPath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FSrc = NeoLuaStr::ToFString(SourcePath);
		FString FDest = NeoLuaStr::ToFString(DestPath);

		if (!FPaths::FileExists(FPaths::ConvertRelativePathToFull(FSrc)))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] import_texture -> source file not found: %s. Retry with an absolute disk path or list_files() the parent first."), *FSrc));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		FString DestName;
		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			sol::optional<std::string> NameOpt = Opts.get<sol::optional<std::string>>("name");
			if (NameOpt.has_value()) DestName = NeoLuaStr::ToFStringOpt(NameOpt);
		}

		UAssetImportTask* Task = CreateImportTask(FSrc, FDest, DestName, true, true, true);

		TArray<FString> ImportedPaths;
		bool bSuccess = ExecuteImportTask(Task, ImportedPaths);

		// Apply texture properties (srgb, compression, lod_group, max_texture_size, mip_gen_settings)
		// and any `properties={...}` reflection passthrough.
		if (bSuccess && OptsOpt.has_value())
		{
			ApplyTextureOptions(Task->GetObjects(), OptsOpt.value(), Session);
		}

		Session.Log(FString::Printf(TEXT("[%s] import_texture -> %d asset(s) from %s"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"), ImportedPaths.Num(), *FPaths::GetCleanFilename(FSrc)));

		return MakeImportResult(LuaView, bSuccess, ImportedPaths);
	});

	// ================================================================
	// 8. import_mesh(source_path, dest_path, opts?)
	// ================================================================
	Lua.set_function("import_mesh", [&Session](
		const std::string& SourcePath,
		const std::string& DestPath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FSrc = NeoLuaStr::ToFString(SourcePath);
		FString FDest = NeoLuaStr::ToFString(DestPath);

		if (!FPaths::FileExists(FPaths::ConvertRelativePathToFull(FSrc)))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] import_mesh -> source file not found: %s. Retry with an absolute disk path or list_files() the parent first."), *FSrc));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		FString DestName;
		bool bSave = true;
		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			sol::optional<std::string> NameOpt = Opts.get<sol::optional<std::string>>("name");
			if (NameOpt.has_value()) DestName = NeoLuaStr::ToFStringOpt(NameOpt);
			if (Opts.get<sol::optional<bool>>("save").has_value()) bSave = Opts.get<bool>("save");
		}

		// Validate mesh aliases + resolve the importer before any engine object is created.
		FMeshImportRouting Routing;
		FString RouteError;
		if (!PrepareMeshImport(FSrc, OptsOpt, Routing, RouteError))
		{
			return MakeRefusal(LuaView, Session, TEXT("import_mesh"), RouteError);
		}
		if (!Routing.Note.IsEmpty())
		{
			Session.Log(FString::Printf(TEXT("[WARN] import_mesh -> %s"), *Routing.Note));
		}

		TArray<FString> ImportedPaths;
		bool bSuccess = false;

		using NSAIInterchange::EImporterRoute;
		if (Routing.Route == EImporterRoute::Interchange && Routing.bHasOpts)
		{
			// Direct Interchange pipeline: rotation, skeleton binding, force-skeletal and the
			// validated mesh aliases are applied on our UInterchangeGenericAssetsPipeline.
			bSuccess = ExecuteInterchangeImport(FSrc, FDest, DestName, bSave, &OptsOpt.value(), Routing.Options, ImportedPaths, Session);
		}
		else if (Routing.Route == EImporterRoute::Interchange)
		{
			// Non-FBX with no opts — use default Interchange (no UFbxImportUI to confuse it)
			UAssetImportTask* Task = CreateImportTask(FSrc, FDest, DestName, true, true, bSave);
			bSuccess = ExecuteImportTask(Task, ImportedPaths);
		}
		else
		{
			// FBX — UFbxImportUI options through AssetTools ('auto') or forced UFbxFactory ('legacy')
			UAssetImportTask* Task = CreateImportTask(FSrc, FDest, DestName, true, true, bSave);
			if (OptsOpt.has_value())
			{
				ConfigureFbxOptions(Task, OptsOpt.value(), Session);
			}
			if (Routing.Route == EImporterRoute::Legacy)
			{
				ForceLegacyFbxFactory(Task, Routing.Options, Session);
			}
			bSuccess = ExecuteImportTask(Task, ImportedPaths);
		}

		Session.Log(FString::Printf(TEXT("[%s] import_mesh -> %d asset(s) from %s (importer=%s)"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"), ImportedPaths.Num(), *FPaths::GetCleanFilename(FSrc),
			NSAIInterchange::ImporterToString(Routing.Route)));

		sol::table Result = MakeImportResult(LuaView, bSuccess, ImportedPaths);
		DecorateMeshResult(Result, LuaView, ImportedPaths, Routing.Route, Routing.Note);
		return Result;
	});

	// ================================================================
	// 9. import_skeletal_mesh(source_path, dest_path, opts?)
	// ================================================================
	Lua.set_function("import_skeletal_mesh", [&Session](
		const std::string& SourcePath,
		const std::string& DestPath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FSrc = NeoLuaStr::ToFString(SourcePath);
		FString FDest = NeoLuaStr::ToFString(DestPath);

		if (!FPaths::FileExists(FPaths::ConvertRelativePathToFull(FSrc)))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] import_skeletal_mesh -> source file not found: %s. Retry with an absolute disk path or list_files() the parent first."), *FSrc));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		FString DestName;
		bool bSave = true;
		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			sol::optional<std::string> NameOpt = Opts.get<sol::optional<std::string>>("name");
			if (NameOpt.has_value()) DestName = NeoLuaStr::ToFStringOpt(NameOpt);
			if (Opts.get<sol::optional<bool>>("save").has_value()) bSave = Opts.get<bool>("save");
		}

		// Validate mesh aliases + resolve the importer before any engine object is created.
		FMeshImportRouting Routing;
		FString RouteError;
		if (!PrepareMeshImport(FSrc, OptsOpt, Routing, RouteError))
		{
			return MakeRefusal(LuaView, Session, TEXT("import_skeletal_mesh"), RouteError);
		}
		if (!Routing.Note.IsEmpty())
		{
			Session.Log(FString::Printf(TEXT("[WARN] import_skeletal_mesh -> %s"), *Routing.Note));
		}

		TArray<FString> ImportedPaths;
		bool bSuccess = false;

		using NSAIInterchange::EImporterRoute;
		if (Routing.Route == EImporterRoute::Interchange)
		{
			// Interchange with force-skeletal: copy user opts into a temp table with type="skeletal".
			sol::state_view TempLua(S);
			sol::table ForcedOpts = TempLua.create_table();
			ForcedOpts["type"] = "skeletal";
			if (OptsOpt.has_value())
			{
				// Copy user opts, ensuring type is skeletal
				for (const auto& Pair : OptsOpt.value())
				{
					if (Pair.first.is<std::string>())
					{
						std::string Key = Pair.first.as<std::string>();
						if (Key != "type") // Don't override our force
							ForcedOpts[Key] = Pair.second;
					}
				}
			}
			bSuccess = ExecuteInterchangeImport(FSrc, FDest, DestName, bSave, &ForcedOpts, Routing.Options, ImportedPaths, Session);
		}
		else
		{
			// FBX — UFbxImportUI path ('auto') or forced UFbxFactory ('legacy'), skeletal type forced
			UAssetImportTask* Task = CreateImportTask(FSrc, FDest, DestName, true, true, bSave);
			if (OptsOpt.has_value())
			{
				ConfigureFbxOptions(Task, OptsOpt.value(), Session);
			}
			// Ensure skeletal is forced — ConfigureFbxOptions may or may not have created a UFbxImportUI
			UFbxImportUI* FbxUI = Cast<UFbxImportUI>(Task->Options);
			if (!FbxUI)
			{
				FbxUI = NewObject<UFbxImportUI>();
				FbxUI->bAutomatedImportShouldDetectType = false;
				Task->Options = FbxUI;
			}
			FbxUI->bImportAsSkeletal = true;
			FbxUI->SetMeshTypeToImport();
			if (Routing.Route == EImporterRoute::Legacy)
			{
				ForceLegacyFbxFactory(Task, Routing.Options, Session);
			}
			bSuccess = ExecuteImportTask(Task, ImportedPaths);
		}

		Session.Log(FString::Printf(TEXT("[%s] import_skeletal_mesh -> %d asset(s) from %s (importer=%s)"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"), ImportedPaths.Num(), *FPaths::GetCleanFilename(FSrc),
			NSAIInterchange::ImporterToString(Routing.Route)));

		sol::table Result = MakeImportResult(LuaView, bSuccess, ImportedPaths);
		DecorateMeshResult(Result, LuaView, ImportedPaths, Routing.Route, Routing.Note);
		return Result;
	});

	// ================================================================
	// 10. import_audio(source_path, dest_path, opts?)
	// ================================================================
	Lua.set_function("import_audio", [&Session](
		const std::string& SourcePath,
		const std::string& DestPath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FSrc = NeoLuaStr::ToFString(SourcePath);
		FString FDest = NeoLuaStr::ToFString(DestPath);

		if (!FPaths::FileExists(FPaths::ConvertRelativePathToFull(FSrc)))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] import_audio -> source file not found: %s. Retry with an absolute disk path or list_files() the parent first."), *FSrc));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		FString DestName;
		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			sol::optional<std::string> NameOpt = Opts.get<sol::optional<std::string>>("name");
			if (NameOpt.has_value()) DestName = NeoLuaStr::ToFStringOpt(NameOpt);
		}

		UAssetImportTask* Task = CreateImportTask(FSrc, FDest, DestName, true, true, true);

		TArray<FString> ImportedPaths;
		bool bSuccess = ExecuteImportTask(Task, ImportedPaths);

		Session.Log(FString::Printf(TEXT("[%s] import_audio -> %d asset(s) from %s"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"), ImportedPaths.Num(), *FPaths::GetCleanFilename(FSrc)));

		return MakeImportResult(LuaView, bSuccess, ImportedPaths);
	});

	// ================================================================
	// 11. import_with_options(source_path, dest_path, factory_class, options_object_path)
	// ================================================================
	Lua.set_function("import_with_options", [&Session](
		const std::string& SourcePath,
		const std::string& DestPath,
		const std::string& FactoryClassName,
		const std::string& OptionsObjectPath,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FSrc = NeoLuaStr::ToFString(SourcePath);
		FString FDest = NeoLuaStr::ToFString(DestPath);
		FString FFactoryClass = NeoLuaStr::ToFString(FactoryClassName);
		FString FOptionsPath = NeoLuaStr::ToFString(OptionsObjectPath);

		if (!FPaths::FileExists(FPaths::ConvertRelativePathToFull(FSrc)))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] import_with_options -> source file not found: %s. Retry with an absolute disk path or list_files() the parent first."), *FSrc));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		UAssetImportTask* Task = CreateImportTask(FSrc, FDest, TEXT(""), true, true, true);

		// Resolve the factory class
		UClass* FactoryClass = FindObject<UClass>(nullptr, *FFactoryClass);
		if (!FactoryClass)
		{
			// Try with /Script/UnrealEd. prefix
			FactoryClass = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/UnrealEd.%s"), *FFactoryClass));
		}
		if (!FactoryClass)
		{
			// Try FindFirstObject as last resort
			FactoryClass = FindFirstObject<UClass>(*FFactoryClass, EFindFirstObjectOptions::NativeFirst);
		}

		if (FactoryClass)
		{
			if (!FactoryClass->IsChildOf(UFactory::StaticClass()))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_with_options -> factory class is not a UFactory subclass: %s. Pass a concrete subclass such as FbxFactory, TextureFactory, SoundFactory, or inspect class_methods('UFactory') for options."), *FFactoryClass));
				sol::table R = LuaView.create_table();
				R["success"] = false;
				R["imported_assets"] = LuaView.create_table();
				return R;
			}
			if (FactoryClass->HasAnyClassFlags(CLASS_Abstract))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_with_options -> factory class is abstract: %s. Pass a concrete subclass such as FbxFactory, TextureFactory, SoundFactory, or inspect class_methods('UFactory') for options."), *FFactoryClass));
				sol::table R = LuaView.create_table();
				R["success"] = false;
				R["imported_assets"] = LuaView.create_table();
				return R;
			}
			UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass);
			if (Factory)
			{
				Task->Factory = Factory;
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_with_options -> could not instantiate factory: %s. Confirm the class is not editor-only or native-only; inspect class_methods/class_properties for a valid alternative."), *FFactoryClass));
				sol::table R = LuaView.create_table();
				R["success"] = false;
				R["imported_assets"] = LuaView.create_table();
				return R;
			}
		}
		else
		{
			Session.Log(FString::Printf(TEXT("[FAIL] import_with_options -> factory class not found: %s. Retry with a full class path such as /Script/UnrealEd.FbxFactory, or use class_properties()/find_assets() to discover a valid factory."), *FFactoryClass));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		// Resolve the options UObject — if a path was provided but it doesn't resolve,
		// fail rather than silently falling back to factory defaults. Empty string is
		// the documented way to request defaults.
		if (!FOptionsPath.IsEmpty())
		{
			UObject* OptionsObj = NeoLuaAsset::Resolve<UObject>(FOptionsPath);
			if (OptionsObj)
			{
				Task->Options = OptionsObj;
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_with_options -> options object not found: %s. Pass a valid /Game/... options asset path, or an empty string to use factory defaults."), *FOptionsPath));
				sol::table R = LuaView.create_table();
				R["success"] = false;
				R["imported_assets"] = LuaView.create_table();
				return R;
			}
		}

		TArray<FString> ImportedPaths;
		bool bSuccess = ExecuteImportTask(Task, ImportedPaths);

		Session.Log(FString::Printf(TEXT("[%s] import_with_options -> %d asset(s) from %s (factory: %s)"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"),
			ImportedPaths.Num(),
			*FPaths::GetCleanFilename(FSrc),
			*FFactoryClass));

		return MakeImportResult(LuaView, bSuccess, ImportedPaths);
	});

	// ================================================================
	// 12. export_asset(asset_path, file_path, opts?)
	// ================================================================
	Lua.set_function("export_asset", [&Session](
		const std::string& AssetPath,
		const std::string& FilePath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FAssetPath = NeoLuaStr::ToFString(AssetPath);
		FString FFilePath = NeoLuaStr::ToFString(FilePath);

		UObject* Asset = NeoLuaAsset::Resolve<UObject>(FAssetPath);
		if (!Asset)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] export_asset -> could not load asset: %s. Pass a /Game object path (e.g. /Game/Textures/Foo.Foo) and verify with find_assets() first."), *FAssetPath));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			return R;
		}

		bool bSelectedOnly = false;
		bool bReplace = true;

		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			if (Opts.get<sol::optional<bool>>("selected_only").has_value()) bSelectedOnly = Opts.get<bool>("selected_only");
			if (Opts.get<sol::optional<bool>>("replace").has_value()) bReplace = Opts.get<bool>("replace");
		}

		const FString FullExportPath = FPaths::ConvertRelativePathToFull(FFilePath);

		// Path sandbox: reject writes outside the plugin's allowed roots (project dir,
		// user temp dir). Matches the same policy enforced by write_file/copy_file in
		// LuaBinding_ReadFile.cpp so agents can't write arbitrary system locations.
		if (!NeoLuaPath::IsWritePathAllowed(FullExportPath))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] export_asset -> output path is outside allowed write roots: %s. Retry with a path under project_dir() (e.g. '<project>/Saved/Exports/out.ext') or the user temp dir."), *FullExportPath));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			sol::table Errors = LuaView.create_table();
			Errors[1] = TCHAR_TO_UTF8(*FString::Printf(TEXT("path denied: %s"), *FullExportPath));
			R["errors"] = Errors;
			return R;
		}

		UAssetExportTask* ExportTask = NewObject<UAssetExportTask>();
		ExportTask->Object = Asset;
		ExportTask->Filename = FullExportPath;
		ExportTask->bSelected = bSelectedOnly;
		ExportTask->bReplaceIdentical = bReplace;
		ExportTask->bPrompt = false;
		ExportTask->bAutomated = true;
		ExportTask->bUseFileArchive = false;
		ExportTask->bWriteEmptyFiles = false;

		bool bSuccess = UExporter::RunAssetExportTask(ExportTask);

		sol::table Result = LuaView.create_table();
		Result["success"] = bSuccess;

		if (ExportTask->Errors.Num() > 0)
		{
			sol::table ErrorsTable = LuaView.create_table();
			for (int32 i = 0; i < ExportTask->Errors.Num(); i++)
			{
				ErrorsTable[i + 1] = TCHAR_TO_UTF8(*ExportTask->Errors[i]);
			}
			Result["errors"] = ErrorsTable;
		}

		Session.Log(FString::Printf(TEXT("[%s] export_asset -> %s to %s"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"),
			*Asset->GetName(),
			*FPaths::GetCleanFilename(FFilePath)));

		return Result;
	});

	// ================================================================
	// 13. reimport_assets(asset_paths)
	// ================================================================
	Lua.set_function("reimport_assets", [&Session](
		sol::table AssetPathsArray,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		TArray<UObject*> Objects;
		TArray<FString> Paths;
		for (const auto& Pair : AssetPathsArray)
		{
			sol::optional<std::string> PathOpt = Pair.second.as<sol::optional<std::string>>();
			if (!PathOpt.has_value()) continue;

			FString FPath = NeoLuaStr::ToFStringOpt(PathOpt);
			UObject* Asset = NeoLuaAsset::Resolve<UObject>(FPath);
			if (Asset)
			{
				Objects.Add(Asset);
				Paths.Add(FPath);
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[WARN] reimport_assets -> could not load asset (skipped): %s. Use /Game object paths and verify with find_assets() first."), *FPath));
			}
		}

		if (Objects.Num() == 0)
		{
			Session.Log(TEXT("[FAIL] reimport_assets -> no valid assets to reimport. Pass an array of /Game object paths (e.g. { '/Game/Meshes/Cube.Cube' }) and verify each with can_reimport() first."));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["count"] = 0;
			return R;
		}

		bool bSuccess = FReimportManager::Instance()->ReimportMultiple(
			Objects,
			/*bAskForNewFileIfMissing=*/ false,
			/*bShowNotification=*/ true,
			/*PreferredReimportFile=*/ TEXT(""),
			/*SpecifiedReimportHandler=*/ nullptr,
			/*SourceFileIndex=*/ INDEX_NONE,
			/*bForceNewFile=*/ false,
			/*bAutomated=*/ true
		);

		sol::table Result = LuaView.create_table();
		Result["success"] = bSuccess;
		Result["count"] = Objects.Num();

		Session.Log(FString::Printf(TEXT("[%s] reimport_assets -> %d asset(s)"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"), Objects.Num()));

		return Result;
	});

	// ================================================================
	// 14. import_scene(source_path, dest_path, opts?)
	// ================================================================
	Lua.set_function("import_scene", [&Session](
		const std::string& SourcePath,
		const std::string& DestPath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		FString FSrc = NeoLuaStr::ToFString(SourcePath);
		FString FDest = NeoLuaStr::ToFString(DestPath);

		FString FullPath = FPaths::ConvertRelativePathToFull(FSrc);
		if (!FPaths::FileExists(FullPath))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] import_scene -> source file not found: %s. Retry with an absolute disk path or list_files() the parent first."), *FSrc));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			R["imported_assets"] = LuaView.create_table();
			return R;
		}

		UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();

		UInterchangeSourceData* SourceData = NewObject<UInterchangeSourceData>();
		SourceData->SetFilename(FullPath);

		// Create the pipeline
		UInterchangeGenericAssetsPipeline* Pipeline = NewObject<UInterchangeGenericAssetsPipeline>();

		bool bSave = true;
		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();

			// Rotation offset
			sol::optional<sol::table> RotOpt = Opts.get<sol::optional<sol::table>>("rotation");
			if (RotOpt.has_value())
			{
				sol::table RT = RotOpt.value();
				Pipeline->ImportOffsetRotation = FRotator(
					RT.get_or("pitch", 0.0),
					RT.get_or("yaw", 0.0),
					RT.get_or("roll", 0.0));
			}

			// Translation offset
			sol::optional<sol::table> TransOpt = Opts.get<sol::optional<sol::table>>("translation");
			if (TransOpt.has_value())
			{
				sol::table TT = TransOpt.value();
				Pipeline->ImportOffsetTranslation = FVector(
					TT.get_or("x", 0.0),
					TT.get_or("y", 0.0),
					TT.get_or("z", 0.0));
			}

			// Uniform scale
			sol::object ScaleObj = Opts["scale"];
			if (ScaleObj.is<double>() || ScaleObj.is<int>())
			{
				Pipeline->ImportOffsetUniformScale = ScaleObj.is<double>()
					? static_cast<float>(ScaleObj.as<double>())
					: static_cast<float>(ScaleObj.as<int>());
			}
			else if (ScaleObj.is<sol::table>())
			{
				Pipeline->ImportOffsetUniformScale = static_cast<float>(ScaleObj.as<sol::table>().get_or("x", 1.0));
			}

			if (Opts.get<sol::optional<bool>>("save").has_value()) bSave = Opts.get<bool>("save");

			// Reflection passthrough for pipeline sub-objects. Warnings suppressed
			// (same rationale as ExecuteInterchangeImport's properties block).
			sol::optional<sol::table> PropsTable = Opts.get<sol::optional<sol::table>>("properties");
			if (PropsTable.has_value())
			{
				const sol::table& P = PropsTable.value();
				FString Err;
				NeoLuaProperty::ApplyTable(Pipeline, P, Err, /*OutWarnings=*/nullptr);
				if (Pipeline->MeshPipeline)
					NeoLuaProperty::ApplyTable(Pipeline->MeshPipeline, P, Err, nullptr);
				if (Pipeline->CommonMeshesProperties)
					NeoLuaProperty::ApplyTable(Pipeline->CommonMeshesProperties, P, Err, nullptr);
				if (Pipeline->CommonSkeletalMeshesAndAnimationsProperties)
					NeoLuaProperty::ApplyTable(Pipeline->CommonSkeletalMeshesAndAnimationsProperties, P, Err, nullptr);
				if (!Err.IsEmpty())
				{
					Session.Log(FString::Printf(TEXT("[WARN] import_scene pipeline properties -> %s"), *Err));
				}
			}
		}

		FImportAssetParameters ImportParams;
		ImportParams.bIsAutomated = true;
		ImportParams.bReplaceExisting = OptsOpt.has_value() ? OptsOpt.value().get_or("replace", true) : true;
		ImportParams.OverridePipelines.Add(FSoftObjectPath(Pipeline));

		// Use ImportSceneAsync so we can harvest imported objects. The synchronous
		// ImportScene returns only bool, discarding the asset/scene result refs.
		using namespace UE::Interchange;
		TTuple<FAssetImportResultRef, FSceneImportResultRef> Results = Manager.ImportSceneAsync(FDest, SourceData, ImportParams);
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		Results.Get<0>()->WaitUntilDone(true);
		Results.Get<1>()->WaitUntilDone(true);
#else
		// Pre-5.7: WaitUntilDone took no arguments (always blocking).
		Results.Get<0>()->WaitUntilDone();
		Results.Get<1>()->WaitUntilDone();
#endif
		const bool bSuccess = Results.Get<0>()->IsValid() && Results.Get<1>()->IsValid();

		sol::table Result = LuaView.create_table();
		Result["success"] = bSuccess;

		sol::table ImportedAssetsTable = LuaView.create_table();
		TArray<UObject*> ImportedObjects = Results.Get<0>()->GetImportedObjects();
		TArray<UObject*> SceneObjects = Results.Get<1>()->GetImportedObjects();
		ImportedObjects.Append(SceneObjects);

		TArray<UPackage*> Packages;
		int32 Idx = 1;
		for (UObject* Obj : ImportedObjects)
		{
			if (!Obj) continue;
			ImportedAssetsTable[Idx++] = TCHAR_TO_UTF8(*Obj->GetPathName());
			Packages.AddUnique(Obj->GetOutermost());
		}
		Result["imported_assets"] = ImportedAssetsTable;

		if (bSave && Packages.Num() > 0)
		{
			bool bCanSave = true;
			for (UPackage* Package : Packages)
			{
				bCanSave &= Session.EnsurePackageEditable(
					Package,
					TEXT("interchange scene save"),
					/*bForceRefresh=*/true);
			}
			const bool bSaved = bCanSave &&
				UEditorLoadingAndSavingUtils::SavePackages(Packages, /*bOnlyDirty=*/true);
			Result["success"] = bSuccess && bSaved;
		}

		Session.Log(FString::Printf(TEXT("[%s] import_scene -> %d asset(s) from %s"),
			bSuccess ? TEXT("OK") : TEXT("FAIL"), ImportedObjects.Num(), *FPaths::GetCleanFilename(FSrc)));

		return Result;
	});

	// ================================================================
	// 15. update_reimport_path(asset_path, source_file_path)
	// ================================================================
	Lua.set_function("update_reimport_path", [&Session](
		const std::string& AssetPath,
		const std::string& SourceFilePath,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		FString FAssetPath = NeoLuaStr::ToFString(AssetPath);
		FString FSourcePath = FPaths::ConvertRelativePathToFull(NeoLuaStr::ToFString(SourceFilePath));

		UObject* Asset = NeoLuaAsset::Resolve<UObject>(FAssetPath);
		if (!Asset)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] update_reimport_path -> could not load asset: %s. Pass a /Game object path (e.g. /Game/Meshes/Cube.Cube) and verify with find_assets() first."), *FAssetPath));
			sol::table R = LuaView.create_table();
			R["success"] = false;
			return R;
		}

		TArray<FString> NewPaths;
		NewPaths.Add(FSourcePath);
		FReimportManager::Instance()->UpdateReimportPaths(Asset, NewPaths);

		sol::table Result = LuaView.create_table();
		Result["success"] = true;

		Session.Log(FString::Printf(TEXT("[OK] update_reimport_path -> %s -> %s"),
			*Asset->GetName(), *FPaths::GetCleanFilename(FSourcePath)));

		return Result;
	});

	// ================================================================
	// 16. can_reimport(asset_path)
	// ================================================================
	Lua.set_function("can_reimport", [&Session](
		const std::string& AssetPath,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		FString FPath = NeoLuaStr::ToFString(AssetPath);

		UObject* Asset = NeoLuaAsset::Resolve<UObject>(FPath);
		if (!Asset)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] can_reimport -> could not load asset: %s. Pass a /Game object path (e.g. /Game/Meshes/Cube.Cube) and verify with find_assets() first."), *FPath));
			sol::table R = LuaView.create_table();
			R["can_reimport"] = false;
			return R;
		}

		TArray<FString> SourceFilenames;
		bool bCanReimport = FReimportManager::Instance()->CanReimport(Asset, &SourceFilenames);

		sol::table Result = LuaView.create_table();
		Result["can_reimport"] = bCanReimport;

		sol::table FilesTable = LuaView.create_table();
		for (int32 i = 0; i < SourceFilenames.Num(); i++)
		{
			FilesTable[i + 1] = TCHAR_TO_UTF8(*SourceFilenames[i]);
		}
		Result["source_files"] = FilesTable;

		Session.Log(FString::Printf(TEXT("[OK] can_reimport(\"%s\") -> %s (%d source file(s))"),
			*Asset->GetName(), bCanReimport ? TEXT("true") : TEXT("false"), SourceFilenames.Num()));

		return Result;
	});
}

namespace NSAIInterchangeExtension
{
	const TArray<FLuaFunctionDoc>& GetInterchangeLuaDocs()
	{
		return AssetImportDocs;
	}

	void BindInterchangeLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindAssetImport(Lua, Session);
		if (FModuleManager::Get().IsModuleLoaded(TEXT("InterchangeImport")))
		{
			BindInterchangePlanLua(Lua, Session);
		}
	}
}


#endif
