#ifndef WITH_NSAI_PAPER2D_INTEGRATION
#define WITH_NSAI_PAPER2D_INTEGRATION 0
#endif
#if WITH_NSAI_PAPER2D_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaStr.h"
#include "LuaPaper2DGeom.h"
#include "Tools/NeoStackToolUtils.h"

#include "PaperSprite.h"
#include "PaperFlipbook.h"
#include "PaperSpriteAtlas.h"
#include "PaperTerrainMaterial.h"
#include "SpriteEditorOnlyTypes.h"
#include "PaperFlipbookHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/EngineTypes.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureDefines.h"
#include "Interface_CollisionDataProviderCore.h"
#include "Materials/MaterialInterface.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// ============================================================================
// Paper Sprite Enrichment
// ============================================================================

static TArray<FLuaFunctionDoc> PaperSpriteDocs = {
	{ TEXT("slice_sprite_sheet(texture_path)"),
	  TEXT("Auto-detect sprite regions in a texture via UPaperSprite::ExtractRectsFromTexture."),
	  TEXT("array of {index, x, y, width, height}") },
	{ TEXT("auto_flipbooks({sprite_paths})"),
	  TEXT("Group PaperSprite assets into named flipbook groups via FPaperFlipbookHelpers::ExtractFlipbooksFromSprites."),
	  TEXT("array of {name, sprites[], count}") },
	{ TEXT("open_asset(\"/Game/MyPaperSprite\")"),
	  TEXT("PaperSprite enrichment — info/list/add/remove/configure/rebuild, coordinate conversions, baked/material/socket queries, collision tri-mesh, geometry builders."),
	  TEXT("asset handle (call :help() for the full verb table)") },
	{ TEXT("open_asset(\"/Game/MyFlipbook\")"),
	  TEXT("PaperFlipbook enrichment — info/list(frames|sockets), frame add/remove/configure, sprite-at-time/frame, socket lookups, cache invalidation."),
	  TEXT("asset handle") },
	{ TEXT("open_asset(\"/Game/MyAtlas\")"),
	  TEXT("PaperSpriteAtlas enrichment — info, list(slots|textures). Properties (MaxWidth, Padding, bRebuildAtlas, ...) via atlas:set."),
	  TEXT("asset handle") },
	{ TEXT("open_asset(\"/Game/MyTerrainMat\")"),
	  TEXT("PaperTerrainMaterial enrichment — rule add/remove/configure/list with body sprites, angles, description."),
	  TEXT("asset handle") },
};

// ----------------------------------------------------------------------------
// Shared helpers
// ----------------------------------------------------------------------------

namespace
{
	// Uniform stale-handle failure message that tells the caller how to recover.
	// Centralising the text keeps every call site aligned.
	FORCEINLINE void LogStale(FLuaSessionData& Session, const TCHAR* Verb)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> asset handle is stale. Reopen it with open_asset(path)."), Verb));
	}

	// {x, y, z} from FVector.
	sol::table MakeVector3Table(sol::state_view Lua, const FVector& V)
	{
		sol::table T = Lua.create_table();
		T["x"] = V.X;
		T["y"] = V.Y;
		T["z"] = V.Z;
		return T;
	}

	// {x, y} from FVector2D.
	sol::table MakeVector2Table(sol::state_view Lua, const FVector2D& V)
	{
		sol::table T = Lua.create_table();
		T["x"] = V.X;
		T["y"] = V.Y;
		return T;
	}

	// {pitch, yaw, roll} from FRotator.
	sol::table MakeRotatorTable(sol::state_view Lua, const FRotator& R)
	{
		sol::table T = Lua.create_table();
		T["pitch"] = R.Pitch;
		T["yaw"] = R.Yaw;
		T["roll"] = R.Roll;
		return T;
	}

	// {location, rotation, scale} from FTransform.
	sol::table MakeTransformTable(sol::state_view Lua, const FTransform& Xf)
	{
		sol::table T = Lua.create_table();
		T["location"] = MakeVector3Table(Lua, Xf.GetTranslation());
		T["rotation"] = MakeRotatorTable(Lua, Xf.Rotator());
		T["scale"] = MakeVector3Table(Lua, Xf.GetScale3D());
		return T;
	}

	// Read a {x, y} (or sequence) point table from Lua.
	FVector2D ReadPoint2D(const sol::table& P)
	{
		return FVector2D(
			P.get_or("x", P.get_or(1, 0.0)),
			P.get_or("y", P.get_or(2, 0.0))
		);
	}

	// Read a {x, y, z} (or sequence) point table from Lua.
	FVector ReadPoint3D(const sol::table& P)
	{
		return FVector(
			P.get_or("x", P.get_or(1, 0.0)),
			P.get_or("y", P.get_or(2, 0.0)),
			P.get_or("z", P.get_or(3, 0.0))
		);
	}

	// Canonical ESpritePivotMode name table — order must match enum declaration in
	// SpriteEditorOnlyTypes.h (Top_Left..Custom).
	static const TCHAR* GPivotModeNames[] = {
		TEXT("Top_Left"), TEXT("Top_Center"), TEXT("Top_Right"),
		TEXT("Center_Left"), TEXT("Center_Center"), TEXT("Center_Right"),
		TEXT("Bottom_Left"), TEXT("Bottom_Center"), TEXT("Bottom_Right"),
		TEXT("Custom")
	};

	// Parse a string into ESpritePivotMode::Type (case-insensitive). Returns true on success.
	bool ParsePivotMode(const FString& In, ESpritePivotMode::Type& Out)
	{
		for (int32 i = 0; i < UE_ARRAY_COUNT(GPivotModeNames); ++i)
		{
			if (In.Equals(GPivotModeNames[i], ESearchCase::IgnoreCase))
			{
				Out = static_cast<ESpritePivotMode::Type>(i);
				return true;
			}
		}
		return false;
	}

	// UEnum reflection → string name, falling back to the integer value if the enum
	// is not registered (e.g. in non-editor builds that strip reflection data).
	template <typename EnumT>
	FString EnumValueName(EnumT Value)
	{
		if (UEnum* E = StaticEnum<EnumT>())
		{
			return E->GetNameStringByValue(static_cast<int64>(Value));
		}
		return FString::FromInt(static_cast<int32>(Value));
	}

	// Resolve "collision" | "render" → the matching FSpriteGeometryCollection* on the sprite.
	// Uses reflection so the per-binding dependency on FSpriteGeometryCollection member access is explicit.
	FSpriteGeometryCollection* ResolveGeometryTarget(UPaperSprite* Sprite, const FString& Target)
	{
#if WITH_EDITORONLY_DATA
		const FName PropName =
			Target.Equals(TEXT("render"), ESearchCase::IgnoreCase) ? FName(TEXT("RenderGeometry"))
			: Target.Equals(TEXT("collision"), ESearchCase::IgnoreCase) ? FName(TEXT("CollisionGeometry"))
			: NAME_None;
		if (PropName.IsNone()) return nullptr;

		FProperty* Prop = Sprite->GetClass()->FindPropertyByName(PropName);
		if (!Prop) return nullptr;
		return Prop->ContainerPtrToValuePtr<FSpriteGeometryCollection>(Sprite);
#else
		return nullptr;
#endif
	}

	void RebuildGeometryTarget(UPaperSprite* Sprite, const FString& Target)
	{
#if WITH_EDITOR
		if (!Sprite)
		{
			return;
		}

		if (Target.Equals(TEXT("render"), ESearchCase::IgnoreCase))
		{
			Sprite->RebuildRenderData();
		}
		else if (Target.Equals(TEXT("collision"), ESearchCase::IgnoreCase))
		{
			Sprite->RebuildCollisionData();
		}
#endif
	}
}

static void BindPaperSprite(sol::state& Lua, FLuaSessionData& Session)
{
	// ==================================================================
	// _enrich_paper_sprite  (called by open_asset for UPaperSprite)
	// ==================================================================
	Lua.set_function("_enrich_paper_sprite", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);
		UPaperSprite* SpriteRaw = NeoLuaAsset::Resolve<UPaperSprite>(FPath);
		if (!SpriteRaw) return;

		// GC-safe weak capture; mirrors LuaBinding_OpenAsset.cpp:561-562.
		TWeakObjectPtr<UPaperSprite> WeakSprite(SpriteRaw);

		AssetObj["_help_text"] =
			"PaperSprite enrichment:\n"
			"\n"
			"info() -> structured summary (source_texture, source_uv, source_dimension,\n"
			"  pixels_per_unit, pivot_mode, pivot, collision_mode, sockets, materials,\n"
			"  trimming info, atlas_group, render_bounds, additional_textures,\n"
			"  collision/render geometry settings)\n"
			"\n"
			"Property reads/writes go through the generic reflection API:\n"
			"  sprite:get(\"PropertyName\")                         -> string value\n"
			"  sprite:set(\"PropertyName\", value)                  -> value may be string OR table\n"
			"Examples:\n"
			"  sprite:set(\"PivotMode\", \"Center_Center\")\n"
			"  sprite:set(\"PixelsPerUnrealUnit\", \"1.0\")\n"
			"  sprite:set(\"SpriteCollisionDomain\", \"Use3DPhysics\")\n"
			"  sprite:set(\"CollisionThickness\", \"10.0\")\n"
			"  sprite:set(\"SourceUV\", {x=0, y=0})                 -- table form for structs\n"
			"  sprite:set(\"SourceDimension\", {x=64, y=64})\n"
			"  sprite:set(\"SourceTexture\", \"/Game/Textures/T_Sprite\")\n"
			"  sprite:set(\"DefaultMaterial\", \"/Game/Mat\")\n"
			"  sprite:set(\"CollisionGeometry.GeometryType\", \"FullyCustom\")   -- dot-notation for nested structs\n"
			"  sprite:set(\"CollisionGeometry.AlphaThreshold\", \"0.1\")\n"
			"  sprite:set(\"RenderGeometry.GeometryType\", \"TightBoundingBox\")\n"
			"The engine's PostEditChangeProperty handles RebuildData() automatically.\n"
			"\n"
			"list(type):\n"
			"  list(\"sockets\")           -> {name, location, rotation, scale}\n"
			"  list(\"collision_shapes\")  -> {type, position, size, rotation, vertices}\n"
			"  list(\"render_shapes\")     -> {type, position, size, rotation, vertices}\n"
			"\n"
			"add(type, params):\n"
			"  add(\"socket\", {name=\"Muzzle\", location={x=10,y=5,z=0}, scale={x=1,y=1,z=1}})\n"
			"  add(\"collision_shape\", {type=\"box\", position={x=0,y=0}, size={w=64,h=64}})\n"
			"  add(\"collision_shape\", {type=\"circle\", position={x=32,y=32}, size={w=16,h=16}})\n"
			"  add(\"collision_shape\", {type=\"polygon\", vertices={{0,0},{64,0},{64,64},{0,64}}})\n"
			"\n"
			"remove(type, id):\n"
			"  remove(\"socket\", \"Muzzle\")        -> remove socket by name\n"
			"  remove(\"collision_shape\", 1)       -> remove shape by 1-based index\n"
			"\n"
			"configure(\"socket\", \"Name\", {location=, rotation=, scale=, name=})  -> mutate existing socket\n"
			"\n"
			"rebuild()                -> rebuild collision + render data\n"
			"rebuild_collision()      -> rebuild collision data only\n"
			"rebuild_render()         -> rebuild render data only\n"
			"extract_region(x,y)      -> auto-detect source region from texture point\n"
			"find_texture_bounds(alpha_threshold?) -> find tightest bounds in source region\n"
			"find_contours(opts?)     -> find contour outlines from texture alpha\n"
			"get_render_bounds()      -> get render bounding box\n"
			"\n"
			"Atomic setters — edit + (optional) rebuild in one call, bypassing\n"
			"the separate sprite:set(...)+rebuild() dance:\n"
			"  initialize({texture=, fill_from_texture=, offset=, dimension=,\n"
			"              pixels_per_unit=, default_material=, alternate_material=,\n"
			"              additional_textures={}, rebuild=true})\n"
			"  set_trim(is_trimmed, {x=,y=}, {x=,y=}, rebuild?=true)\n"
			"  set_rotated(is_rotated, rebuild?=true)\n"
			"  set_pivot_mode(\"Center_Center\"|...|\"Custom\", custom_pivot?={x=,y=}, rebuild?=true)\n"
			"  find_socket(\"Name\")                    -> {location, rotation, scale} or nil\n"
			"\n"
			"Coordinate conversions (WITH_EDITOR). Pass {x=,y=} for 2D or {x=,y=,z=}\n"
			"for 3D — the return matches the input dimensionality:\n"
			"  convert_texture_to_pivot({x=,y=[,z=]}) / convert_pivot_to_texture({x=,y=[,z=]})\n"
			"  convert_texture_to_world({x=,y=})      / convert_world_to_texture({x=,y=,z=})\n"
			"  convert_world_delta_to_texture({x=,y=,z=}, ignore_rotation?)\n"
			"  get_pivot_to_world() -> {location, rotation, scale}\n"
			"  get_raw_pivot_position() -> {x,y}\n"
			"\n"
			"Rescale / texture metadata:\n"
			"  need_rescale()                 -> true if source texture size changed\n"
			"  rescale(\"/Game/T_NewSource\") -> rescale geometry for new source texture\n"
			"  get_baked_texture()            -> path of the baked (atlased/raw) render texture\n"
			"  get_baked_additional_textures()-> array of additional baked texture paths\n"
			"  get_material(index)            -> default (0) or alternate (1) material path\n"
			"  query_sockets()                -> socket descriptions via engine query API\n"
			"\n"
			"Collision data provider:\n"
			"  contains_physics_tri_mesh_data(use_all_tri_data?) -> bool\n"
			"  get_physics_tri_mesh_data(use_all_tri_data?)      ->\n"
			"    {vertices, indices, material_indices, uvs, flip_normals,\n"
			"     deformable_mesh, fast_cook, disable_active_edge_precompute}\n"
			"\n"
			"Geometry helpers (target = \"collision\"|\"render\"):\n"
			"  build_geometry_from_contours(target)                     -> rebuild target from texture contours\n"
			"  create_polygon_from_bounding_box(target, tight_bounds?)  -> build a bounding-box polygon for target\n"
			"  clear_geometry(target)                                   -> empty the target collection\n"
			"  condition_geometry(target)                               -> normalise (polys↔boxes)\n"
			"  triangulate_geometry(target, include_boxes?=true)        -> flat array of {x,y} tri verts\n"
			"\n"
			"Note: UPROPERTY-only internals (BakedSourceUV, BakedSourceDimension,\n"
			"BakedSourceTexture, AlternateMaterialSplitIndex, BakedRenderData,\n"
			"PreviousAtlasGroup) are engine-managed caches and intentionally unexposed —\n"
			"mutating them directly would desync the baked geometry. The Slate atlas\n"
			"data interface (GetSlateAtlasData) is Slate-rendering internal and is\n"
			"also intentionally unexposed.\n";

		// ================================================================
		// info()
		// ================================================================
		AssetObj.set_function("info", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("info")); return sol::lua_nil; }

			sol::table Result = Lua.create_table();

