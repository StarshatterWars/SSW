#ifndef WITH_NSAI_GEOMETRYSCRIPTING_INTEGRATION
#define WITH_NSAI_GEOMETRYSCRIPTING_INTEGRATION 0
#endif
#if WITH_NSAI_GEOMETRYSCRIPTING_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "GeometryScriptingExtensionBinding.h"

namespace
{
	const TCHAR* GeometryScriptingExtensionId = TEXT("neostack.geometryscripting");

	FNeoStackExtensionDescriptor BuildGeometryScriptingDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = GeometryScriptingExtensionId;
		Descriptor.DisplayName = TEXT("Geometry Scripting");
		Descriptor.ModuleName = TEXT("NSAI_GeometryScripting_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Generate and edit meshes procedurally — booleans, deformations, and Geometry Script authoring.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("geometry"), TEXT("mesh") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_GeometryScriptingModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildGeometryScriptingDescriptor());
		Registrar.RegisterLuaBinding(
			GeometryScriptingExtensionId,
			TEXT("GeometryScripting"),
			TArray<FLuaFunctionDoc>(NSAIGeometryScriptingExtension::GetGeometryScriptingLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIGeometryScriptingExtension::BindGeometryScriptingLua));

	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(GeometryScriptingExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_GeometryScriptingModule, NSAI_GeometryScripting_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIGeometryScriptingIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIGeometryScriptingIntegrationUnavailableModule, NSAI_GeometryScripting_Integration)
#endif
