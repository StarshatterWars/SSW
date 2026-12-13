#include "Modules/ModuleManager.h"
#if WITH_NSAI_NANITEASSEMBLY_INTEGRATION
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "NaniteAssemblyBinding.h"
class FNSAINaniteAssemblyModule : public IModuleInterface
{
public:
    void StartupModule() override
    {
        FNeoStackExtensionDescriptor D;
        D.ExtensionId = TEXT("neostack.naniteassembly");
        D.DisplayName = TEXT("Nanite Assembly");
        D.ModuleName = TEXT("NSAI_NaniteAssembly_Integration");
        D.Vendor = TEXT("Betide Studio"); D.Version = TEXT("0.1.0");
        D.Category = TEXT("integration"); D.Description = TEXT("Build Nanite Assembly static meshes from instanced parts.");
        D.State = ENeoStackExtensionState::Active;
        auto& Registrar = FNeoStackExtensionRegistrar::Get();
        Registrar.RegisterExtension(D);
        Registrar.RegisterLuaBinding(D.ExtensionId, TEXT("NaniteAssembly"),
            TArray<FLuaFunctionDoc>(NSAINaniteAssemblyExtension::GetNaniteAssemblyLuaDocs()),
            FLuaBindingFunc::CreateStatic(&NSAINaniteAssemblyExtension::BindNaniteAssemblyLua));
    }
    void ShutdownModule() override { FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(TEXT("neostack.naniteassembly")); }
};
#else
class FNSAINaniteAssemblyModule : public IModuleInterface {};
#endif
IMPLEMENT_MODULE(FNSAINaniteAssemblyModule, NSAI_NaniteAssembly_Integration)
