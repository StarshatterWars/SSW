// Copyright 2026 Betide Studio. All Rights Reserved.
//
// FSpriteGeometryShape ↔ Lua table helpers. Replaces the triplicated shape
// converters for PaperSprite::CollisionGeometry, PaperSprite::RenderGeometry,
// and PaperTileMetadata::CollisionData. Routes box/circle add through the
// engine-provided factories (FSpriteGeometryCollection::AddRectangleShape /
// AddCircleShape) instead of hand-constructing the struct.

#pragma once

#include "CoreMinimal.h"
#include "Math/BoxSphereBounds.h"
#include "SpriteEditorOnlyTypes.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NeoLuaPaper2DGeom
{

// {origin={x,y,z}, extent={x,y,z}, sphere_radius} — shared return shape for every
// get_render_bounds / info().render_bounds call site in the Paper2D bindings.
inline sol::table MakeBoundsTable(sol::state_view Lua, const FBoxSphereBounds& Bounds)
{
	sol::table T = Lua.create_table();

	sol::table Origin = Lua.create_table();
	Origin["x"] = Bounds.Origin.X;
	Origin["y"] = Bounds.Origin.Y;
	Origin["z"] = Bounds.Origin.Z;
	T["origin"] = Origin;

	sol::table Extent = Lua.create_table();
	Extent["x"] = Bounds.BoxExtent.X;
	Extent["y"] = Bounds.BoxExtent.Y;
	Extent["z"] = Bounds.BoxExtent.Z;
	T["extent"] = Extent;

	T["sphere_radius"] = Bounds.SphereRadius;
	return T;
}

// "box" | "circle" | "polygon" → ESpriteShapeType (case-insensitive). Unknown → Box.
inline ESpriteShapeType ParseShapeType(const FString& S)
{
	if (S.Equals(TEXT("circle"),  ESearchCase::IgnoreCase)) return ESpriteShapeType::Circle;
	if (S.Equals(TEXT("polygon"), ESearchCase::IgnoreCase)) return ESpriteShapeType::Polygon;
	return ESpriteShapeType::Box;
}

inline const TCHAR* ShapeTypeName(ESpriteShapeType T)
{
	switch (T)
	{
	case ESpriteShapeType::Circle:  return TEXT("circle");
	case ESpriteShapeType::Polygon: return TEXT("polygon");
	default:                         return TEXT("box");
	}
}

// Emit { index?, type, position={x,y}, size={w,h}, rotation, negative_winding, vertices? }
inline sol::table ShapeToTable(sol::state_view Lua, const FSpriteGeometryShape& Shape)
{
	sol::table E = Lua.create_table();
	E["type"] = TCHAR_TO_UTF8(ShapeTypeName(Shape.ShapeType));

	sol::table Pos = Lua.create_table();
	Pos["x"] = Shape.BoxPosition.X;
	Pos["y"] = Shape.BoxPosition.Y;
	E["position"] = Pos;

	sol::table Size = Lua.create_table();
	Size["w"] = Shape.BoxSize.X;
	Size["h"] = Shape.BoxSize.Y;
	E["size"] = Size;

	E["rotation"] = Shape.Rotation;
	E["negative_winding"] = Shape.bNegativeWinding;

	if (Shape.ShapeType == ESpriteShapeType::Polygon && Shape.Vertices.Num() > 0)
	{
		sol::table Verts = Lua.create_table();
		for (int32 v = 0; v < Shape.Vertices.Num(); ++v)
		{
			sol::table Vert = Lua.create_table();
			Vert["x"] = Shape.Vertices[v].X;
			Vert["y"] = Shape.Vertices[v].Y;
			Vert[1] = Shape.Vertices[v].X;  // sequence form for callers that use V[1]/V[2]
			Vert[2] = Shape.Vertices[v].Y;
			Verts[v + 1] = Vert;
		}
		E["vertices"] = Verts;
	}

	return E;
}

// Parse {type, position?={x,y}, size?={w,h}, rotation?, vertices?=[{x,y}|{[1],[2]}]} into OutShape.
// Defaults: Box, (0,0), (32,32), 0. Returns true if at least a shape type was produced.
inline bool ShapeFromTable(const sol::table& P, FSpriteGeometryShape& OutShape)
{
	const FString ShapeTypeStr = UTF8_TO_TCHAR(P.get_or<std::string>("type", "box").c_str());
	OutShape.ShapeType = ParseShapeType(ShapeTypeStr);

	if (auto PosT = P.get<sol::optional<sol::table>>("position"))
	{
		OutShape.BoxPosition.X = static_cast<float>(PosT.value().get_or("x", 0.0));
		OutShape.BoxPosition.Y = static_cast<float>(PosT.value().get_or("y", 0.0));
	}

	if (auto SzT = P.get<sol::optional<sol::table>>("size"))
	{
		OutShape.BoxSize.X = static_cast<float>(SzT.value().get_or("w", 32.0));
		OutShape.BoxSize.Y = static_cast<float>(SzT.value().get_or("h", 32.0));
	}

	OutShape.Rotation = static_cast<float>(P.get_or("rotation", 0.0));

	if (OutShape.ShapeType == ESpriteShapeType::Polygon)
	{
		if (auto VertsT = P.get<sol::optional<sol::table>>("vertices"))
		{
			for (auto& KV : VertsT.value())
			{
				if (KV.second.is<sol::table>())
				{
					sol::table V = KV.second.as<sol::table>();
					// Accept either {x=, y=} or sequence {[1]=, [2]=}
					double VX = V.get_or("x", V.get_or(1, 0.0));
					double VY = V.get_or("y", V.get_or(2, 0.0));
					OutShape.Vertices.Add(FVector2D(VX, VY));
				}
			}
		}
	}

	return true;
}

// Empty the collection and keep it editable-custom. FSpriteGeometryCollection::Reset()
// switches to TightBoundingBox; a following UPaperSprite::RebuildCollisionData()
// would regenerate a bounds shape instead of preserving the user's empty edit.
inline void ClearCollection(FSpriteGeometryCollection& Collection)
{
	Collection.Shapes.Empty();
	Collection.GeometryType = ESpritePolygonMode::FullyCustom;
}

// Collapse polygons-that-are-really-boxes back to Box shapes and normalise
// the collection. Returns true if something was modified. Wraps
// FSpriteGeometryCollection::ConditionGeometry.
inline bool ConditionCollection(FSpriteGeometryCollection& Collection)
{
	return Collection.ConditionGeometry();
}

// Triangulate every polygon shape (optionally including boxes) into a flat
// array of FVector2D vertices — engine outputs groups of 3 per triangle.
// Returns a Lua sequence of {x, y} points, same ordering as engine output.
inline sol::table TriangulateToTable(sol::state_view Lua, const FSpriteGeometryCollection& Collection, bool bIncludeBoxes)
{
	TArray<FVector2D> Target;
	Collection.Triangulate(Target, bIncludeBoxes);

	sol::table T = Lua.create_table();
	for (int32 i = 0; i < Target.Num(); ++i)
	{
		sol::table P = Lua.create_table();
		P["x"] = Target[i].X;
		P["y"] = Target[i].Y;
		T[i + 1] = P;
	}
	return T;
}

// Add a shape to a collection using the engine-provided factory where possible.
// - Box     → FSpriteGeometryCollection::AddRectangleShape
// - Circle  → FSpriteGeometryCollection::AddCircleShape
// - Polygon → hand-constructed, then ConditionGeometry() to auto-collapse degenerate polygons
//
// Returns the index of the newly added shape, or INDEX_NONE on malformed input.
inline int32 AddShapeFromTable(FSpriteGeometryCollection& Collection, const sol::table& P)
{
	FSpriteGeometryShape ShapeIn;
	if (!ShapeFromTable(P, ShapeIn))
	{
		return INDEX_NONE;
	}

	const int32 PreCount = Collection.Shapes.Num();

	switch (ShapeIn.ShapeType)
	{
	case ESpriteShapeType::Box:
		Collection.AddRectangleShape(ShapeIn.BoxPosition, ShapeIn.BoxSize);
		if (Collection.Shapes.Num() > PreCount)
		{
			Collection.Shapes.Last().Rotation = ShapeIn.Rotation;
		}
		break;

	case ESpriteShapeType::Circle:
		Collection.AddCircleShape(ShapeIn.BoxPosition, ShapeIn.BoxSize);
		if (Collection.Shapes.Num() > PreCount)
		{
			Collection.Shapes.Last().Rotation = ShapeIn.Rotation;
		}
		break;

	case ESpriteShapeType::Polygon:
		Collection.Shapes.Add(ShapeIn);
		Collection.ConditionGeometry();
		break;
	}

	return Collection.Shapes.Num() - 1;
}

}
