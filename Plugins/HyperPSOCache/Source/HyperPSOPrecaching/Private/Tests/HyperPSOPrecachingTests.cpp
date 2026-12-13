// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HyperPSOStartupCompletion.h"
#include "HyperPSOProjectSetup.h"
#include "HyperPSOPrecachingProjectSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/UnrealType.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHyperPSOLateWorkTest, "Hyper.PSO.Completion.LateWork",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHyperPSOLateWorkTest::RunTest(const FString& Parameters)
{
	FHyperPSOStartupCompletion State;
	TestFalse(TEXT("An empty queue during engine loading cannot finish"), State.Update(5, 0, 0, false, 0.75f, 1, 180));
	TestFalse(TEXT("Even a long asset load cannot consume the PSO timeout"), State.Update(200, 0, 0, false, 0.75f, 1, 180));
	TestFalse(TEXT("The quiet interval starts after engine loading"), State.Update(201, 0, 0, true, 0.75f, 1, 180));
	TestFalse(TEXT("Late PSO work resets that interval"), State.Update(201.5, 0, 20, true, 0.75f, 1, 180));
	TestFalse(TEXT("Finishing work starts a new quiet interval"), State.Update(202, 0, 0, true, 0.75f, 1, 180));
	TestFalse(TEXT("Do not close before the interval ends"), State.Update(202.5, 0, 0, true, 0.75f, 1, 180));
	TestTrue(TEXT("Close after stable completion"), State.Update(203.01, 0, 0, true, 0.75f, 1, 180));
	TestFalse(TEXT("Normal completion is not a timeout"), State.bTimedOut);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHyperPSOBoundedWaitTest, "Hyper.PSO.Completion.BoundedWait",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHyperPSOBoundedWaitTest::RunTest(const FString& Parameters)
{
	FHyperPSOStartupCompletion State;
	TestFalse(TEXT("Pending PSOs initially wait"), State.Update(10, 0, 10, true, 0.75f, 1, 3));
	TestTrue(TEXT("Pending PSOs cannot block indefinitely"), State.Update(13.01, 0, 10, true, 0.75f, 1, 3));
	TestTrue(TEXT("Report a real timeout"), State.bTimedOut);
	for (float InvalidTimeout : { 0.0f, -5.0f, std::numeric_limits<float>::infinity() })
	{
		FHyperPSOStartupCompletion InvalidState;
		InvalidState.Update(0, 0, 5, true, 0.75f, 1, InvalidTimeout);
		TestTrue(TEXT("Invalid timeout falls back to a finite limit"), InvalidState.Update(180.01, 0, 5, true, 0.75f, 1, InvalidTimeout));
	}
	FHyperPSOStartupCompletion Empty;
	TestFalse(TEXT("Zero-work screen still observes its minimum"), Empty.Update(0, 0, 0, true, 0.75f, 0, 180));
	TestTrue(TEXT("Zero-work screen exits normally"), Empty.Update(0.76, 0, 0, true, 0.75f, 0, 180));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHyperPSOAutomaticSetupTest, "Hyper.PSO.Setup.AutomaticAndIdempotent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHyperPSOAutomaticSetupTest::RunTest(const FString& Parameters)
{
	FConfigCacheIni Config(EConfigCacheType::Temporary);
	const FString EngineFile(TEXT("HyperPSOTestEngine.ini"));
	const FString GameFile(TEXT("HyperPSOTestGame.ini"));
	TestTrue(TEXT("Fresh projects receive defaults"), HyperPSOPrecaching::ApplyRecommendedConfigDefaults(Config, EngineFile, GameFile, false));
	int32 Value = 0;
	Config.GetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecaching"), Value, EngineFile);
	TestEqual(TEXT("Runtime PSO precaching enabled"), Value, 1);
	bool bShare = false;
	Config.GetBool(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bShareMaterialShaderCode"), bShare, GameFile);
	TestTrue(TEXT("Shader library packaging enabled"), bShare);
	TestFalse(TEXT("Repeated startup does not dirty the configs"), HyperPSOPrecaching::ApplyRecommendedConfigDefaults(Config, EngineFile, GameFile, false));
	Config.SetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecache.ProxyCreationStrategy"), 1, EngineFile);
	Config.SetString(TEXT("/Script/Engine.Engine"), TEXT("GameViewportClientClassName"), TEXT("/Script/MyGame.MyViewport"), EngineFile);
	Config.SetBool(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bShareMaterialShaderCode"), false, GameFile);
	HyperPSOPrecaching::ApplyRecommendedConfigDefaults(Config, EngineFile, GameFile, false);
	Config.GetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecache.ProxyCreationStrategy"), Value, EngineFile);
	TestEqual(TEXT("Explicit strategy preserved"), Value, 1);
	Config.GetBool(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bShareMaterialShaderCode"), bShare, GameFile);
	TestFalse(TEXT("Explicit packaging choice preserved"), bShare);
	FString Viewport;
	Config.GetString(TEXT("/Script/Engine.Engine"), TEXT("GameViewportClientClassName"), Viewport, EngineFile);
	TestEqual(TEXT("Custom viewport never written by setup"), Viewport, FString(TEXT("/Script/MyGame.MyViewport")));
	TestTrue(TEXT("Explicit restore reapplies defaults"), HyperPSOPrecaching::ApplyRecommendedConfigDefaults(Config, EngineFile, GameFile, true));
	Config.GetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecache.ProxyCreationStrategy"), Value, EngineFile);
	TestEqual(TEXT("Restore uses current UE strategy"), Value, 2);
	Config.Add(TEXT("EffectiveEngine.ini"), FConfigFile());
	Config.SetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecaching"), 0, TEXT("EffectiveEngine.ini"));
	HyperPSOPrecaching::SyncRecommendedConfig(Config, EngineFile, GameFile, TEXT("EffectiveEngine.ini"), TEXT("EffectiveGame.ini"));
	Config.GetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecaching"), Value, TEXT("EffectiveEngine.ini"));
	TestEqual(TEXT("Automatic setup preserves effective platform choices"), Value, 0);
	HyperPSOPrecaching::SyncRecommendedConfig(Config, EngineFile, GameFile, TEXT("EffectiveEngine.ini"), TEXT("EffectiveGame.ini"), true);
	Config.GetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecaching"), Value, TEXT("EffectiveEngine.ini"));
	TestEqual(TEXT("Explicit restore can update the effective config"), Value, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHyperPSOMigrationTest, "Hyper.PSO.Setup.LegacyMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHyperPSOMigrationTest::RunTest(const FString& Parameters)
{
	for (int32 Strategy = 0; Strategy <= 2; ++Strategy)
	{
		FConfigCacheIni Config(EConfigCacheType::Temporary);
		const FString EngineFile(TEXT("HyperPSOMigrationEngine.ini"));
		const FString GameFile(TEXT("HyperPSOMigrationGame.ini"));
		Config.Add(EngineFile, FConfigFile());
		const TCHAR* Section = TEXT("SystemSettings");
		Config.SetInt(Section, TEXT("r.PSOPrecache.ProxyCreationWhenPSOReady"), Strategy == 0 ? 0 : 1, EngineFile);
		Config.SetInt(Section, TEXT("r.PSOPrecache.ProxyCreationDelayStrategy"), Strategy == 2 ? 1 : 0, EngineFile);
		HyperPSOPrecaching::ApplyRecommendedConfigDefaults(Config, EngineFile, GameFile, false);
		int32 Actual = -1;
		Config.GetInt(Section, TEXT("r.PSOPrecache.ProxyCreationStrategy"), Actual, EngineFile);
		TestEqual(TEXT("Legacy behavior preserved"), Actual, Strategy);
		FString Old;
		TestFalse(TEXT("Deprecated ready key removed"), Config.GetString(Section, TEXT("r.PSOPrecache.ProxyCreationWhenPSOReady"), Old, EngineFile));
		TestFalse(TEXT("Deprecated delay key removed"), Config.GetString(Section, TEXT("r.PSOPrecache.ProxyCreationDelayStrategy"), Old, EngineFile));
		HyperPSOPrecaching::SyncRecommendedConfig(Config, EngineFile, GameFile, TEXT("EffectiveEngine.ini"), TEXT("EffectiveGame.ini"));
		Config.GetInt(Section, TEXT("r.PSOPrecache.ProxyCreationStrategy"), Actual, TEXT("EffectiveEngine.ini"));
		TestEqual(TEXT("The current process receives the migrated choice"), Actual, Strategy);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHyperPSOBeginnerSettingsTest, "Hyper.PSO.Settings.BeginnerDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHyperPSOBeginnerSettingsTest::RunTest(const FString& Parameters)
{
	const UHyperPSOPrecachingProjectSettings* Settings = GetDefault<UHyperPSOPrecachingProjectSettings>();
	TestEqual(TEXT("Settings remain under Game"), Settings->GetCategoryName(), FName(TEXT("Game")));
	for (TFieldIterator<FProperty> It(UHyperPSOPrecachingProjectSettings::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_Edit))
		{
			const FString Category = It->GetMetaData(TEXT("Category"));
			TestTrue(*FString::Printf(TEXT("%s is a beginner-facing choice"), *It->GetName()),
				Category == TEXT("Setup") || Category == TEXT("Text") || Category == TEXT("Style"));
		}
	}
	return true;
}

#endif