#if WITH_EDITOR
			// Source texture
			UTexture2D* SrcTex = Sprite->GetSourceTexture();
			Result["source_texture"] = SrcTex ? TCHAR_TO_UTF8(*SrcTex->GetPathName()) : "None";

			// Source region
			Result["source_uv"] = MakeVector2Table(Lua, Sprite->GetSourceUV());
			Result["source_dimension"] = MakeVector2Table(Lua, Sprite->GetSourceSize());

			// Pivot
			FVector2D CustomPivot;
			ESpritePivotMode::Type PivotMode = Sprite->GetPivotMode(CustomPivot);
			Result["pivot_mode"] = (PivotMode >= 0 && PivotMode < UE_ARRAY_COUNT(GPivotModeNames))
				? TCHAR_TO_UTF8(GPivotModeNames[PivotMode])
				: "Unknown";
			Result["pivot"] = MakeVector2Table(Lua, Sprite->GetPivotPosition());
			Result["custom_pivot"] = MakeVector2Table(Lua, CustomPivot);

			// Reflection-backed editor-only fields that aren't exposed through
			// getters — expose them here so info() is a one-shot summary.
			if (FProperty* SnapProp = Sprite->GetClass()->FindPropertyByName(TEXT("bSnapPivotToPixelGrid")))
			{
				if (FBoolProperty* BoolProp = CastField<FBoolProperty>(SnapProp))
				{
					Result["snap_pivot_to_pixel_grid"] = BoolProp->GetPropertyValue_InContainer(Sprite);
				}
			}
			if (FProperty* STDimProp = Sprite->GetClass()->FindPropertyByName(TEXT("SourceTextureDimension")))
			{
				if (FStructProperty* StructProp = CastField<FStructProperty>(STDimProp))
				{
					if (FVector2D* Dim = StructProp->ContainerPtrToValuePtr<FVector2D>(Sprite))
					{
						Result["source_texture_dimension"] = MakeVector2Table(Lua, *Dim);
					}
				}
			}

			// Collision
			ESpriteCollisionMode::Type CollMode = Sprite->GetSpriteCollisionDomain();
			switch (CollMode)
			{
			case ESpriteCollisionMode::None:         Result["collision_mode"] = "None"; break;
			case ESpriteCollisionMode::Use2DPhysics: Result["collision_mode"] = "Use2DPhysics"; break;
			case ESpriteCollisionMode::Use3DPhysics: Result["collision_mode"] = "Use3DPhysics"; break;
			default:                                 Result["collision_mode"] = "Unknown"; break;
			}
			Result["collision_thickness"] = Sprite->GetCollisionThickness();

			// Trimming / rotation
			Result["is_trimmed"] = Sprite->IsTrimmedInSourceImage();
			Result["is_rotated"] = Sprite->IsRotatedInSourceImage();
			if (Sprite->IsTrimmedInSourceImage())
			{
				Result["trim_origin"] = MakeVector2Table(Lua, Sprite->GetOriginInSourceImageBeforeTrimming());
				Result["trim_dimension"] = MakeVector2Table(Lua, Sprite->GetSourceImageDimensionBeforeTrimming());
			}

			// Atlas group
			const UPaperSpriteAtlas* AtlasGrp = Sprite->GetAtlasGroup();
			Result["atlas_group"] = AtlasGrp ? TCHAR_TO_UTF8(*AtlasGrp->GetPathName()) : "None";
#endif

			// Pixels per unit
			Result["pixels_per_unit"] = Sprite->GetPixelsPerUnrealUnit();
			Result["unreal_units_per_pixel"] = Sprite->GetUnrealUnitsPerPixel();

			// Render bounds (via shared helper)
			Result["render_bounds"] = NeoLuaPaper2DGeom::MakeBoundsTable(Lua, Sprite->GetRenderBounds());

			// Materials
			Result["material_count"] = Sprite->GetNumMaterials();
			UMaterialInterface* DefMat = Sprite->GetDefaultMaterial();
			Result["default_material"] = DefMat ? TCHAR_TO_UTF8(*DefMat->GetPathName()) : "None";
			UMaterialInterface* AltMat = Sprite->GetAlternateMaterial();
			Result["alternate_material"] = AltMat ? TCHAR_TO_UTF8(*AltMat->GetPathName()) : "None";

			// Additional source textures
			FProperty* AddTexProp = Sprite->GetClass()->FindPropertyByName(TEXT("AdditionalSourceTextures"));
			if (AddTexProp)
			{
				FArrayProperty* AddTexArr = CastField<FArrayProperty>(AddTexProp);
				if (AddTexArr)
				{
					void* ArrContainer = AddTexArr->ContainerPtrToValuePtr<void>(Sprite);
					FScriptArrayHelper ArrHelper(AddTexArr, ArrContainer);
					sol::table AddTexList = Lua.create_table();
					FObjectPropertyBase* InnerProp = CastField<FObjectPropertyBase>(AddTexArr->Inner);
					for (int32 t = 0; t < ArrHelper.Num(); ++t)
					{
						UObject* TexObject = InnerProp ? InnerProp->GetObjectPropertyValue(ArrHelper.GetRawPtr(t)) : nullptr;
						UTexture* Tex = Cast<UTexture>(TexObject);
						if (Tex)
							AddTexList[t + 1] = TCHAR_TO_UTF8(*Tex->GetPathName());
						else
							AddTexList[t + 1] = "None";
					}
					Result["additional_textures"] = AddTexList;
					Result["additional_texture_count"] = ArrHelper.Num();
				}
			}

			// Sockets
			Result["has_sockets"] = Sprite->HasAnySockets();

			// Count sockets via reflection
			FProperty* SocketsProp = Sprite->GetClass()->FindPropertyByName(TEXT("Sockets"));
			if (SocketsProp)
			{
				FArrayProperty* ArrayProp = CastField<FArrayProperty>(SocketsProp);
				if (ArrayProp)
				{
					void* ArrayContainer = ArrayProp->ContainerPtrToValuePtr<void>(Sprite);
					FScriptArrayHelper Helper(ArrayProp, ArrayContainer);
					Result["socket_count"] = Helper.Num();
				}
			}

			// Geometry collection details via reflection
#if WITH_EDITORONLY_DATA
			auto ReadGeomCollection = [&Lua](FSpriteGeometryCollection* Geom) -> sol::table
			{
				sol::table GT = Lua.create_table();
				const char* GeomTypeNames[] = { "SourceBoundingBox", "TightBoundingBox", "ShrinkWrapped", "FullyCustom", "Diced" };
				int32 GTVal = static_cast<int32>(Geom->GeometryType.GetValue());
				GT["geometry_type"] = (GTVal >= 0 && GTVal <= 4) ? GeomTypeNames[GTVal] : "Unknown";
				GT["shape_count"] = Geom->Shapes.Num();
				GT["alpha_threshold"] = Geom->AlphaThreshold;
				GT["detail_amount"] = Geom->DetailAmount;
				GT["simplify_epsilon"] = Geom->SimplifyEpsilon;
				GT["pixels_per_subdivision_x"] = Geom->PixelsPerSubdivisionX;
				GT["pixels_per_subdivision_y"] = Geom->PixelsPerSubdivisionY;
				GT["avoid_vertex_merging"] = Geom->bAvoidVertexMerging;
				return GT;
			};

			FProperty* CollisionProp = Sprite->GetClass()->FindPropertyByName(TEXT("CollisionGeometry"));
			if (CollisionProp)
			{
				FSpriteGeometryCollection* Geom = CollisionProp->ContainerPtrToValuePtr<FSpriteGeometryCollection>(Sprite);
				if (Geom)
				{
					Result["collision_geometry"] = ReadGeomCollection(Geom);
					Result["collision_shape_count"] = Geom->Shapes.Num();

					const char* GeomTypeNames[] = { "SourceBoundingBox", "TightBoundingBox", "ShrinkWrapped", "FullyCustom", "Diced" };
					int32 GT = static_cast<int32>(Geom->GeometryType.GetValue());
					Result["collision_geometry_type"] = (GT >= 0 && GT <= 4) ? GeomTypeNames[GT] : "Unknown";
				}
			}

			FProperty* RenderProp = Sprite->GetClass()->FindPropertyByName(TEXT("RenderGeometry"));
			if (RenderProp)
			{
				FSpriteGeometryCollection* Geom = RenderProp->ContainerPtrToValuePtr<FSpriteGeometryCollection>(Sprite);
				if (Geom)
				{
					Result["render_geometry"] = ReadGeomCollection(Geom);

					const char* GeomTypeNames[] = { "SourceBoundingBox", "TightBoundingBox", "ShrinkWrapped", "FullyCustom", "Diced" };
					int32 GT = static_cast<int32>(Geom->GeometryType.GetValue());
					Result["render_geometry_type"] = (GT >= 0 && GT <= 4) ? GeomTypeNames[GT] : "Unknown";
				}
			}
#endif

			Session.Log(FString::Printf(TEXT("[OK] info() -> PaperSprite")));
			return Result;
		});

		// ================================================================
		// list(type)
		// ================================================================
		AssetObj.set_function("list", [WeakSprite, &Session](sol::table Self,
			sol::optional<std::string> TypeOpt, sol::optional<sol::table> /*OptsOpt*/,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("list")); return sol::lua_nil; }
			FString FType = NeoLuaStr::ToFStringOpt(TypeOpt, TEXT("all"));

			if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				sol::protected_function InfoFn = Self["info"];
				if (InfoFn.valid()) return InfoFn(Self);
				return sol::lua_nil;
			}

			// ---- list("sockets") ----
			if (FType.Equals(TEXT("sockets"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("socket"), ESearchCase::IgnoreCase))
			{
				FProperty* SocketsProp = Sprite->GetClass()->FindPropertyByName(TEXT("Sockets"));
				if (!SocketsProp)
				{
					Session.Log(TEXT("[FAIL] list(\"sockets\") -> Sockets property not found on UPaperSprite"));
					return sol::lua_nil;
				}

				FArrayProperty* ArrayProp = CastField<FArrayProperty>(SocketsProp);
				if (!ArrayProp) return sol::lua_nil;

				void* ArrayContainer = ArrayProp->ContainerPtrToValuePtr<void>(Sprite);
				FScriptArrayHelper Helper(ArrayProp, ArrayContainer);

				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Helper.Num(); ++i)
				{
					FPaperSpriteSocket* Socket = reinterpret_cast<FPaperSpriteSocket*>(Helper.GetRawPtr(i));
					if (!Socket) continue;

					sol::table E = Lua.create_table();
					E["name"] = TCHAR_TO_UTF8(*Socket->SocketName.ToString());
					E["location"] = MakeVector3Table(Lua, Socket->LocalTransform.GetTranslation());
					E["rotation"] = MakeRotatorTable(Lua, Socket->LocalTransform.Rotator());
					E["scale"] = MakeVector3Table(Lua, Socket->LocalTransform.GetScale3D());
					Result[i + 1] = E;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"sockets\") -> %d"), Helper.Num()));
				return Result;
			}

			// ---- list("collision_shapes") ----
#if WITH_EDITORONLY_DATA
			if (FType.Equals(TEXT("collision_shapes"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("collision_shape"), ESearchCase::IgnoreCase))
			{
				FProperty* CollisionProp = Sprite->GetClass()->FindPropertyByName(TEXT("CollisionGeometry"));
				if (!CollisionProp)
				{
					Session.Log(TEXT("[FAIL] list(\"collision_shapes\") -> CollisionGeometry property not found on UPaperSprite"));
					return sol::lua_nil;
				}

				FSpriteGeometryCollection* Geom = CollisionProp->ContainerPtrToValuePtr<FSpriteGeometryCollection>(Sprite);
				if (!Geom) return sol::lua_nil;

				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Geom->Shapes.Num(); ++i)
				{
					sol::table E = NeoLuaPaper2DGeom::ShapeToTable(Lua, Geom->Shapes[i]);
					E["index"] = i + 1;
					Result[i + 1] = E;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"collision_shapes\") -> %d"), Geom->Shapes.Num()));
				return Result;
			}

			// ---- list("render_shapes") ----
			if (FType.Equals(TEXT("render_shapes"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("render_shape"), ESearchCase::IgnoreCase))
			{
				FProperty* RenderPropL = Sprite->GetClass()->FindPropertyByName(TEXT("RenderGeometry"));
				if (!RenderPropL)
				{
					Session.Log(TEXT("[FAIL] list(\"render_shapes\") -> RenderGeometry property not found on UPaperSprite"));
					return sol::lua_nil;
				}

				FSpriteGeometryCollection* Geom = RenderPropL->ContainerPtrToValuePtr<FSpriteGeometryCollection>(Sprite);
				if (!Geom) return sol::lua_nil;

				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Geom->Shapes.Num(); ++i)
				{
					sol::table E = NeoLuaPaper2DGeom::ShapeToTable(Lua, Geom->Shapes[i]);
					E["index"] = i + 1;
					Result[i + 1] = E;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"render_shapes\") -> %d"), Geom->Shapes.Num()));
				return Result;
			}
