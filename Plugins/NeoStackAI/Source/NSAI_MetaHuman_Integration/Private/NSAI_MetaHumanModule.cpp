#ifndef WITH_NSAI_METAHUMAN_INTEGRATION
#define WITH_NSAI_METAHUMAN_INTEGRATION 0
#endif
#if WITH_NSAI_METAHUMAN_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "MetaHumanExtensionBinding.h"
#include "MetaHumanPerformanceJobs.h"

namespace
{
	const TCHAR* MetaHumanExtensionId = TEXT("neostack.metahuman");

	FNeoStackExtensionDescriptor BuildMetaHumanDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = MetaHumanExtensionId;
		Descriptor.DisplayName = TEXT("MetaHuman");
		Descriptor.ModuleName = TEXT("NSAI_MetaHuman_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.2.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Edit MetaHuman characters (face, body, makeup, assembly), run MetaHuman Animator Performance processing as pollable jobs with animation export, and export Creator characters (DCC, DNA, geometry, materials, posed DNA on UE 5.8).");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("metahuman"), TEXT("character"), TEXT("animator"), TEXT("export") };
#ifdef NSAI_METAHUMAN_DISABLED
		Descriptor.State = ENeoStackExtensionState::Unavailable;
		Descriptor.StatusMessage = TEXT("Compiled without MetaHuman dependencies.");
#else
		Descriptor.State = ENeoStackExtensionState::Active;
#endif
		return Descriptor;
	}
}

class FNSAI_MetaHumanModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildMetaHumanDescriptor());
		UE_LOG(LogNeoStackAI, Log,
			TEXT("NeoStack MetaHuman: StartupModule for '%s'"),
			MetaHumanExtensionId);

#ifndef NSAI_METAHUMAN_DISABLED
		Registrar.RegisterLuaBinding(
			MetaHumanExtensionId,
			TEXT("MetaHuman"),
			TArray<FLuaFunctionDoc>(NSAIMetaHumanExtension::GetMetaHumanLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMetaHumanExtension::BindMetaHumanLua));
		UE_LOG(LogNeoStackAI, Log,
			TEXT("NeoStack MetaHuman: Lua domain registered for '%s'"),
			MetaHumanExtensionId);
#else
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("NeoStack MetaHuman: extension '%s' started without MetaHuman runtime dependencies"),
			MetaHumanExtensionId);
#endif

		// Performance jobs and Creator export are registered as two
		// extra Lua domains under the same extension id so help("MetaHumanPerformance")
		// and help("MetaHumanExport") list them. Both binders always exist and report a
		// structured "unsupported" error when their engine module is not compiled in.
		Registrar.RegisterLuaBinding(
			MetaHumanExtensionId,
			TEXT("MetaHumanPerformance"),
			TArray<FLuaFunctionDoc>(NSAIMetaHumanExtension::GetMetaHumanPerformanceLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMetaHumanExtension::BindMetaHumanPerformanceLua));
		Registrar.RegisterLuaBinding(
			MetaHumanExtensionId,
			TEXT("MetaHumanExport"),
			TArray<FLuaFunctionDoc>(NSAIMetaHumanExtension::GetMetaHumanExportLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMetaHumanExtension::BindMetaHumanExportLua));
#if defined(NSAI_HAS_METAHUMAN_EXPORT_LIBRARY) && NSAI_HAS_METAHUMAN_EXPORT_LIBRARY
		const TCHAR* ExportLibraryState = TEXT("available (UE 5.8)");
#else
		const TCHAR* ExportLibraryState = TEXT("not compiled in (requires UE 5.8)");
#endif
		UE_LOG(LogNeoStackAI, Log,
			TEXT("NeoStack MetaHuman: Performance jobs %s, Creator export library %s"),
			NSAIMetaHumanPerformanceJobs::IsSupported() ? TEXT("available") : TEXT("not compiled in"),
			ExportLibraryState);
	}

	virtual void ShutdownModule() override
	{
		UE_LOG(LogNeoStackAI, Log,
			TEXT("NeoStack MetaHuman: ShutdownModule for '%s'"),
			MetaHumanExtensionId);
		// Cancel running Performance pipelines and unbind their delegates before the
		// registrar drops the Lua domains.
		NSAIMetaHumanPerformanceJobs::Shutdown();
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(MetaHumanExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_MetaHumanModule, NSAI_MetaHuman_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIMetaHumanIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIMetaHumanIntegrationUnavailableModule, NSAI_MetaHuman_Integration)
#endif
