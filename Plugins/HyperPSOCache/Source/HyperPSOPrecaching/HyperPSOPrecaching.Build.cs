// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

using UnrealBuildTool;

public class HyperPSOPrecaching : ModuleRules
{
	public HyperPSOPrecaching(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"CommonUI",
				"Core",
				"CoreUObject",
				"DeveloperSettings",
				"Engine"
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"MoviePlayer",
				"RenderCore",
				"RHI",
				"Slate",
				"SlateCore"
			});

		if (Target.bBuildEditor)
		{
			// Update the editor/cook packaging settings after automatic project setup.
			PrivateDependencyModuleNames.Add("DeveloperToolSettings");
		}
	}
}