#endif

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: sockets, collision_shapes, render_shapes"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// add(type, params)
		// ================================================================
		AssetObj.set_function("add", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& Type, sol::optional<sol::table> Params,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("add")); return sol::lua_nil; }

			FString FType = NeoLuaStr::ToFString(Type);

			// ---- add("socket", {...}) ----
			if (FType.Equals(TEXT("socket"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"socket\") -> params required. Pass {name=\"Muzzle\", location={x=0,y=0,z=0}, rotation={pitch=0,yaw=0,roll=0}, scale={x=1,y=1,z=1}}"));
					return sol::lua_nil;
				}
				sol::table P = Params.value();

				FName SocketName = FName(UTF8_TO_TCHAR(P.get_or<std::string>("name", "NewSocket").c_str()));

				FTransform Transform = FTransform::Identity;
				sol::optional<sol::table> LocOpt = P.get<sol::optional<sol::table>>("location");
				if (LocOpt.has_value())
				{
					sol::table L = LocOpt.value();
					Transform.SetTranslation(FVector(
						L.get_or("x", 0.0),
						L.get_or("y", 0.0),
						L.get_or("z", 0.0)
					));
				}
				sol::optional<sol::table> RotOpt = P.get<sol::optional<sol::table>>("rotation");
				if (RotOpt.has_value())
				{
					sol::table R = RotOpt.value();
					Transform.SetRotation(FQuat(FRotator(
						R.get_or("pitch", 0.0),
						R.get_or("yaw", 0.0),
						R.get_or("roll", 0.0)
					)));
				}
				sol::optional<sol::table> ScaleOpt = P.get<sol::optional<sol::table>>("scale");
				if (ScaleOpt.has_value())
				{
					sol::table Sc = ScaleOpt.value();
					Transform.SetScale3D(FVector(
						Sc.get_or("x", 1.0),
						Sc.get_or("y", 1.0),
						Sc.get_or("z", 1.0)
					));
				}

				// Access Sockets array via reflection
				FProperty* SocketsProp = Sprite->GetClass()->FindPropertyByName(TEXT("Sockets"));
				if (!SocketsProp)
				{
					Session.Log(TEXT("[FAIL] add(\"socket\") -> Sockets property not found on UPaperSprite"));
					return sol::lua_nil;
				}
				FArrayProperty* ArrayProp = CastField<FArrayProperty>(SocketsProp);
				if (!ArrayProp) return sol::lua_nil;

				Sprite->Modify();
				Sprite->PreEditChange(SocketsProp);

				void* ArrayContainer = ArrayProp->ContainerPtrToValuePtr<void>(Sprite);
				FScriptArrayHelper Helper(ArrayProp, ArrayContainer);
				int32 NewIdx = Helper.AddValue();

				FPaperSpriteSocket* NewSocket = reinterpret_cast<FPaperSpriteSocket*>(Helper.GetRawPtr(NewIdx));
				NewSocket->SocketName = SocketName;
				NewSocket->LocalTransform = Transform;

				Sprite->MarkPackageDirty();
#if WITH_EDITOR
				Sprite->ValidateSocketNames();
#endif
				FPropertyChangedEvent Event(SocketsProp, EPropertyChangeType::ArrayAdd);
				Sprite->PostEditChangeProperty(Event);

				Session.Log(FString::Printf(TEXT("[OK] add(\"socket\", \"%s\")"), *SocketName.ToString()));
				return sol::make_object(Lua, true);
			}

			// ---- add("collision_shape", {...}) ----
#if WITH_EDITORONLY_DATA
			if (FType.Equals(TEXT("collision_shape"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"collision_shape\") -> params required. Pass {type=\"box\"|\"circle\"|\"polygon\", position={x=,y=}, size={w=,h=}, rotation=, vertices={{x,y},...}}"));
					return sol::lua_nil;
				}
				sol::table P = Params.value();

				FProperty* CollisionProp = Sprite->GetClass()->FindPropertyByName(TEXT("CollisionGeometry"));
				if (!CollisionProp)
				{
					Session.Log(TEXT("[FAIL] add(\"collision_shape\") -> CollisionGeometry property not found on UPaperSprite"));
					return sol::lua_nil;
				}

				FSpriteGeometryCollection* Geom = CollisionProp->ContainerPtrToValuePtr<FSpriteGeometryCollection>(Sprite);
				if (!Geom) return sol::lua_nil;

				Sprite->Modify();
				Sprite->PreEditChange(CollisionProp);

				// Custom-only shapes require FullyCustom geometry mode
				Geom->GeometryType = ESpritePolygonMode::FullyCustom;

				const int32 NewIdx = NeoLuaPaper2DGeom::AddShapeFromTable(*Geom, P);

				Sprite->MarkPackageDirty();
				FPropertyChangedEvent Event(CollisionProp, EPropertyChangeType::ValueSet);
				Sprite->PostEditChangeProperty(Event);

				if (NewIdx != INDEX_NONE)
				{
					Session.Log(FString::Printf(TEXT("[OK] add(\"collision_shape\", type=%s) -> %d shapes total"),
						NeoLuaPaper2DGeom::ShapeTypeName(Geom->Shapes[NewIdx].ShapeType), Geom->Shapes.Num()));
				}
				return sol::make_object(Lua, true);
			}
#endif

			Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> unknown type. Valid: socket, collision_shape"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// remove(type, id)
		// ================================================================
		AssetObj.set_function("remove", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& Type, sol::object Id,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("remove")); return sol::lua_nil; }

			FString FType = NeoLuaStr::ToFString(Type);

			// ---- remove("socket", "Name") ----
			if (FType.Equals(TEXT("socket"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<std::string>())
				{
					Session.Log(TEXT("[FAIL] remove(\"socket\") -> socket name required as string, e.g. remove(\"socket\", \"Muzzle\")"));
					return sol::lua_nil;
				}

				FName SocketName = FName(UTF8_TO_TCHAR(Id.as<std::string>().c_str()));

#if WITH_EDITOR
				Sprite->Modify();
				Sprite->RemoveSocket(SocketName);
				Sprite->ValidateSocketNames();
				Sprite->MarkPackageDirty();
#endif

				Session.Log(FString::Printf(TEXT("[OK] remove(\"socket\", \"%s\")"), *SocketName.ToString()));
				return sol::make_object(Lua, true);
			}

			// ---- remove("collision_shape", index) ----
#if WITH_EDITORONLY_DATA
			if (FType.Equals(TEXT("collision_shape"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<int>())
				{
					Session.Log(TEXT("[FAIL] remove(\"collision_shape\") -> 1-based index required, e.g. remove(\"collision_shape\", 1)"));
					return sol::lua_nil;
				}

				int32 Index = Id.as<int>() - 1; // Convert to 0-based

				FProperty* CollisionProp = Sprite->GetClass()->FindPropertyByName(TEXT("CollisionGeometry"));
				if (!CollisionProp) return sol::lua_nil;

				FSpriteGeometryCollection* Geom = CollisionProp->ContainerPtrToValuePtr<FSpriteGeometryCollection>(Sprite);
				if (!Geom || Index < 0 || Index >= Geom->Shapes.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"collision_shape\", %d) -> index out of range (count=%d)"),
						Id.as<int>(), Geom ? Geom->Shapes.Num() : 0));
					return sol::lua_nil;
				}

				Sprite->Modify();
				Sprite->PreEditChange(CollisionProp);

				Geom->Shapes.RemoveAt(Index);

				Sprite->MarkPackageDirty();
				FPropertyChangedEvent Event(CollisionProp, EPropertyChangeType::ArrayRemove);
				Sprite->PostEditChangeProperty(Event);

				Session.Log(FString::Printf(TEXT("[OK] remove(\"collision_shape\", %d) -> %d remaining"), Id.as<int>(), Geom->Shapes.Num()));
				return sol::make_object(Lua, true);
			}
#endif

			Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> unknown type. Valid: socket, collision_shape"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// configure(type, id, params)
		//
		// Only collection-item mutations live here — find-by-name / find-by-index
		// mutations that aren't reachable through asset:set("Property", value).
		//
		// For plain UPROPERTY writes (pivot_mode, collision_thickness, source_uv,
		// source_texture, default_material, trimmed, rotated, geometry_type, etc.)
		// use asset:set("PropertyName", value). The engine's PostEditChangeProperty
		// already fires RebuildData/RefreshBakedData (PaperSprite.cpp:600-602).
		// ================================================================
		AssetObj.set_function("configure", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::table Params,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("configure")); return sol::lua_nil; }

			FString FType = NeoLuaStr::ToFString(Type);

			// ---- configure("socket", "Name", {...}) — find-by-name collection op ----
			if (FType.Equals(TEXT("socket"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<std::string>())
				{
					Session.Log(TEXT("[FAIL] configure(\"socket\") -> socket name required as string, e.g. configure(\"socket\", \"Muzzle\", {location={x=0,y=0,z=0}})"));
					return sol::lua_nil;
				}

				FName SocketName = FName(UTF8_TO_TCHAR(Id.as<std::string>().c_str()));
				// NOTE: Socket pointer is cached until PostEditChangeProperty below.
				// Engine header warns this is unsafe if the Sockets array is edited
				// (PaperSprite.h:319). The code between here and PostEditChangeProperty
				// only mutates fields *inside* the socket struct — NEVER add/remove
				// sockets in this block, or the pointer is dangling.
				FPaperSpriteSocket* Socket = Sprite->FindSocket(SocketName);
				if (!Socket)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"socket\", \"%s\") -> socket not found. Call list(\"sockets\") to see existing names."), *SocketName.ToString()));
					return sol::lua_nil;
				}

				Sprite->Modify();

				sol::optional<sol::table> LocOpt = Params.get<sol::optional<sol::table>>("location");
				if (LocOpt.has_value())
				{
					sol::table L = LocOpt.value();
					Socket->LocalTransform.SetTranslation(FVector(
						L.get_or("x", Socket->LocalTransform.GetTranslation().X),
						L.get_or("y", Socket->LocalTransform.GetTranslation().Y),
						L.get_or("z", Socket->LocalTransform.GetTranslation().Z)
					));
				}

				sol::optional<sol::table> RotOpt = Params.get<sol::optional<sol::table>>("rotation");
				if (RotOpt.has_value())
				{
					sol::table R = RotOpt.value();
					Socket->LocalTransform.SetRotation(FQuat(FRotator(
						R.get_or("pitch", 0.0),
						R.get_or("yaw", 0.0),
						R.get_or("roll", 0.0)
					)));
				}

				sol::optional<sol::table> ScaleOpt = Params.get<sol::optional<sol::table>>("scale");
				if (ScaleOpt.has_value())
				{
					sol::table Sc = ScaleOpt.value();
					Socket->LocalTransform.SetScale3D(FVector(
						Sc.get_or("x", Socket->LocalTransform.GetScale3D().X),
						Sc.get_or("y", Socket->LocalTransform.GetScale3D().Y),
						Sc.get_or("z", Socket->LocalTransform.GetScale3D().Z)
					));
				}

				sol::optional<std::string> NewNameOpt = Params.get<sol::optional<std::string>>("name");
				if (NewNameOpt.has_value())
				{
					Socket->SocketName = FName(UTF8_TO_TCHAR(NewNameOpt.value().c_str()));
				}

				Sprite->MarkPackageDirty();
#if WITH_EDITOR
				Sprite->ValidateSocketNames();
#endif
				FProperty* SocketsPropCfg = Sprite->GetClass()->FindPropertyByName(TEXT("Sockets"));
				if (SocketsPropCfg)
				{
					FPropertyChangedEvent Event(SocketsPropCfg, EPropertyChangeType::ValueSet);
					Sprite->PostEditChangeProperty(Event);
				}

				Session.Log(FString::Printf(TEXT("[OK] configure(\"socket\", \"%s\")"), *SocketName.ToString()));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(
				TEXT("[FAIL] configure(\"%s\") -> only \"socket\" is supported here. For UPROPERTY writes use sprite:set(\"PropertyName\", value) — e.g. sprite:set(\"PivotMode\", \"Center_Center\"), sprite:set(\"SourceUV\", {x=0,y=0}), sprite:set(\"CollisionGeometry.GeometryType\", \"TightBoundingBox\")."),
				*FType));
			return sol::lua_nil;
		});

		// ================================================================
		// rebuild()
		// ================================================================
#if WITH_EDITOR
		AssetObj.set_function("rebuild", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("rebuild")); return sol::lua_nil; }

			Sprite->Modify();
			Sprite->RebuildData();
			Sprite->MarkPackageDirty();

			Session.Log(TEXT("[OK] rebuild() -> collision + render data rebuilt"));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// rebuild_collision()
		// ================================================================
		AssetObj.set_function("rebuild_collision", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("rebuild_collision")); return sol::lua_nil; }

			Sprite->Modify();
			Sprite->RebuildCollisionData();
			Sprite->MarkPackageDirty();

			Session.Log(TEXT("[OK] rebuild_collision() -> collision data rebuilt"));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// rebuild_render()
		// ================================================================
		AssetObj.set_function("rebuild_render", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("rebuild_render")); return sol::lua_nil; }

			Sprite->Modify();
			Sprite->RebuildRenderData();
			Sprite->MarkPackageDirty();

			Session.Log(TEXT("[OK] rebuild_render() -> render data rebuilt"));
			return sol::make_object(Lua, true);
		});
#endif

		// ================================================================
		// extract_region(x, y)
		// ================================================================
