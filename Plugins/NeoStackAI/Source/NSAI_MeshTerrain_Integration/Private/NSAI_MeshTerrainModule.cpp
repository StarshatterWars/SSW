#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif

#include "Modules/ModuleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformMisc.h"

#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "MeshTerrainExtensionBinding.h"
#include "MeshTerrainAssetsBinding.h"
#include "MeshTerrainBuildBinding.h"
#include "MeshTerrainEditBinding.h"
#include "MeshTerrainImportBinding.h"
#include "MeshTerrainConversionBinding.h"
#include "MeshTerrainNativeFillJobs.h"

namespace
{
    const TCHAR* MeshTerrainExtensionId = TEXT("neostack.mesh-terrain");
}

class FNSAIMeshTerrainModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        if(FParse::Param(FCommandLine::Get(),TEXT("NeoStackMeshWorker")))
        {
            NSAIMeshTerrainNativeFillJobs::RunWorkerFromCommandLine();
            return;
        }
        FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
        FNeoStackExtensionDescriptor Descriptor;
        Descriptor.ExtensionId = MeshTerrainExtensionId;
        Descriptor.DisplayName = TEXT("Mesh Terrain");
        Descriptor.ModuleName = TEXT("NSAI_MeshTerrain_Integration");
        Descriptor.Vendor = TEXT("Betide Studio");
        Descriptor.Version = TEXT("0.1.0");
        Descriptor.Category = TEXT("integration");
        Descriptor.Description = TEXT("Inspect and author Mesh Partition terrain, modifiers and definition assets.");
        Descriptor.bIsBuiltIn = false;
        Descriptor.Tags = { TEXT("lua"), TEXT("terrain"), TEXT("world") };
        Descriptor.State = ENeoStackExtensionState::Active;
        Registrar.RegisterExtension(Descriptor);
        Registrar.RegisterLuaBinding(MeshTerrainExtensionId, TEXT("MeshTerrain"),
            TArray<FLuaFunctionDoc>(NSAIMeshTerrainExtension::GetMeshTerrainLuaDocs()),
            FLuaBindingFunc::CreateStatic(&NSAIMeshTerrainExtension::BindMeshTerrainLua));
        Registrar.RegisterLuaBinding(MeshTerrainExtensionId, TEXT("MeshTerrainAssets"),
            TArray<FLuaFunctionDoc>(NSAIMeshTerrainAssets::GetLuaDocs()),
            FLuaBindingFunc::CreateStatic(&NSAIMeshTerrainAssets::BindLua));
        NSAIMeshTerrainAssets::RegisterCapabilities(Registrar, MeshTerrainExtensionId);
        Registrar.RegisterLuaBinding(MeshTerrainExtensionId, TEXT("MeshTerrainBuild"),
            TArray<FLuaFunctionDoc>(NSAIMeshTerrainBuild::GetLuaDocs()),
            FLuaBindingFunc::CreateStatic(&NSAIMeshTerrainBuild::BindLua));
        Registrar.RegisterLuaBinding(MeshTerrainExtensionId, TEXT("MeshTerrainEdit"),
            TArray<FLuaFunctionDoc>(NSAIMeshTerrainEdit::GetLuaDocs()),
            FLuaBindingFunc::CreateStatic(&NSAIMeshTerrainEdit::BindLua));
        Registrar.RegisterLuaBinding(MeshTerrainExtensionId, TEXT("MeshTerrainImport"),
            TArray<FLuaFunctionDoc>(NSAIMeshTerrainImport::GetLuaDocs()),
            FLuaBindingFunc::CreateStatic(&NSAIMeshTerrainImport::BindLua));
        Registrar.RegisterLuaBinding(MeshTerrainExtensionId, TEXT("MeshTerrainConversion"),
            TArray<FLuaFunctionDoc>(NSAIMeshTerrainConversion::GetLuaDocs()),
            FLuaBindingFunc::CreateStatic(&NSAIMeshTerrainConversion::BindLua));
        Registrar.RegisterLuaBinding(MeshTerrainExtensionId, TEXT("MeshTerrainNativeFillJobs"),
            TArray<FLuaFunctionDoc>(NSAIMeshTerrainNativeFillJobs::GetLuaDocs()),
            FLuaBindingFunc::CreateStatic(&NSAIMeshTerrainNativeFillJobs::BindLua));
    }

    virtual void ShutdownModule() override
    {
        if(FParse::Param(FCommandLine::Get(),TEXT("NeoStackMeshWorker")))return;
        NSAIMeshTerrainNativeFillJobs::Shutdown();
        NSAIMeshTerrainBuild::Shutdown();
        FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(MeshTerrainExtensionId);
    }
};
#else
class FNSAIMeshTerrainModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        if(FParse::Param(FCommandLine::Get(),TEXT("NeoStackMeshWorker")))
            FPlatformMisc::RequestExitWithStatus(false,78,TEXT("Mesh Terrain worker integration is unavailable"));
    }
};
#endif

IMPLEMENT_MODULE(FNSAIMeshTerrainModule, NSAI_MeshTerrain_Integration)
