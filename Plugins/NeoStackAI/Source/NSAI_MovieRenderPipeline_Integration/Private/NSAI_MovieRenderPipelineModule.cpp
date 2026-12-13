#ifndef WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION
#define WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION 0
#endif
#if WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "MovieRenderPipelineExtensionBinding.h"
#include "MovieRenderGraphBinding.h"

namespace
{
	const TCHAR* MovieRenderPipelineExtensionId = TEXT("neostack.movierenderpipeline");

	FNeoStackExtensionDescriptor BuildMovieRenderPipelineDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = MovieRenderPipelineExtensionId;
		Descriptor.DisplayName = TEXT("Movie Render Queue");
		Descriptor.ModuleName = TEXT("NSAI_MovieRenderPipeline_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.2.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Configure cinematic renders — Movie Render Queue jobs, presets, anti-aliasing, output formats, and Movie Render Graph evaluation, resolution queries and pipeline control.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("render"), TEXT("mrq"), TEXT("mrg") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_MovieRenderPipelineModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildMovieRenderPipelineDescriptor());
		Registrar.RegisterLuaBinding(
			MovieRenderPipelineExtensionId,
			TEXT("MovieRenderQueue"),
			TArray<FLuaFunctionDoc>(NSAIMovieRenderPipelineExtension::GetMovieRenderPipelineLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMovieRenderPipelineExtension::BindMovieRenderPipelineLua));
		// Movie Render Graph: mrg_* globals; graph/job handle methods are attached by the MovieRenderQueue binding.
		Registrar.RegisterLuaBinding(
			MovieRenderPipelineExtensionId,
			TEXT("MovieRenderGraph"),
			TArray<FLuaFunctionDoc>(NSAIMovieRenderGraphExtension::GetMovieRenderGraphLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMovieRenderGraphExtension::BindMovieRenderGraphLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(MovieRenderPipelineExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_MovieRenderPipelineModule, NSAI_MovieRenderPipeline_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIMovieRenderPipelineIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIMovieRenderPipelineIntegrationUnavailableModule, NSAI_MovieRenderPipeline_Integration)
#endif