#if WITH_EDITOR
		AssetObj.set_function("extract_region", [WeakSprite, &Session](sol::table /*self*/,
			double X, double Y, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("extract_region")); return sol::lua_nil; }

			Sprite->Modify();
			Sprite->ExtractSourceRegionFromTexturePoint(FVector2D(X, Y));
			Sprite->MarkPackageDirty();

			FVector2D SrcUV = Sprite->GetSourceUV();
			FVector2D SrcDim = Sprite->GetSourceSize();
			Session.Log(FString::Printf(TEXT("[OK] extract_region(%.0f, %.0f) -> UV=(%.0f, %.0f) Dim=(%.0f, %.0f)"),
				X, Y, SrcUV.X, SrcUV.Y, SrcDim.X, SrcDim.Y));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// find_texture_bounds(alpha_threshold?)
		// ================================================================
		AssetObj.set_function("find_texture_bounds", [WeakSprite, &Session](sol::table /*self*/,
			sol::optional<double> AlphaOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("find_texture_bounds")); return sol::lua_nil; }

			float Alpha = static_cast<float>(AlphaOpt.value_or(0.0));
			FVector2D OutPos, OutSize;
			Sprite->FindTextureBoundingBox(Alpha, OutPos, OutSize);

			sol::table Result = Lua.create_table();
			Result["position"] = MakeVector2Table(Lua, OutPos);

			sol::table Size = Lua.create_table();
			Size["width"] = OutSize.X;
			Size["height"] = OutSize.Y;
			Result["size"] = Size;

			Session.Log(FString::Printf(TEXT("[OK] find_texture_bounds(%.2f) -> pos=(%.0f, %.0f) size=(%.0f, %.0f)"),
				Alpha, OutPos.X, OutPos.Y, OutSize.X, OutSize.Y));
			return Result;
		});

		// ================================================================
		// find_contours(opts?)
		// ================================================================
		AssetObj.set_function("find_contours", [WeakSprite, &Session](sol::table /*self*/,
			sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("find_contours")); return sol::lua_nil; }

			UTexture2D* SrcTex = Sprite->GetSourceTexture();
			if (!SrcTex)
			{
				Session.Log(TEXT("[FAIL] find_contours -> no source texture set on this sprite. Call sprite:set(\"SourceTexture\", \"/Game/T_MyTexture\") first."));
				return sol::lua_nil;
			}

			float AlphaThreshold = 0.0f;
			float Detail = 0.5f;
			if (OptsOpt.has_value())
			{
				sol::table Opts = OptsOpt.value();
				AlphaThreshold = static_cast<float>(Opts.get_or("alpha_threshold", 0.0));
				Detail = static_cast<float>(Opts.get_or("detail", 0.5));
			}

			FVector2D SrcUV = Sprite->GetSourceUV();
			FVector2D SrcDim = Sprite->GetSourceSize();
			FIntPoint ScanPos(FMath::RoundToInt32(SrcUV.X), FMath::RoundToInt32(SrcUV.Y));
			FIntPoint ScanSize(FMath::RoundToInt32(SrcDim.X), FMath::RoundToInt32(SrcDim.Y));

			TArray<TArray<FIntPoint>> Contours;
			UPaperSprite::FindContours(ScanPos, ScanSize, AlphaThreshold, Detail, SrcTex, Contours);

			sol::table Result = Lua.create_table();
			for (int32 c = 0; c < Contours.Num(); ++c)
			{
				sol::table ContourT = Lua.create_table();
				for (int32 p = 0; p < Contours[c].Num(); ++p)
				{
					sol::table Pt = Lua.create_table();
					Pt["x"] = Contours[c][p].X;
					Pt["y"] = Contours[c][p].Y;
					ContourT[p + 1] = Pt;
				}
				Result[c + 1] = ContourT;
			}

			Session.Log(FString::Printf(TEXT("[OK] find_contours() -> %d contours found"), Contours.Num()));
			return Result;
		});

		// ================================================================
		// get_render_bounds()
		// ================================================================
		AssetObj.set_function("get_render_bounds", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("get_render_bounds")); return sol::lua_nil; }

			sol::table Result = NeoLuaPaper2DGeom::MakeBoundsTable(Lua, Sprite->GetRenderBounds());
			Session.Log(TEXT("[OK] get_render_bounds()"));
			return Result;
		});

		// ================================================================
		// Coordinate conversions (WITH_EDITOR) — UPaperSprite::Convert*Space
		// family.
		// ================================================================
		// Dispatches to the FVector2D or FVector overload of
		// UPaperSprite::ConvertTextureSpaceToPivotSpace based on whether the
		// input table carries a `z` key. Return shape matches input arity.
		AssetObj.set_function("convert_texture_to_pivot", [WeakSprite, &Session](sol::table /*self*/,
			sol::table Point, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("convert_texture_to_pivot")); return sol::lua_nil; }

			if (Point.get<sol::optional<double>>("z").has_value())
			{
				FVector Result = Sprite->ConvertTextureSpaceToPivotSpace(ReadPoint3D(Point));
				Session.Log(FString::Printf(TEXT("[OK] convert_texture_to_pivot(3D) -> (%.3f, %.3f, %.3f)"), Result.X, Result.Y, Result.Z));
				return sol::make_object(Lua, MakeVector3Table(Lua, Result));
			}
			FVector2D Result = Sprite->ConvertTextureSpaceToPivotSpace(ReadPoint2D(Point));
			Session.Log(FString::Printf(TEXT("[OK] convert_texture_to_pivot(2D) -> (%.3f, %.3f)"), Result.X, Result.Y));
			return sol::make_object(Lua, MakeVector2Table(Lua, Result));
		});

		AssetObj.set_function("convert_pivot_to_texture", [WeakSprite, &Session](sol::table /*self*/,
			sol::table Point, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("convert_pivot_to_texture")); return sol::lua_nil; }

			if (Point.get<sol::optional<double>>("z").has_value())
			{
				FVector Result = Sprite->ConvertPivotSpaceToTextureSpace(ReadPoint3D(Point));
				Session.Log(FString::Printf(TEXT("[OK] convert_pivot_to_texture(3D) -> (%.3f, %.3f, %.3f)"), Result.X, Result.Y, Result.Z));
				return sol::make_object(Lua, MakeVector3Table(Lua, Result));
			}
			FVector2D Result = Sprite->ConvertPivotSpaceToTextureSpace(ReadPoint2D(Point));
			Session.Log(FString::Printf(TEXT("[OK] convert_pivot_to_texture(2D) -> (%.3f, %.3f)"), Result.X, Result.Y));
			return sol::make_object(Lua, MakeVector2Table(Lua, Result));
		});

		AssetObj.set_function("convert_texture_to_world", [WeakSprite, &Session](sol::table /*self*/,
			sol::table Point, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("convert_texture_to_world")); return sol::lua_nil; }

			FVector Result = Sprite->ConvertTextureSpaceToWorldSpace(ReadPoint2D(Point));
			Session.Log(FString::Printf(TEXT("[OK] convert_texture_to_world -> (%.3f, %.3f, %.3f)"), Result.X, Result.Y, Result.Z));
			return sol::make_object(Lua, MakeVector3Table(Lua, Result));
		});

		AssetObj.set_function("convert_world_to_texture", [WeakSprite, &Session](sol::table /*self*/,
			sol::table Point, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("convert_world_to_texture")); return sol::lua_nil; }

			FVector2D Result = Sprite->ConvertWorldSpaceToTextureSpace(ReadPoint3D(Point));
			Session.Log(FString::Printf(TEXT("[OK] convert_world_to_texture -> (%.3f, %.3f)"), Result.X, Result.Y));
			return sol::make_object(Lua, MakeVector2Table(Lua, Result));
		});

		AssetObj.set_function("convert_world_delta_to_texture", [WeakSprite, &Session](sol::table /*self*/,
			sol::table Point, sol::optional<bool> IgnoreRot, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("convert_world_delta_to_texture")); return sol::lua_nil; }

			FVector2D Result = Sprite->ConvertWorldSpaceDeltaToTextureSpace(ReadPoint3D(Point), IgnoreRot.value_or(false));
			Session.Log(FString::Printf(TEXT("[OK] convert_world_delta_to_texture -> (%.3f, %.3f)"), Result.X, Result.Y));
			return sol::make_object(Lua, MakeVector2Table(Lua, Result));
		});

		AssetObj.set_function("get_pivot_to_world", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("get_pivot_to_world")); return sol::lua_nil; }

			Session.Log(TEXT("[OK] get_pivot_to_world()"));
			return sol::make_object(Lua, MakeTransformTable(Lua, Sprite->GetPivotToWorld()));
		});

		AssetObj.set_function("get_raw_pivot_position", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("get_raw_pivot_position")); return sol::lua_nil; }

			FVector2D Raw = Sprite->GetRawPivotPosition();
			Session.Log(FString::Printf(TEXT("[OK] get_raw_pivot_position -> (%.3f, %.3f)"), Raw.X, Raw.Y));
			return sol::make_object(Lua, MakeVector2Table(Lua, Raw));
		});

		// ================================================================
		// Rescale / texture metadata
		// ================================================================
		AssetObj.set_function("need_rescale", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("need_rescale")); return sol::lua_nil; }

			bool bNeed = Sprite->NeedRescaleSpriteData();
			Session.Log(FString::Printf(TEXT("[OK] need_rescale -> %s"), bNeed ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, bNeed);
		});

		AssetObj.set_function("rescale", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& TexturePathStr, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("rescale")); return sol::lua_nil; }

			const FString FTexPath = NeoLuaAsset::NormalizePath(NeoLuaStr::ToFString(TexturePathStr));
			UTexture2D* Tex = NeoLuaAsset::Resolve<UTexture2D>(FTexPath);
			if (!Tex)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] rescale -> texture not found: %s. Pass a valid /Game/... texture path."), *FTexPath));
				return sol::lua_nil;
			}

			Sprite->Modify();
			Sprite->RescaleSpriteData(Tex);
			Sprite->MarkPackageDirty();
			Session.Log(FString::Printf(TEXT("[OK] rescale -> applied %s"), *FTexPath));
			return sol::make_object(Lua, true);
		});

		AssetObj.set_function("get_baked_texture", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("get_baked_texture")); return sol::lua_nil; }

			UTexture2D* Baked = Sprite->GetBakedTexture();
			if (!Baked)
			{
				Session.Log(TEXT("[OK] get_baked_texture -> None"));
				return sol::make_object(Lua, std::string("None"));
			}
			std::string Path = TCHAR_TO_UTF8(*Baked->GetPathName());
			Session.Log(FString::Printf(TEXT("[OK] get_baked_texture -> %s"), *Baked->GetPathName()));
			return sol::make_object(Lua, Path);
		});

		AssetObj.set_function("get_baked_additional_textures", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("get_baked_additional_textures")); return sol::lua_nil; }

			FAdditionalSpriteTextureArray Textures;
			Sprite->GetBakedAdditionalSourceTextures(Textures);

			sol::table Result = Lua.create_table();
			for (int32 i = 0; i < Textures.Num(); ++i)
			{
				Result[i + 1] = Textures[i] ? TCHAR_TO_UTF8(*Textures[i]->GetPathName()) : "None";
			}
			Session.Log(FString::Printf(TEXT("[OK] get_baked_additional_textures -> %d"), Textures.Num()));
			return Result;
		});

		AssetObj.set_function("get_material", [WeakSprite, &Session](sol::table /*self*/,
			int MaterialIndex, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("get_material")); return sol::lua_nil; }

			UMaterialInterface* Mat = Sprite->GetMaterial(MaterialIndex);
			if (!Mat)
			{
				Session.Log(FString::Printf(TEXT("[OK] get_material(%d) -> None"), MaterialIndex));
				return sol::make_object(Lua, std::string("None"));
			}
			std::string Path = TCHAR_TO_UTF8(*Mat->GetPathName());
			Session.Log(FString::Printf(TEXT("[OK] get_material(%d) -> %s"), MaterialIndex, *Mat->GetPathName()));
			return sol::make_object(Lua, Path);
		});

		AssetObj.set_function("query_sockets", [WeakSprite, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("query_sockets")); return sol::lua_nil; }

			TArray<FComponentSocketDescription> Sockets;
			Sprite->QuerySupportedSockets(Sockets);

			sol::table Result = Lua.create_table();
			for (int32 i = 0; i < Sockets.Num(); ++i)
			{
				sol::table E = Lua.create_table();
				E["name"] = TCHAR_TO_UTF8(*Sockets[i].Name.ToString());
				E["type"] = (Sockets[i].Type == EComponentSocketType::Socket) ? "socket"
					: (Sockets[i].Type == EComponentSocketType::Bone) ? "bone"
					: "invalid";
				Result[i + 1] = E;
			}
			Session.Log(FString::Printf(TEXT("[OK] query_sockets -> %d"), Sockets.Num()));
			return Result;
		});

		// ================================================================
		// Collision data provider: ContainsPhysicsTriMeshData / GetPhysicsTriMeshData
		// ================================================================
		AssetObj.set_function("contains_physics_tri_mesh_data", [WeakSprite, &Session](sol::table /*self*/,
			sol::optional<bool> UseAllTriDataOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("contains_physics_tri_mesh_data")); return sol::lua_nil; }

			const bool bUseAll = UseAllTriDataOpt.value_or(true);
			const bool bHas = Sprite->ContainsPhysicsTriMeshData(bUseAll);
			Session.Log(FString::Printf(TEXT("[OK] contains_physics_tri_mesh_data(%s) -> %s"),
				bUseAll ? TEXT("true") : TEXT("false"),
				bHas ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, bHas);
		});

		AssetObj.set_function("get_physics_tri_mesh_data", [WeakSprite, &Session](sol::table /*self*/,
			sol::optional<bool> UseAllTriDataOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("get_physics_tri_mesh_data")); return sol::lua_nil; }

			FTriMeshCollisionData Data;
			const bool bUseAll = UseAllTriDataOpt.value_or(true);
			const bool bOk = Sprite->GetPhysicsTriMeshData(&Data, bUseAll);
			if (!bOk)
			{
				Session.Log(FString::Printf(TEXT("[OK] get_physics_tri_mesh_data(%s) -> empty (sprite has no tri mesh data)"),
					bUseAll ? TEXT("true") : TEXT("false")));
				return sol::lua_nil;
			}

			sol::table Result = Lua.create_table();

			sol::table Verts = Lua.create_table();
			for (int32 i = 0; i < Data.Vertices.Num(); ++i)
			{
				sol::table V = Lua.create_table();
				V["x"] = Data.Vertices[i].X;
				V["y"] = Data.Vertices[i].Y;
				V["z"] = Data.Vertices[i].Z;
				Verts[i + 1] = V;
			}
			Result["vertices"] = Verts;

			sol::table Tris = Lua.create_table();
			for (int32 i = 0; i < Data.Indices.Num(); ++i)
			{
				sol::table T = Lua.create_table();
				T["v0"] = Data.Indices[i].v0;
				T["v1"] = Data.Indices[i].v1;
				T["v2"] = Data.Indices[i].v2;
				Tris[i + 1] = T;
			}
			Result["indices"] = Tris;

			sol::table Mats = Lua.create_table();
			for (int32 i = 0; i < Data.MaterialIndices.Num(); ++i)
			{
				Mats[i + 1] = Data.MaterialIndices[i];
			}
			Result["material_indices"] = Mats;

			// UVs — TArray<TArray<FVector2D>>, outer is per-channel, inner is per-vertex.
			sol::table UVsTable = Lua.create_table();
			for (int32 c = 0; c < Data.UVs.Num(); ++c)
			{
				sol::table Channel = Lua.create_table();
				for (int32 v = 0; v < Data.UVs[c].Num(); ++v)
				{
					sol::table UV = Lua.create_table();
					UV["x"] = Data.UVs[c][v].X;
					UV["y"] = Data.UVs[c][v].Y;
					Channel[v + 1] = UV;
				}
				UVsTable[c + 1] = Channel;
			}
			Result["uvs"] = UVsTable;

			Result["flip_normals"] = static_cast<bool>(Data.bFlipNormals);
			Result["deformable_mesh"] = static_cast<bool>(Data.bDeformableMesh);
			Result["fast_cook"] = static_cast<bool>(Data.bFastCook);
			Result["disable_active_edge_precompute"] = static_cast<bool>(Data.bDisableActiveEdgePrecompute);

			Session.Log(FString::Printf(TEXT("[OK] get_physics_tri_mesh_data -> %d verts, %d tris, %d uv channels"),
				Data.Vertices.Num(), Data.Indices.Num(), Data.UVs.Num()));
			return Result;
		});

		// ================================================================
		// Geometry helpers — delegate to UPaperSprite::BuildGeometryFromContours
		// and UPaperSprite::CreatePolygonFromBoundingBox against the named
		// CollisionGeometry / RenderGeometry collection.
		// ================================================================
		AssetObj.set_function("build_geometry_from_contours", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& TargetStr, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("build_geometry_from_contours")); return sol::lua_nil; }

			const FString Target = NeoLuaStr::ToFString(TargetStr);
			FSpriteGeometryCollection* Geom = ResolveGeometryTarget(Sprite, Target);
			if (!Geom)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] build_geometry_from_contours(\"%s\") -> unknown target. Valid: \"collision\", \"render\"."), *Target));
				return sol::lua_nil;
			}

			Sprite->Modify();
			Sprite->BuildGeometryFromContours(*Geom);
			RebuildGeometryTarget(Sprite, Target);
			Sprite->MarkPackageDirty();
			Session.Log(FString::Printf(TEXT("[OK] build_geometry_from_contours(\"%s\") -> %d shapes"), *Target, Geom->Shapes.Num()));
			return sol::make_object(Lua, true);
		});

		AssetObj.set_function("create_polygon_from_bounding_box", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& TargetStr, sol::optional<bool> TightOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("create_polygon_from_bounding_box")); return sol::lua_nil; }

			const FString Target = NeoLuaStr::ToFString(TargetStr);
			FSpriteGeometryCollection* Geom = ResolveGeometryTarget(Sprite, Target);
			if (!Geom)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] create_polygon_from_bounding_box(\"%s\") -> unknown target. Valid: \"collision\", \"render\"."), *Target));
				return sol::lua_nil;
			}

			const bool bTight = TightOpt.value_or(false);
			Sprite->Modify();
			Sprite->CreatePolygonFromBoundingBox(*Geom, bTight);
			RebuildGeometryTarget(Sprite, Target);
			Sprite->MarkPackageDirty();
			Session.Log(FString::Printf(TEXT("[OK] create_polygon_from_bounding_box(\"%s\", tight=%s) -> %d shapes"),
				*Target, bTight ? TEXT("true") : TEXT("false"), Geom->Shapes.Num()));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// clear_geometry / condition_geometry / triangulate_geometry —
		// direct wrappers around FSpriteGeometryCollection methods via the
		// shared helpers in LuaPaper2DGeom.h.
		// ================================================================
		AssetObj.set_function("clear_geometry", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& TargetStr, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("clear_geometry")); return sol::lua_nil; }

			const FString Target = NeoLuaStr::ToFString(TargetStr);
			FSpriteGeometryCollection* Geom = ResolveGeometryTarget(Sprite, Target);
			if (!Geom)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] clear_geometry(\"%s\") -> unknown target. Valid: \"collision\", \"render\"."), *Target));
				return sol::lua_nil;
			}

			Sprite->Modify();
			NeoLuaPaper2DGeom::ClearCollection(*Geom);
			RebuildGeometryTarget(Sprite, Target);
			Sprite->MarkPackageDirty();
			Session.Log(FString::Printf(TEXT("[OK] clear_geometry(\"%s\")"), *Target));
			return sol::make_object(Lua, true);
		});

		AssetObj.set_function("condition_geometry", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& TargetStr, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("condition_geometry")); return sol::lua_nil; }

			const FString Target = NeoLuaStr::ToFString(TargetStr);
			FSpriteGeometryCollection* Geom = ResolveGeometryTarget(Sprite, Target);
			if (!Geom)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] condition_geometry(\"%s\") -> unknown target. Valid: \"collision\", \"render\"."), *Target));
				return sol::lua_nil;
			}

			Sprite->Modify();
			const bool bModified = NeoLuaPaper2DGeom::ConditionCollection(*Geom);
			if (bModified)
			{
				RebuildGeometryTarget(Sprite, Target);
				Sprite->MarkPackageDirty();
			}
			Session.Log(FString::Printf(TEXT("[OK] condition_geometry(\"%s\") -> modified=%s"),
				*Target, bModified ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, bModified);
		});

		AssetObj.set_function("triangulate_geometry", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& TargetStr, sol::optional<bool> IncludeBoxesOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("triangulate_geometry")); return sol::lua_nil; }

			const FString Target = NeoLuaStr::ToFString(TargetStr);
			FSpriteGeometryCollection* Geom = ResolveGeometryTarget(Sprite, Target);
			if (!Geom)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] triangulate_geometry(\"%s\") -> unknown target. Valid: \"collision\", \"render\"."), *Target));
				return sol::lua_nil;
			}

			const bool bIncludeBoxes = IncludeBoxesOpt.value_or(true);
			sol::table Result = NeoLuaPaper2DGeom::TriangulateToTable(Lua, *Geom, bIncludeBoxes);
			Session.Log(FString::Printf(TEXT("[OK] triangulate_geometry(\"%s\", include_boxes=%s) -> %d verts"),
				*Target, bIncludeBoxes ? TEXT("true") : TEXT("false"), static_cast<int32>(Result.size())));
			return Result;
		});

		// ================================================================
		// Atomic setters — edit + (optional) rebuild in one call. These
		// wrap UPaperSprite's bulk mutators so callers don't have to issue
		// multiple asset:set() writes + a manual rebuild() to stay consistent.
		// ================================================================

		// initialize({texture, fill_from_texture, offset, dimension,
		//             pixels_per_unit, default_material, alternate_material,
		//             additional_textures, rebuild}) — wraps
		// UPaperSprite::InitializeSprite(FSpriteAssetInitParameters, bRebuildData).
		AssetObj.set_function("initialize", [WeakSprite, &Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("initialize")); return sol::lua_nil; }

			FSpriteAssetInitParameters Init;

			UTexture2D* Tex = nullptr;
			if (auto V = Params.get<sol::optional<std::string>>("texture"))
			{
				const FString FV = NeoLuaStr::ToFStringOpt(V);
				Tex = NeoLuaAsset::Resolve<UTexture2D>(FV);
				if (!Tex)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] initialize -> texture not found: %s. Pass a valid /Game/... texture path."), *FV));
					return sol::lua_nil;
				}
			}

			const bool bFillFromTexture = Params.get_or("fill_from_texture", false);
			if (bFillFromTexture && Tex)
			{
				// SetTextureAndFill wipes Offset/Dimension and resizes to the
				// texture's imported size — ignore any offset/dimension keys here.
				Init.SetTextureAndFill(Tex);
			}
			else
			{
				Init.Texture = Tex;
				if (auto OffT = Params.get<sol::optional<sol::table>>("offset"))
				{
					sol::table O = OffT.value();
					Init.Offset.X = static_cast<int32>(O.get_or("x", 0.0));
					Init.Offset.Y = static_cast<int32>(O.get_or("y", 0.0));
				}
				if (auto DimT = Params.get<sol::optional<sol::table>>("dimension"))
				{
					sol::table D = DimT.value();
					Init.Dimension.X = static_cast<int32>(D.get_or("x", 0.0));
					Init.Dimension.Y = static_cast<int32>(D.get_or("y", 0.0));
				}
			}

			if (auto V = Params.get<sol::optional<double>>("pixels_per_unit"))
			{
				Init.SetPixelsPerUnrealUnit(static_cast<float>(V.value()));
			}

			if (auto V = Params.get<sol::optional<std::string>>("default_material"))
			{
				Init.DefaultMaterialOverride = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFStringOpt(V));
			}
			if (auto V = Params.get<sol::optional<std::string>>("alternate_material"))
			{
				Init.AlternateMaterialOverride = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFStringOpt(V));
			}

			if (auto AddT = Params.get<sol::optional<sol::table>>("additional_textures"))
			{
				for (auto& Pair : AddT.value())
				{
					if (Pair.second.is<std::string>())
					{
						if (UTexture* T = NeoLuaAsset::Resolve<UTexture>(NeoLuaStr::ToFString(Pair.second.as<std::string>())))
						{
							Init.AdditionalTextures.Add(T);
						}
					}
				}
			}

			const bool bRebuild = Params.get_or("rebuild", true);

			Sprite->Modify();
			Sprite->InitializeSprite(Init, bRebuild);
			Sprite->MarkPackageDirty();

			Session.Log(FString::Printf(TEXT("[OK] initialize(texture=%s, fill_from_texture=%s, ppu=%s, rebuild=%s)"),
				Tex ? *Tex->GetName() : TEXT("<none>"),
				bFillFromTexture ? TEXT("true") : TEXT("false"),
				Init.bOverridePixelsPerUnrealUnit ? *FString::Printf(TEXT("%.3f"), Init.PixelsPerUnrealUnit) : TEXT("<keep>"),
				bRebuild ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, true);
		});

		// set_trim(bTrimmed, Origin{x,y}, Dimension{x,y}, rebuild?=true)
		AssetObj.set_function("set_trim", [WeakSprite, &Session](sol::table /*self*/,
			bool bTrimmed, sol::table OriginT, sol::table DimT,
			sol::optional<bool> RebuildOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("set_trim")); return sol::lua_nil; }

			const FVector2D Origin = ReadPoint2D(OriginT);
			const FVector2D Dim = ReadPoint2D(DimT);
			const bool bRebuild = RebuildOpt.value_or(true);

			Sprite->Modify();
			Sprite->SetTrim(bTrimmed, Origin, Dim, bRebuild);
			Sprite->MarkPackageDirty();

			Session.Log(FString::Printf(TEXT("[OK] set_trim(trimmed=%s, origin=(%.0f,%.0f), dim=(%.0f,%.0f), rebuild=%s)"),
				bTrimmed ? TEXT("true") : TEXT("false"),
				Origin.X, Origin.Y, Dim.X, Dim.Y,
				bRebuild ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, true);
		});

		// set_rotated(bRotated, rebuild?=true)
		AssetObj.set_function("set_rotated", [WeakSprite, &Session](sol::table /*self*/,
			bool bRotated, sol::optional<bool> RebuildOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("set_rotated")); return sol::lua_nil; }

			const bool bRebuild = RebuildOpt.value_or(true);

			Sprite->Modify();
			Sprite->SetRotated(bRotated, bRebuild);
			Sprite->MarkPackageDirty();

			Session.Log(FString::Printf(TEXT("[OK] set_rotated(%s, rebuild=%s)"),
				bRotated ? TEXT("true") : TEXT("false"),
				bRebuild ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, true);
		});

		// set_pivot_mode("Center_Center"|...|"Custom", custom_pivot?={x,y}, rebuild?=true)
		AssetObj.set_function("set_pivot_mode", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& ModeStr, sol::optional<sol::table> CustomOpt,
			sol::optional<bool> RebuildOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("set_pivot_mode")); return sol::lua_nil; }

			const FString Mode = NeoLuaStr::ToFString(ModeStr);
			ESpritePivotMode::Type Parsed;
			if (!ParsePivotMode(Mode, Parsed))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] set_pivot_mode(\"%s\") -> unknown mode. Valid: Top_Left, Top_Center, Top_Right, Center_Left, Center_Center, Center_Right, Bottom_Left, Bottom_Center, Bottom_Right, Custom."),
					*Mode));
				return sol::lua_nil;
			}

			const FVector2D CustomPivot = CustomOpt.has_value() ? ReadPoint2D(CustomOpt.value()) : FVector2D::ZeroVector;
			const bool bRebuild = RebuildOpt.value_or(true);

			Sprite->Modify();
			Sprite->SetPivotMode(Parsed, CustomPivot, bRebuild);
			Sprite->MarkPackageDirty();

			Session.Log(FString::Printf(TEXT("[OK] set_pivot_mode(\"%s\", custom=(%.1f,%.1f), rebuild=%s)"),
				*Mode, CustomPivot.X, CustomPivot.Y,
				bRebuild ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, true);
		});

		// find_socket("Name") -> {location, rotation, scale} or nil
		AssetObj.set_function("find_socket", [WeakSprite, &Session](sol::table /*self*/,
			const std::string& NameStr, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSprite* Sprite = WeakSprite.Get();
			if (!Sprite) { LogStale(Session, TEXT("find_socket")); return sol::lua_nil; }

			const FName SocketName(UTF8_TO_TCHAR(NameStr.c_str()));
			// Snapshot the transform while we still have a valid pointer —
			// don't surface the raw pointer (engine header warns against caching
			// it past this scope).
			FPaperSpriteSocket* Socket = Sprite->FindSocket(SocketName);
			if (!Socket)
			{
				Session.Log(FString::Printf(TEXT("[OK] find_socket(\"%s\") -> not found"), *SocketName.ToString()));
				return sol::lua_nil;
			}

			const FTransform Xf = Socket->LocalTransform;
			Session.Log(FString::Printf(TEXT("[OK] find_socket(\"%s\")"), *SocketName.ToString()));
			return sol::make_object(Lua, MakeTransformTable(Lua, Xf));
		});
