#pragma once
#include "Lua/LuaBindingRegistry.h"
#include <sol/forward.hpp>
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainNativeFillWorker.h"
namespace NSAIMeshTerrainNativeFillJobs
{
// Versioned bounded request/response transport between the editor and one
// disposable -NeoStackMeshWorker child. Both outputs are unchanged on failure.
struct FRequest
{
 NSAIMeshTerrainNativeFillWorker::FOptions Options;
 TArray<int32> LoopVertices;
 TArray<uint8> MeshWire;
};
struct FResponse
{
 bool bSucceeded=false;
 FString Error;
 TArray<int32> CapTriangles;
 TArray<uint8> MeshWire;
};
bool EncodeRequest(const FRequest&,TArray<uint8>&,FString& Error);
bool DecodeRequest(const TArray<uint8>&,FRequest&,FString& Error);
bool EncodeResponse(const FResponse&,TArray<uint8>&,FString& Error);
bool DecodeResponse(const TArray<uint8>&,FResponse&,FString& Error);
// Absolute UnrealEditor-Cmd.exe beside the running editor, or empty if absent.
FString WorkerExecutable();

const TArray<FLuaFunctionDoc>& GetLuaDocs();
void BindLua(sol::state&,FLuaSessionData&);
sol::object Queue(sol::state&,FLuaSessionData&,const FString& SourcePath,sol::table Options);
void RunWorkerFromCommandLine();
void Shutdown();
}
#endif
