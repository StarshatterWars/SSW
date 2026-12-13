// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#include "HyperPSOProjectSetup.h"
#include "Misc/ConfigCacheIni.h"

namespace HyperPSOPrecaching
{
	namespace ProjectSetup
	{
		struct FSetting { const TCHAR* Section; const TCHAR* Key; const TCHAR* Value; };
		static const FSetting EngineDefaults[] = {
			{ TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecaching"), TEXT("1") },
			{ TEXT("/Script/Engine.RendererSettings"), TEXT("r.PSOPrecache.ProxyCreationStrategy"), TEXT("2") },
			{ TEXT("/Script/Engine.RendererSettings"), TEXT("r.SkipDrawOnPSOPrecaching"), TEXT("0") },
			{ TEXT("SystemSettings"), TEXT("r.ShaderPipelineCache.Enabled"), TEXT("1") },
			{ TEXT("SystemSettings"), TEXT("r.ShaderPipelineCache.StartupMode"), TEXT("1") },
			{ TEXT("DevOptions.Shaders"), TEXT("NeedsShaderStableKeys"), TEXT("True") }
		};
		static const FSetting GameDefaults[] = {
			{ TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bShareMaterialShaderCode"), TEXT("True") },
			{ TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bSharedMaterialNativeLibraries"), TEXT("True") }
		};
		static const TCHAR* ProxySections[] = {
			TEXT("/Script/Engine.RendererSettings"), TEXT("SystemSettings"), TEXT("ConsoleVariables")
		};

		static bool MigrateLegacyProxySettings(FConfigCacheIni& Config, const FString& File)
		{
			bool bChanged = false;
			for (const TCHAR* Section : ProxySections)
			{
				FString Ready, Delay, Strategy;
				const bool bHadReady = Config.GetString(Section, TEXT("r.PSOPrecache.ProxyCreationWhenPSOReady"), Ready, File);
				const bool bHadDelay = Config.GetString(Section, TEXT("r.PSOPrecache.ProxyCreationDelayStrategy"), Delay, File);
				if (bHadReady || bHadDelay)
				{
					if (!Config.GetString(Section, TEXT("r.PSOPrecache.ProxyCreationStrategy"), Strategy, File))
					{
						const bool bWait = !bHadReady || Ready.ToBool();
						Config.SetInt(Section, TEXT("r.PSOPrecache.ProxyCreationStrategy"),
							bWait ? (Delay.ToBool() ? 2 : 1) : 0, File);
					}
					Config.RemoveKey(Section, TEXT("r.PSOPrecache.ProxyCreationWhenPSOReady"), File);
					Config.RemoveKey(Section, TEXT("r.PSOPrecache.ProxyCreationDelayStrategy"), File);
					bChanged = true;
				}
			}
			return bChanged;
		}

		static bool SetDefault(FConfigCacheIni& Config, const FString& File, const FSetting& Setting, bool bOverwrite)
		{
			FString Existing;
			if (Config.GetString(Setting.Section, Setting.Key, Existing, File)
				&& (!bOverwrite || Existing == Setting.Value))
			{
				return false;
			}
			Config.SetString(Setting.Section, Setting.Key, Setting.Value, File);
			return true;
		}
	}

	bool ApplyRecommendedConfigDefaults(FConfigCacheIni& Config, const FString& EngineFile,
		const FString& GameFile, bool bOverwriteExisting)
	{
		// UE 5.8 SetString does not create missing config files.
		if (!Config.Find(EngineFile)) { Config.Add(EngineFile, FConfigFile()); }
		if (!Config.Find(GameFile)) { Config.Add(GameFile, FConfigFile()); }
		bool bChanged = ProjectSetup::MigrateLegacyProxySettings(Config, EngineFile);
		for (const auto& Setting : ProjectSetup::EngineDefaults)
		{
			bChanged |= ProjectSetup::SetDefault(Config, EngineFile, Setting, bOverwriteExisting);
		}
		for (const auto& Setting : ProjectSetup::GameDefaults)
		{
			bChanged |= ProjectSetup::SetDefault(Config, GameFile, Setting, bOverwriteExisting);
		}
		return bChanged;
	}

	void SyncRecommendedConfig(FConfigCacheIni& Config, const FString& DefaultEngineFile,
		const FString& DefaultGameFile, const FString& EngineFile, const FString& GameFile, bool bOverwriteExisting)
	{
		if (!Config.Find(EngineFile)) { Config.Add(EngineFile, FConfigFile()); }
		if (!Config.Find(GameFile)) { Config.Add(GameFile, FConfigFile()); }
		ProjectSetup::MigrateLegacyProxySettings(Config, EngineFile);
		for (const auto& Setting : ProjectSetup::EngineDefaults)
		{
			FString Value, Existing;
			if (Config.GetString(Setting.Section, Setting.Key, Value, DefaultEngineFile)
				&& (bOverwriteExisting || !Config.GetString(Setting.Section, Setting.Key, Existing, EngineFile)))
			{
				Config.SetString(Setting.Section, Setting.Key, *Value, EngineFile);
			}
		}
		for (const auto& Setting : ProjectSetup::GameDefaults)
		{
			FString Value;
			if (Config.GetString(Setting.Section, Setting.Key, Value, DefaultGameFile))
			{
				Config.SetString(Setting.Section, Setting.Key, *Value, GameFile);
			}
		}
		for (const TCHAR* Section : ProjectSetup::ProxySections)
		{
			FString Value, Existing;
			if (Config.GetString(Section, TEXT("r.PSOPrecache.ProxyCreationStrategy"), Value, DefaultEngineFile)
				&& (bOverwriteExisting || !Config.GetString(Section, TEXT("r.PSOPrecache.ProxyCreationStrategy"), Existing, EngineFile)))
			{
				Config.SetString(Section, TEXT("r.PSOPrecache.ProxyCreationStrategy"), *Value, EngineFile);
			}
		}
	}
}