#endif
	});

	// ==================================================================
	// _enrich_paper_flipbook  (called by open_asset for UPaperFlipbook)
	// ==================================================================
	Lua.set_function("_enrich_paper_flipbook", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);
		UPaperFlipbook* FlipbookRaw = NeoLuaAsset::Resolve<UPaperFlipbook>(FPath);
		if (!FlipbookRaw) return;

		TWeakObjectPtr<UPaperFlipbook> WeakFlipbook(FlipbookRaw);

		AssetObj["_help_text"] =
			"PaperFlipbook enrichment:\n"
			"\n"
			"info() -> fps, num_key_frames, total_frames, duration, collision_source,\n"
			"  default_material, key_frames (array with sprite + frame_run)\n"
			"\n"
			"Property reads/writes go through the generic reflection API:\n"
			"  flipbook:get(\"PropertyName\")                        -> string value\n"
			"  flipbook:set(\"PropertyName\", value)\n"
			"Examples:\n"
			"  flipbook:set(\"FramesPerSecond\", \"24\")\n"
			"  flipbook:set(\"CollisionSource\", \"FirstFrameCollision\")\n"
			"  flipbook:set(\"DefaultMaterial\", \"/Game/Mat\")\n"
			"\n"
			"list(\"frames\")  -> all key frames with sprite path and frame_run (1-based index)\n"
			"list(\"sockets\") -> supported sockets via UPaperFlipbook::QuerySupportedSockets\n"
			"\n"
			"Note: every keyframe index in this binding is 1-BASED (list returns 1..N,\n"
			"add/remove/configure/find_socket accept 1..N). get_sprite_at_frame uses the\n"
			"flipbook's ANIMATION-frame index (0..GetNumFrames()-1, matches engine).\n"
			"\n"
			"add(\"frame\", {sprite=\"/Game/...\", frame_run=3, index=N?})  -> append or insert frame\n"
			"remove(\"frame\", index)  -> remove key frame by 1-based index\n"
			"configure(\"frame\", index, {sprite=\"/Game/...\", frame_run=5})  -> mutate existing frame\n"
			"\n"
			"get_sprite_at_time(time, clamp?)  -> sprite path at time in seconds (returns 1-based key_frame_index)\n"
			"get_sprite_at_frame(frame)        -> sprite path at 0-based animation-frame index\n"
			"contains_sprite(path)             -> true if flipbook contains sprite\n"
			"find_socket(name, key_frame_index) -> 1-based; {location, rotation, scale} at that frame, or nil\n"
			"does_socket_exist(name)           -> bool\n"
			"get_render_bounds()               -> bounding box\n"
			"invalidate_cached_data()          -> rebuild cached totals after reflection-based edits\n";

		// ================================================================
		// info()
		// ================================================================
		AssetObj.set_function("info", [WeakFlipbook, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("info")); return sol::lua_nil; }

			sol::table Result = Lua.create_table();
			Result["fps"] = Flipbook->GetFramesPerSecond();
			Result["num_key_frames"] = Flipbook->GetNumKeyFrames();
			Result["total_frames"] = Flipbook->GetNumFrames();
			Result["duration"] = Flipbook->GetTotalDuration();

			auto CollSrc = Flipbook->GetCollisionSource();
			switch (CollSrc)
			{
			case EFlipbookCollisionMode::NoCollision:         Result["collision_source"] = "NoCollision"; break;
			case EFlipbookCollisionMode::FirstFrameCollision: Result["collision_source"] = "FirstFrameCollision"; break;
			case EFlipbookCollisionMode::EachFrameCollision:  Result["collision_source"] = "EachFrameCollision"; break;
			default: Result["collision_source"] = "Unknown"; break;
			}

			UMaterialInterface* DefMat = Flipbook->GetDefaultMaterial();
			Result["default_material"] = DefMat ? TCHAR_TO_UTF8(*DefMat->GetPathName()) : "None";
			Result["has_sockets"] = Flipbook->HasAnySockets();

			// Render bounds
			Result["render_bounds"] = NeoLuaPaper2DGeom::MakeBoundsTable(Lua, Flipbook->GetRenderBounds());

			// Key frames
			sol::table Frames = Lua.create_table();
			for (int32 i = 0; i < Flipbook->GetNumKeyFrames(); ++i)
			{
				const FPaperFlipbookKeyFrame& KF = Flipbook->GetKeyFrameChecked(i);
				sol::table F = Lua.create_table();
				F["index"] = i + 1;
				F["sprite"] = KF.Sprite ? TCHAR_TO_UTF8(*KF.Sprite->GetPathName()) : "None";
				F["frame_run"] = KF.FrameRun;
				Frames[i + 1] = F;
			}
			Result["key_frames"] = Frames;

			Session.Log(FString::Printf(TEXT("[OK] info() -> %d key frames, %.1f fps, %.2f sec"),
				Flipbook->GetNumKeyFrames(), Flipbook->GetFramesPerSecond(), Flipbook->GetTotalDuration()));
			return Result;
		});

		// ================================================================
		// list(type)
		// ================================================================
		AssetObj.set_function("list", [WeakFlipbook, &Session](sol::table Self,
			sol::optional<std::string> TypeOpt, sol::optional<sol::table> /*OptsOpt*/,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("list")); return sol::lua_nil; }

			FString FType = NeoLuaStr::ToFStringOpt(TypeOpt, TEXT("all"));

			if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				sol::protected_function InfoFn = Self["info"];
				if (InfoFn.valid()) return InfoFn(Self);
				return sol::lua_nil;
			}

			if (FType.Equals(TEXT("frames"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("frame"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Flipbook->GetNumKeyFrames(); ++i)
				{
					const FPaperFlipbookKeyFrame& KF = Flipbook->GetKeyFrameChecked(i);
					sol::table F = Lua.create_table();
					F["index"] = i + 1;
					F["sprite"] = KF.Sprite ? TCHAR_TO_UTF8(*KF.Sprite->GetPathName()) : "None";
					F["frame_run"] = KF.FrameRun;
					Result[i + 1] = F;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"frames\") -> %d"), Flipbook->GetNumKeyFrames()));
				return Result;
			}

			if (FType.Equals(TEXT("sockets"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("socket"), ESearchCase::IgnoreCase))
			{
				TArray<FComponentSocketDescription> Sockets;
				Flipbook->QuerySupportedSockets(Sockets);

				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Sockets.Num(); ++i)
				{
					sol::table E = Lua.create_table();
					E["name"] = TCHAR_TO_UTF8(*Sockets[i].Name.ToString());
					E["type"] = (Sockets[i].Type == EComponentSocketType::Socket) ? "socket"
						: (Sockets[i].Type == EComponentSocketType::Bone) ? "bone"
						: "invalid";
					Result[i + 1] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"sockets\") -> %d"), Sockets.Num()));
				return Result;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: frames, sockets"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// add("frame", params)
		// ================================================================
		AssetObj.set_function("add", [WeakFlipbook, &Session](sol::table /*self*/,
			const std::string& Type, sol::optional<sol::table> Params,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("add")); return sol::lua_nil; }

			FString FType = NeoLuaStr::ToFString(Type);
			if (!FType.Equals(TEXT("frame"), ESearchCase::IgnoreCase))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> unknown type. Valid: frame"), *FType));
				return sol::lua_nil;
			}

			if (!Params.has_value())
			{
				Session.Log(TEXT("[FAIL] add(\"frame\") -> params required. Pass {sprite=\"/Game/S_Frame01\", frame_run=1, index=N?}"));
				return sol::lua_nil;
			}
			sol::table P = Params.value();

			const FString SpritePath = NeoLuaAsset::NormalizePath(NeoLuaStr::ToFString(P.get_or<std::string>("sprite", "")));
			const int32 FrameRun = P.get_or("frame_run", 1);
			const int32 InsertIndex = P.get_or("index", -1); // 1-based, -1 = append

			UPaperSprite* SpriteAsset = nullptr;
			if (!SpritePath.IsEmpty())
			{
				SpriteAsset = NeoLuaAsset::Resolve<UPaperSprite>(SpritePath);
				if (!SpriteAsset)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"frame\") -> sprite not found: %s. Pass a valid /Game/... PaperSprite path."), *SpritePath));
					return sol::lua_nil;
				}
			}

			FPaperFlipbookKeyFrame NewFrame;
			NewFrame.Sprite = SpriteAsset;
			NewFrame.FrameRun = FMath::Max(1, FrameRun);

			// Use FScopedFlipbookMutator for safe mutation
			{
				FScopedFlipbookMutator Mutator(Flipbook);
				Flipbook->Modify();

				if (InsertIndex > 0 && InsertIndex <= Mutator.KeyFrames.Num())
				{
					Mutator.KeyFrames.Insert(NewFrame, InsertIndex - 1);
				}
				else
				{
					Mutator.KeyFrames.Add(NewFrame);
				}
			}

			Flipbook->MarkPackageDirty();

			Session.Log(FString::Printf(TEXT("[OK] add(\"frame\", sprite=%s, frame_run=%d) -> %d key frames"),
				*SpritePath, FrameRun, Flipbook->GetNumKeyFrames()));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// remove("frame", index)
		// ================================================================
		AssetObj.set_function("remove", [WeakFlipbook, &Session](sol::table /*self*/,
			const std::string& Type, int Index,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("remove")); return sol::lua_nil; }

			FString FType = NeoLuaStr::ToFString(Type);
			if (!FType.Equals(TEXT("frame"), ESearchCase::IgnoreCase))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> unknown type. Valid: frame"), *FType));
				return sol::lua_nil;
			}

			int32 ZeroIndex = Index - 1;

			if (!Flipbook->IsValidKeyFrameIndex(ZeroIndex))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"frame\", %d) -> index out of range (count=%d)"),
					Index, Flipbook->GetNumKeyFrames()));
				return sol::lua_nil;
			}

			{
				FScopedFlipbookMutator Mutator(Flipbook);
				Flipbook->Modify();
				Mutator.KeyFrames.RemoveAt(ZeroIndex);
			}

			Flipbook->MarkPackageDirty();

			Session.Log(FString::Printf(TEXT("[OK] remove(\"frame\", %d) -> %d remaining"),
				Index, Flipbook->GetNumKeyFrames()));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// configure(type, id, params)
		//
		// Only index-based collection ops live here. For plain UPROPERTY writes
		// (FramesPerSecond, CollisionSource, DefaultMaterial) use asset:set(...)
		// — the engine's UPaperFlipbook::PostEditChangeProperty already fires the
		// TComponentReregisterContext<UPaperFlipbookComponent> (PaperFlipbook.cpp:122).
		// ================================================================
		AssetObj.set_function("configure", [WeakFlipbook, &Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::table Params,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("configure")); return sol::lua_nil; }

			FString FType = NeoLuaStr::ToFString(Type);

			// ---- configure("frame", index, {...}) — index-based collection op ----
			if (FType.Equals(TEXT("frame"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<int>())
				{
					Session.Log(TEXT("[FAIL] configure(\"frame\") -> 1-based index required, e.g. configure(\"frame\", 1, {sprite=\"/Game/S_F02\", frame_run=2})"));
					return sol::lua_nil;
				}

				int32 ZeroIndex = Id.as<int>() - 1;
				if (!Flipbook->IsValidKeyFrameIndex(ZeroIndex))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"frame\", %d) -> index out of range (count=%d)"),
						Id.as<int>(), Flipbook->GetNumKeyFrames()));
					return sol::lua_nil;
				}

				{
					FScopedFlipbookMutator Mutator(Flipbook);
					Flipbook->Modify();

					FPaperFlipbookKeyFrame& KF = Mutator.KeyFrames[ZeroIndex];

					sol::optional<std::string> SpriteOpt = Params.get<sol::optional<std::string>>("sprite");
					if (SpriteOpt.has_value())
					{
						if (UPaperSprite* SpriteAsset = NeoLuaAsset::Resolve<UPaperSprite>(NeoLuaStr::ToFStringOpt(SpriteOpt)))
						{
							KF.Sprite = SpriteAsset;
						}
					}

					sol::optional<int> RunOpt = Params.get<sol::optional<int>>("frame_run");
					if (RunOpt.has_value())
					{
						KF.FrameRun = FMath::Max(1, RunOpt.value());
					}
				}

				Flipbook->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] configure(\"frame\", %d)"), Id.as<int>()));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(
				TEXT("[FAIL] configure(\"%s\") -> only \"frame\" is supported here. For UPROPERTY writes use flipbook:set(\"PropertyName\", value) — e.g. flipbook:set(\"FramesPerSecond\", \"24\"), flipbook:set(\"CollisionSource\", \"FirstFrameCollision\"), flipbook:set(\"DefaultMaterial\", \"/Game/Mat\")."),
				*FType));
			return sol::lua_nil;
		});

		// ================================================================
		// get_sprite_at_time(time, clamp?)
		// ================================================================
		AssetObj.set_function("get_sprite_at_time", [WeakFlipbook, &Session](sol::table /*self*/,
			double Time, sol::optional<bool> ClampOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("get_sprite_at_time")); return sol::lua_nil; }

			bool bClamp = ClampOpt.value_or(false);
			UPaperSprite* SpriteAt = Flipbook->GetSpriteAtTime(static_cast<float>(Time), bClamp);
			if (!SpriteAt)
			{
				Session.Log(FString::Printf(TEXT("[OK] get_sprite_at_time(%.3f) -> None"), Time));
				return sol::lua_nil;
			}

			sol::table Result = Lua.create_table();
			Result["sprite"] = TCHAR_TO_UTF8(*SpriteAt->GetPathName());
			Result["key_frame_index"] = Flipbook->GetKeyFrameIndexAtTime(static_cast<float>(Time), bClamp) + 1;

			Session.Log(FString::Printf(TEXT("[OK] get_sprite_at_time(%.3f) -> %s"), Time, *SpriteAt->GetName()));
			return Result;
		});

		// ================================================================
		// get_sprite_at_frame(frame)
		// ================================================================
		AssetObj.set_function("get_sprite_at_frame", [WeakFlipbook, &Session](sol::table /*self*/,
			int Frame, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("get_sprite_at_frame")); return sol::lua_nil; }

			UPaperSprite* SpriteAt = Flipbook->GetSpriteAtFrame(Frame);
			if (!SpriteAt)
			{
				Session.Log(FString::Printf(TEXT("[OK] get_sprite_at_frame(%d) -> None"), Frame));
				return sol::lua_nil;
			}

			std::string Path = TCHAR_TO_UTF8(*SpriteAt->GetPathName());
			Session.Log(FString::Printf(TEXT("[OK] get_sprite_at_frame(%d) -> %s"), Frame, *SpriteAt->GetName()));
			return sol::make_object(Lua, Path);
		});

		// ================================================================
		// contains_sprite(path)
		// ================================================================
		AssetObj.set_function("contains_sprite", [WeakFlipbook, &Session](sol::table /*self*/,
			const std::string& SpritePath, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("contains_sprite")); return sol::lua_nil; }

			const FString FSpritePath = NeoLuaAsset::NormalizePath(NeoLuaStr::ToFString(SpritePath));
			UPaperSprite* SpriteAsset = NeoLuaAsset::Resolve<UPaperSprite>(FSpritePath);
			if (!SpriteAsset)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] contains_sprite -> sprite not found: %s. Pass a valid /Game/... PaperSprite path."), *FSpritePath));
				return sol::make_object(Lua, false);
			}

			bool bContains = Flipbook->ContainsSprite(SpriteAsset);
			Session.Log(FString::Printf(TEXT("[OK] contains_sprite(\"%s\") -> %s"),
				*FSpritePath, bContains ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, bContains);
		});

		// ================================================================
		// find_socket(name, key_frame_index) -> {location, rotation, scale}
		//
		// key_frame_index is 1-BASED to match every other flipbook verb
		// (add/remove/configure("frame"), list("frames"), get_sprite_at_time
		// which all return/accept 1-based). Engine FindSocket itself is 0-based,
		// so we convert before forwarding.
		// ================================================================
		AssetObj.set_function("find_socket", [WeakFlipbook, &Session](sol::table /*self*/,
			const std::string& NameStr, int KeyFrameIndex, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("find_socket")); return sol::lua_nil; }

			const int32 ZeroIndex = KeyFrameIndex - 1;
			if (!Flipbook->IsValidKeyFrameIndex(ZeroIndex))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] find_socket(\"%s\", %d) -> key frame index out of range (valid: 1..%d)"),
					UTF8_TO_TCHAR(NameStr.c_str()), KeyFrameIndex, Flipbook->GetNumKeyFrames()));
				return sol::lua_nil;
			}

			const FName SocketName(UTF8_TO_TCHAR(NameStr.c_str()));
			FTransform OutXf;
			const bool bOk = Flipbook->FindSocket(SocketName, ZeroIndex, OutXf);
			if (!bOk)
			{
				Session.Log(FString::Printf(TEXT("[OK] find_socket(\"%s\", %d) -> not found"),
					*SocketName.ToString(), KeyFrameIndex));
				return sol::lua_nil;
			}

			Session.Log(FString::Printf(TEXT("[OK] find_socket(\"%s\", %d)"),
				*SocketName.ToString(), KeyFrameIndex));
			return sol::make_object(Lua, MakeTransformTable(Lua, OutXf));
		});

		// ================================================================
		// does_socket_exist(name) -> bool
		// ================================================================
		AssetObj.set_function("does_socket_exist", [WeakFlipbook, &Session](sol::table /*self*/,
			const std::string& NameStr, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("does_socket_exist")); return sol::lua_nil; }

			const FName SocketName(UTF8_TO_TCHAR(NameStr.c_str()));
			const bool bExists = Flipbook->DoesSocketExist(SocketName);
			Session.Log(FString::Printf(TEXT("[OK] does_socket_exist(\"%s\") -> %s"),
				*SocketName.ToString(), bExists ? TEXT("true") : TEXT("false")));
			return sol::make_object(Lua, bExists);
		});

		// ================================================================
		// get_render_bounds()
		// ================================================================
		AssetObj.set_function("get_render_bounds", [WeakFlipbook, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("get_render_bounds")); return sol::lua_nil; }

			sol::table Result = NeoLuaPaper2DGeom::MakeBoundsTable(Lua, Flipbook->GetRenderBounds());
			Session.Log(TEXT("[OK] get_render_bounds()"));
			return Result;
		});

		// ================================================================
		// invalidate_cached_data()
		//
		// Engine's FScopedFlipbookMutator destructor calls InvalidateCachedData
		// after every add/remove/configure("frame"), which covers the normal
		// caller flow. But a caller mutating KeyFrames via reflection (e.g.
		// flipbook:set("KeyFrames[0].FrameRun", "3")) won't go through the
		// mutator — they'd see stale GetNumFrames/GetTotalDuration. Expose the
		// engine call standalone so callers can force a cache rebuild.
		// ================================================================
		AssetObj.set_function("invalidate_cached_data", [WeakFlipbook, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperFlipbook* Flipbook = WeakFlipbook.Get();
			if (!Flipbook) { LogStale(Session, TEXT("invalidate_cached_data")); return sol::lua_nil; }

			Flipbook->InvalidateCachedData();
			Session.Log(TEXT("[OK] invalidate_cached_data() -> cached totals rebuilt"));
			return sol::make_object(Lua, true);
		});
	});

	// ==================================================================
	// _enrich_paper_sprite_atlas  (UPaperSpriteAtlas - experimental)
	// ==================================================================
	Lua.set_function("_enrich_paper_sprite_atlas", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);
		UPaperSpriteAtlas* AtlasRaw = NeoLuaAsset::Resolve<UPaperSpriteAtlas>(FPath);
		if (!AtlasRaw) return;

		TWeakObjectPtr<UPaperSpriteAtlas> WeakAtlas(AtlasRaw);

		AssetObj["_help_text"] =
			"PaperSpriteAtlas enrichment (experimental):\n"
			"\n"
			"info() -> description, max_width, max_height, padding, padding_type,\n"
			"  mip_count, compression_settings, filter, slot_count, texture_count,\n"
			"  built_width, built_height, built_padding, incremental_builds, guid\n"
			"list(\"slots\") -> sprite placements in atlas\n"
			"list(\"textures\") -> generated atlas textures\n"
			"\n"
			"Properties are set through the generic reflection API:\n"
			"  atlas:set(\"MaxWidth\", \"2048\")\n"
			"  atlas:set(\"MaxHeight\", \"2048\")\n"
			"  atlas:set(\"Padding\", \"2\")\n"
			"  atlas:set(\"PaddingType\", \"DilateBorder\")    -- or \"PadWithZero\"\n"
			"  atlas:set(\"MipCount\", \"1\")\n"
			"  atlas:set(\"CompressionSettings\", \"TC_Default\")\n"
			"  atlas:set(\"Filter\", \"TF_Default\")\n"
			"  atlas:set(\"AtlasDescription\", \"my atlas\")\n"
			"  atlas:set(\"bRebuildAtlas\", \"true\")          -- triggers the atlas builder\n";

		// info()
		AssetObj.set_function("info", [WeakAtlas, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSpriteAtlas* Atlas = WeakAtlas.Get();
			if (!Atlas) { LogStale(Session, TEXT("info")); return sol::lua_nil; }

			sol::table Result = Lua.create_table();
#if WITH_EDITORONLY_DATA
			Result["description"] = TCHAR_TO_UTF8(*Atlas->AtlasDescription);
			Result["max_width"] = Atlas->MaxWidth;
			Result["max_height"] = Atlas->MaxHeight;
			Result["mip_count"] = Atlas->MipCount;
			Result["padding"] = Atlas->Padding;
			Result["padding_type"] = (Atlas->PaddingType == EPaperSpriteAtlasPadding::DilateBorder) ? "DilateBorder" : "PadWithZero";

			// Texture compression + filter enums, resolved via UEnum reflection
			// so we don't have to maintain a ~30-entry switch for every TextureCompressionSettings value.
			Result["compression_settings"] = TCHAR_TO_UTF8(*EnumValueName(Atlas->CompressionSettings.GetValue()));
			Result["filter"] = TCHAR_TO_UTF8(*EnumValueName(Atlas->Filter.GetValue()));

			Result["slot_count"] = Atlas->AtlasSlots.Num();
			Result["texture_count"] = Atlas->GeneratedTextures.Num();
			Result["built_width"] = Atlas->BuiltWidth;
			Result["built_height"] = Atlas->BuiltHeight;
			Result["built_padding"] = Atlas->BuiltPadding;
			Result["incremental_builds"] = Atlas->NumIncrementalBuilds;
			Result["guid"] = TCHAR_TO_UTF8(*Atlas->AtlasGUID.ToString());
#endif
			Session.Log(TEXT("[OK] info() -> PaperSpriteAtlas"));
			return Result;
		});

		// list(type)
		AssetObj.set_function("list", [WeakAtlas, &Session](sol::table Self,
			sol::optional<std::string> TypeOpt, sol::optional<sol::table>,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperSpriteAtlas* Atlas = WeakAtlas.Get();
			if (!Atlas) { LogStale(Session, TEXT("list")); return sol::lua_nil; }
			FString FType = NeoLuaStr::ToFStringOpt(TypeOpt, TEXT("all"));

			if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				sol::protected_function InfoFn = Self["info"];
				if (InfoFn.valid()) return InfoFn(Self);
				return sol::lua_nil;
			}

#if WITH_EDITORONLY_DATA
			if (FType.Equals(TEXT("slots"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Atlas->AtlasSlots.Num(); ++i)
				{
					const FPaperSpriteAtlasSlot& Slot = Atlas->AtlasSlots[i];
					sol::table E = Lua.create_table();
					E["index"] = i + 1;
					E["sprite"] = Slot.SpriteRef.IsNull() ? "None" : TCHAR_TO_UTF8(*Slot.SpriteRef.ToString());
					E["atlas_index"] = Slot.AtlasIndex;
					E["x"] = Slot.X;
					E["y"] = Slot.Y;
					E["width"] = Slot.Width;
					E["height"] = Slot.Height;
					Result[i + 1] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"slots\") -> %d"), Atlas->AtlasSlots.Num()));
				return Result;
			}

			if (FType.Equals(TEXT("textures"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("texture"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < Atlas->GeneratedTextures.Num(); ++i)
				{
					sol::table E = Lua.create_table();
					E["index"] = i + 1;
					E["path"] = Atlas->GeneratedTextures[i] ? TCHAR_TO_UTF8(*Atlas->GeneratedTextures[i]->GetPathName()) : "None";
					Result[i + 1] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"textures\") -> %d"), Atlas->GeneratedTextures.Num()));
				return Result;
			}
