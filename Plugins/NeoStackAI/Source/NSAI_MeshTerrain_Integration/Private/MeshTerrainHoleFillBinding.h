#pragma once
#include "Lua/LuaBindingRegistry.h"
#include <sol/forward.hpp>
#include <initializer_list>
namespace NSAIMeshTerrainHoleFill { void BindHoleFillSource(sol::state&,FLuaSessionData&,sol::table&,const FString&); }
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
namespace UE::MeshPartition { class UMeshProviderModifier; }
namespace NSAIMeshTerrainHoleFill
{
enum class EHoleFillMethod { Planar, EarClip3D, Fan, Minimal, Smooth };
enum class ECenterAttributes { BoundaryAverage, NativeDefaults };
struct FCapUV { double ScaleCm=100; FVector2d Offset=FVector2d::ZeroVector; };
struct FHoleFillOptions
{
 EHoleFillMethod Method=EHoleFillMethod::Planar;
 bool PlaneToleranceSpecified=false,CenterAttributesSpecified=false;
 ECenterAttributes CenterAttributes=ECenterAttributes::BoundaryAverage;
 int32 BoundaryEdgeId=INDEX_NONE;
 FVector Origin=FVector::ZeroVector,Normal=FVector::UpVector,XAxis=FVector::ForwardVector;
 double PlaneTolerance=0.01;
 int32 MaterialSlot=0,TriangleGroup=0;
 TMap<FName,int32> PolygroupValues;
 TArray<FCapUV> UVLayers;
 FVector4f Color=FVector4f(1,1,1,1);
};
struct FHoleFillResult
{
 EHoleFillMethod Method=EHoleFillMethod::Planar;
 ECenterAttributes CenterAttributes=ECenterAttributes::BoundaryAverage;
 bool Changed=false,ColorOverlayCreated=false;
 int32 BoundaryVertices=0;
 double MaximumPlaneDeviation=0;
 TArray<int32> AddedTriangleIds,AddedVertexIds;
};
bool FillHoleSource(UE::MeshPartition::UMeshProviderModifier*,const FHoleFillOptions&,
 FLuaSessionData&,FHoleFillResult&,FString& Error);
// Strict shared cap option parsing. ExtraKeys lists additional option names the
// caller consumes itself; every other unknown key refuses. Worker methods
// (minimal/smooth) parse here and are refused by FillHoleSource.
bool ParseCapOptions(sol::table Options,std::initializer_list<const char*> ExtraKeys,FHoleFillOptions& Out,FString& Error);
const TCHAR* MethodName(EHoleFillMethod);
}
#endif