#endif

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: slots, textures"), *FType));
			return sol::lua_nil;
		});

		// NOTE: no configure() here — all UPaperSpriteAtlas fields are plain UPROPERTYs
		// reachable via atlas:set("PropertyName", value), e.g.
		//   atlas:set("MaxWidth", "2048"), atlas:set("PaddingType", "PadWithZero"),
		//   atlas:set("bRebuildAtlas", "true")
		// Setting bRebuildAtlas via :set fires PostEditChangeProperty, which the atlas
		// builder hooks onto.
	});

	// ==================================================================
	// _enrich_paper_terrain_material  (UPaperTerrainMaterial)
	// ==================================================================
	Lua.set_function("_enrich_paper_terrain_material", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);
		UPaperTerrainMaterial* TerrainMatRaw = NeoLuaAsset::Resolve<UPaperTerrainMaterial>(FPath);
		if (!TerrainMatRaw) return;

		TWeakObjectPtr<UPaperTerrainMaterial> WeakTerrainMat(TerrainMatRaw);

		AssetObj["_help_text"] =
			"PaperTerrainMaterial enrichment:\n"
			"\n"
			"info() -> rule_count, interior_fill, rules summary\n"
			"list(\"rules\") -> all terrain rules with caps, body sprites, angles, description\n"
			"\n"
			"Plain properties via the generic reflection API:\n"
			"  terrain_mat:set(\"InteriorFill\", \"/Game/MySprite\")\n"
			"\n"
			"add(\"rule\", {start_cap=\"/Game/...\", end_cap=\"/Game/...\",\n"
			"  body={\"/Game/S1\",\"/Game/S2\"}, description=\"Slope\",\n"
			"  min_angle=0, max_angle=360,\n"
			"  collision=true, collision_offset=0, draw_order=0})\n"
			"remove(\"rule\", index) -> 1-based\n"
			"configure(\"rule\", 1, {min_angle=0, max_angle=180, collision=true,\n"
			"  body={\"/Game/S3\",\"/Game/S4\"}, description=\"updated\"})\n";

		// info()
		AssetObj.set_function("info", [WeakTerrainMat, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperTerrainMaterial* TerrainMat = WeakTerrainMat.Get();
			if (!TerrainMat) { LogStale(Session, TEXT("info")); return sol::lua_nil; }

			sol::table Result = Lua.create_table();
			Result["rule_count"] = TerrainMat->Rules.Num();
			Result["interior_fill"] = TerrainMat->InteriorFill ? TCHAR_TO_UTF8(*TerrainMat->InteriorFill->GetPathName()) : "None";

			sol::table Rules = Lua.create_table();
			for (int32 i = 0; i < TerrainMat->Rules.Num(); ++i)
			{
				const FPaperTerrainMaterialRule& Rule = TerrainMat->Rules[i];
				sol::table R = Lua.create_table();
				R["index"] = i + 1;
				R["start_cap"] = Rule.StartCap ? TCHAR_TO_UTF8(*Rule.StartCap->GetPathName()) : "None";
				R["end_cap"] = Rule.EndCap ? TCHAR_TO_UTF8(*Rule.EndCap->GetPathName()) : "None";
				R["body_count"] = Rule.Body.Num();
				R["min_angle"] = Rule.MinimumAngle;
				R["max_angle"] = Rule.MaximumAngle;
				R["collision"] = Rule.bEnableCollision;
				R["collision_offset"] = Rule.CollisionOffset;
				R["draw_order"] = Rule.DrawOrder;
#if WITH_EDITORONLY_DATA
				R["description"] = TCHAR_TO_UTF8(*Rule.Description.ToString());
#endif
				Rules[i + 1] = R;
			}
			Result["rules"] = Rules;

			Session.Log(FString::Printf(TEXT("[OK] info() -> %d rules"), TerrainMat->Rules.Num()));
			return Result;
		});

		// list("rules")
		AssetObj.set_function("list", [WeakTerrainMat, &Session](sol::table Self,
			sol::optional<std::string> TypeOpt, sol::optional<sol::table>,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperTerrainMaterial* TerrainMat = WeakTerrainMat.Get();
			if (!TerrainMat) { LogStale(Session, TEXT("list")); return sol::lua_nil; }
			FString FType = NeoLuaStr::ToFStringOpt(TypeOpt, TEXT("all"));

			if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				sol::protected_function InfoFn = Self["info"];
				if (InfoFn.valid()) return InfoFn(Self);
				return sol::lua_nil;
			}

			if (FType.Equals(TEXT("rules"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("rule"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < TerrainMat->Rules.Num(); ++i)
				{
					const FPaperTerrainMaterialRule& Rule = TerrainMat->Rules[i];
					sol::table R = Lua.create_table();
					R["index"] = i + 1;
					R["start_cap"] = Rule.StartCap ? TCHAR_TO_UTF8(*Rule.StartCap->GetPathName()) : "None";
					R["end_cap"] = Rule.EndCap ? TCHAR_TO_UTF8(*Rule.EndCap->GetPathName()) : "None";
					R["min_angle"] = Rule.MinimumAngle;
					R["max_angle"] = Rule.MaximumAngle;
					R["collision"] = Rule.bEnableCollision;
					R["collision_offset"] = Rule.CollisionOffset;
					R["draw_order"] = Rule.DrawOrder;
#if WITH_EDITORONLY_DATA
					R["description"] = TCHAR_TO_UTF8(*Rule.Description.ToString());
#endif

					sol::table BodySprites = Lua.create_table();
					for (int32 b = 0; b < Rule.Body.Num(); ++b)
					{
						BodySprites[b + 1] = Rule.Body[b] ? TCHAR_TO_UTF8(*Rule.Body[b]->GetPathName()) : "None";
					}
					R["body"] = BodySprites;
					Result[i + 1] = R;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"rules\") -> %d"), TerrainMat->Rules.Num()));
				return Result;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: rules"), *FType));
			return sol::lua_nil;
		});

		// add("rule", {...})
		AssetObj.set_function("add", [WeakTerrainMat, &Session](sol::table /*self*/,
			const std::string& Type, sol::optional<sol::table> Params,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperTerrainMaterial* TerrainMat = WeakTerrainMat.Get();
			if (!TerrainMat) { LogStale(Session, TEXT("add")); return sol::lua_nil; }
			FString FType = NeoLuaStr::ToFString(Type);

			if (!FType.Equals(TEXT("rule"), ESearchCase::IgnoreCase))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> unknown type. Valid: rule"), *FType));
				return sol::lua_nil;
			}
			if (!Params.has_value())
			{
				Session.Log(TEXT("[FAIL] add(\"rule\") -> params required. Pass {start_cap=\"/Game/S_Start\", end_cap=\"/Game/S_End\", body={\"/Game/S_Body\"}, min_angle=0, max_angle=360, collision=true, collision_offset=0, draw_order=0, description=\"...\"}."));
				return sol::lua_nil;
			}

			sol::table P = Params.value();
			FPaperTerrainMaterialRule NewRule;

			if (auto V = P.get<sol::optional<std::string>>("start_cap"))
			{
				NewRule.StartCap = NeoLuaAsset::Resolve<UPaperSprite>(NeoLuaStr::ToFStringOpt(V));
			}
			if (auto V = P.get<sol::optional<std::string>>("end_cap"))
			{
				NewRule.EndCap = NeoLuaAsset::Resolve<UPaperSprite>(NeoLuaStr::ToFStringOpt(V));
			}

			if (auto BodyOpt = P.get<sol::optional<sol::table>>("body"))
			{
				for (auto& Pair : BodyOpt.value())
				{
					if (Pair.second.is<std::string>())
					{
						if (UPaperSprite* BodySprite = NeoLuaAsset::Resolve<UPaperSprite>(NeoLuaStr::ToFString(Pair.second.as<std::string>())))
						{
							NewRule.Body.Add(BodySprite);
						}
					}
				}
			}

			NewRule.MinimumAngle = static_cast<float>(P.get_or("min_angle", 0.0));
			NewRule.MaximumAngle = static_cast<float>(P.get_or("max_angle", 360.0));
			NewRule.bEnableCollision = P.get_or("collision", true);
			NewRule.CollisionOffset = static_cast<float>(P.get_or("collision_offset", 0.0));
			NewRule.DrawOrder = P.get_or("draw_order", 0);

#if WITH_EDITORONLY_DATA
			if (auto V = P.get<sol::optional<std::string>>("description"))
			{
				NewRule.Description = FText::FromString(NeoLuaStr::ToFStringOpt(V));
			}
#endif

			TerrainMat->Modify();
			FProperty* RulesProp = TerrainMat->GetClass()->FindPropertyByName(TEXT("Rules"));
			if (RulesProp) TerrainMat->PreEditChange(RulesProp);
			TerrainMat->Rules.Add(NewRule);
			TerrainMat->MarkPackageDirty();
			if (RulesProp)
			{
				FPropertyChangedEvent Event(RulesProp, EPropertyChangeType::ArrayAdd);
				TerrainMat->PostEditChangeProperty(Event);
			}

			Session.Log(FString::Printf(TEXT("[OK] add(\"rule\") -> %d rules total"), TerrainMat->Rules.Num()));
			return sol::make_object(Lua, true);
		});

		// remove("rule", index)
		AssetObj.set_function("remove", [WeakTerrainMat, &Session](sol::table /*self*/,
			const std::string& Type, int Index,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperTerrainMaterial* TerrainMat = WeakTerrainMat.Get();
			if (!TerrainMat) { LogStale(Session, TEXT("remove")); return sol::lua_nil; }

			FString FType = NeoLuaStr::ToFString(Type);
			if (!FType.Equals(TEXT("rule"), ESearchCase::IgnoreCase))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> unknown type. Valid: rule"), *FType));
				return sol::lua_nil;
			}

			int32 ZeroIndex = Index - 1;
			if (ZeroIndex < 0 || ZeroIndex >= TerrainMat->Rules.Num())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"rule\", %d) -> index out of range (count=%d)"),
					Index, TerrainMat->Rules.Num()));
				return sol::lua_nil;
			}

			TerrainMat->Modify();
			FProperty* RulesPropR = TerrainMat->GetClass()->FindPropertyByName(TEXT("Rules"));
			if (RulesPropR) TerrainMat->PreEditChange(RulesPropR);
			TerrainMat->Rules.RemoveAt(ZeroIndex);
			TerrainMat->MarkPackageDirty();
			if (RulesPropR)
			{
				FPropertyChangedEvent Event(RulesPropR, EPropertyChangeType::ArrayRemove);
				TerrainMat->PostEditChangeProperty(Event);
			}

			Session.Log(FString::Printf(TEXT("[OK] remove(\"rule\", %d) -> %d remaining"), Index, TerrainMat->Rules.Num()));
			return sol::make_object(Lua, true);
		});

		// configure("rule", index, {...}) — only index-based collection op.
		// Plain properties (InteriorFill) go through terrain_mat:set("InteriorFill", "/Game/...").
		AssetObj.set_function("configure", [WeakTerrainMat, &Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::table Params,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UPaperTerrainMaterial* TerrainMat = WeakTerrainMat.Get();
			if (!TerrainMat) { LogStale(Session, TEXT("configure")); return sol::lua_nil; }
			FString FType = NeoLuaStr::ToFString(Type);

			if (FType.Equals(TEXT("rule"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<int>())
				{
					Session.Log(TEXT("[FAIL] configure(\"rule\") -> 1-based index required, e.g. configure(\"rule\", 1, {min_angle=0, max_angle=180})"));
					return sol::lua_nil;
				}
				int32 ZeroIndex = Id.as<int>() - 1;
				if (ZeroIndex < 0 || ZeroIndex >= TerrainMat->Rules.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"rule\", %d) -> index out of range (count=%d)"),
						Id.as<int>(), TerrainMat->Rules.Num()));
					return sol::lua_nil;
				}

				TerrainMat->Modify();
				FPaperTerrainMaterialRule& Rule = TerrainMat->Rules[ZeroIndex];

				if (auto V = Params.get<sol::optional<double>>("min_angle")) Rule.MinimumAngle = static_cast<float>(V.value());
				if (auto V = Params.get<sol::optional<double>>("max_angle")) Rule.MaximumAngle = static_cast<float>(V.value());
				if (auto V = Params.get<sol::optional<bool>>("collision")) Rule.bEnableCollision = V.value();
				if (auto V = Params.get<sol::optional<double>>("collision_offset")) Rule.CollisionOffset = static_cast<float>(V.value());
				if (auto V = Params.get<sol::optional<int>>("draw_order")) Rule.DrawOrder = V.value();
				if (auto V = Params.get<sol::optional<std::string>>("start_cap"))
					Rule.StartCap = NeoLuaAsset::Resolve<UPaperSprite>(NeoLuaStr::ToFStringOpt(V));
				if (auto V = Params.get<sol::optional<std::string>>("end_cap"))
					Rule.EndCap = NeoLuaAsset::Resolve<UPaperSprite>(NeoLuaStr::ToFStringOpt(V));

				if (auto BodyOpt = Params.get<sol::optional<sol::table>>("body"))
				{
					Rule.Body.Reset();
					for (auto& Pair : BodyOpt.value())
					{
						if (Pair.second.is<std::string>())
						{
							if (UPaperSprite* BodySprite = NeoLuaAsset::Resolve<UPaperSprite>(NeoLuaStr::ToFString(Pair.second.as<std::string>())))
							{
								Rule.Body.Add(BodySprite);
							}
						}
					}
				}

#if WITH_EDITORONLY_DATA
				if (auto V = Params.get<sol::optional<std::string>>("description"))
				{
					Rule.Description = FText::FromString(NeoLuaStr::ToFStringOpt(V));
				}
#endif

				TerrainMat->MarkPackageDirty();
				FProperty* RulesPropC = TerrainMat->GetClass()->FindPropertyByName(TEXT("Rules"));
				if (RulesPropC)
				{
					FPropertyChangedEvent Event(RulesPropC, EPropertyChangeType::ValueSet);
					TerrainMat->PostEditChangeProperty(Event);
				}
				Session.Log(FString::Printf(TEXT("[OK] configure(\"rule\", %d)"), Id.as<int>()));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(
				TEXT("[FAIL] configure(\"%s\") -> only \"rule\" is supported here. For UPROPERTY writes use terrain_mat:set(\"PropertyName\", value) — e.g. terrain_mat:set(\"InteriorFill\", \"/Game/MySprite\")."),
				*FType));
			return sol::lua_nil;
		});
	});

	// ==================================================================
	// Standalone utilities: slice_sprite_sheet, auto_flipbooks
	// ==================================================================

	// slice_sprite_sheet(texture_path) -> auto-detect sprite rectangles from a texture
	Lua.set_function("slice_sprite_sheet", [&Session](const std::string& TexturePath, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		const FString FTexPath = NeoLuaAsset::NormalizePath(NeoLuaStr::ToFString(TexturePath));
		UTexture2D* Texture = NeoLuaAsset::Resolve<UTexture2D>(FTexPath);
		if (!Texture)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] slice_sprite_sheet -> texture not found: %s. Pass a valid /Game/... UTexture2D path."), *FTexPath));
			return sol::lua_nil;
		}

#if WITH_EDITOR
		TArray<FIntRect> Rects;
		UPaperSprite::ExtractRectsFromTexture(Texture, Rects);

		sol::table Result = Lua.create_table();
		for (int32 i = 0; i < Rects.Num(); ++i)
		{
			sol::table R = Lua.create_table();
			R["index"] = i + 1;
			R["x"] = Rects[i].Min.X;
			R["y"] = Rects[i].Min.Y;
			R["width"] = Rects[i].Width();
			R["height"] = Rects[i].Height();
			Result[i + 1] = R;
		}

		Session.Log(FString::Printf(TEXT("[OK] slice_sprite_sheet(\"%s\") -> %d regions detected"), *FTexPath, Rects.Num()));
		return Result;
#else
		Session.Log(TEXT("[FAIL] slice_sprite_sheet -> editor only. Run this in an editor Lua session, not a cooked/runtime context."));
		return sol::lua_nil;
#endif
	});

	// auto_flipbooks(sprite_paths) -> group sprites by name pattern into flipbook groups
	Lua.set_function("auto_flipbooks", [&Session](sol::table SpritePaths, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		TArray<UPaperSprite*> Sprites;
		TArray<FString> Names;

		for (auto& Pair : SpritePaths)
		{
			if (!Pair.second.is<std::string>()) continue;
			UPaperSprite* Sprite = NeoLuaAsset::Resolve<UPaperSprite>(NeoLuaStr::ToFString(Pair.second.as<std::string>()));
			if (Sprite)
			{
				Sprites.Add(Sprite);
				Names.Add(Sprite->GetName());
			}
		}

		if (Sprites.Num() == 0)
		{
			Session.Log(TEXT("[FAIL] auto_flipbooks -> no valid sprites found. Pass an array of PaperSprite asset paths, e.g. {\"/Game/Run_01\", \"/Game/Run_02\"}."));
			return sol::lua_nil;
		}

		TMap<FString, TArray<UPaperSprite*>> FlipbookMap;
		FPaperFlipbookHelpers::ExtractFlipbooksFromSprites(FlipbookMap, Sprites, Names);

		sol::table Result = Lua.create_table();
		int32 Idx = 1;
		for (auto& KV : FlipbookMap)
		{
			sol::table Group = Lua.create_table();
			Group["name"] = TCHAR_TO_UTF8(*KV.Key);

			sol::table SpriteList = Lua.create_table();
			for (int32 i = 0; i < KV.Value.Num(); ++i)
			{
				SpriteList[i + 1] = KV.Value[i] ? TCHAR_TO_UTF8(*KV.Value[i]->GetPathName()) : "None";
			}
			Group["sprites"] = SpriteList;
			Group["count"] = KV.Value.Num();
			Result[Idx++] = Group;
		}

		Session.Log(FString::Printf(TEXT("[OK] auto_flipbooks -> %d groups from %d sprites"), FlipbookMap.Num(), Sprites.Num()));
		return Result;
	});
}

namespace NSAIPaper2DExtension
{
	const TArray<FLuaFunctionDoc>& GetPaperSpriteLuaDocs()
	{
		return PaperSpriteDocs;
	}

	void BindPaperSpriteLua(sol::state& Lua, FLuaSessionData& Session)
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("Paper2D")))
		{
			Session.Log(TEXT("[WARN] Paper2D plugin is not loaded. Enable it in Edit > Plugins to use this feature."));
			return;
		}
		BindPaperSprite(Lua, Session);
	}
}

#endif
