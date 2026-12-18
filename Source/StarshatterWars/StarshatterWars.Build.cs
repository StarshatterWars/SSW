// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class StarshatterWars : ModuleRules
{
    public StarshatterWars(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        bUseRTTI = false;

        // UAT reads this receipt when staging. Match the headless cook profile
        // without applying the profile to the editor, client or arena server.
        if (Target.Type == TargetType.Server && Target.Name == "FractalVerse")
            AdditionalPropertiesForReceipt.Add("CustomConfig", "FractalVerse");

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "InputCore",
            "EnhancedInput",
            "Slate",
            "SlateCore",
            "UMG",
            "MediaAssets",
            "LevelSequence",
            "MovieScene",
            "MovieSceneTracks",
            "AudioMixer",
            "CommonUI",
            "CoreOnline",
            "OnlineSubsystem",
            "OnlineSubsystemUtils",
            "ProceduralMeshComponent",
        });

        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "Niagara",
            "NiagaraCore",
            "IKRig",
            "AnimationCore",
            "GameplayTags",
            "PoseSearch",
            "Mover",
            "RenderCore",
            "ImageCore",
            "PhysicsCore",
            "Chaos",
            "RHI",
            "DeveloperSettings",
            "Json",
            "JsonUtilities",
            "HTTP",
            "OnlineSubsystemEOS",
            "EOSShared",
            "EOSSDK",
            "WorldScapeCore",
            "WorldScapeVolume",
            // WorldScapeRoot.h includes these modules' generated headers.
            "WorldScapeCommon",
            "WorldScapeNoise",
            "WorldScapeFoliages",
        });

        bool bBriefingNarration = Target.Type != TargetType.Server &&
            (Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Linux ||
             Target.Platform == UnrealTargetPlatform.LinuxArm64 || Target.Platform == UnrealTargetPlatform.Mac);
        PrivateDefinitions.Add("WITH_SSW_BRIEFING_NARRATION=" + (bBriefingNarration ? "1" : "0"));
        if (bBriefingNarration)
            PrivateDependencyModuleNames.Add("TextToSpeech");

        // The supplied Vortex Pack currently declares Win64 and Mac support.
        if (Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Mac)
            PrivateDependencyModuleNames.Add("ProceduralVortexTunnel");

        // WorldScapeRoot.h includes PCUtils.h only under WITH_EDITOR.
        if (Target.Type == TargetType.Editor)
        {
            PrivateDependencyModuleNames.Add("WorldScapeEditor");
            PrivateDependencyModuleNames.Add("MovieSceneCapture");
        }

        bool bPlatformAvatars = Target.Platform == UnrealTargetPlatform.Win64 && Target.Type != TargetType.Server;
        PublicDefinitions.Add("SSW_STEAM_AVATARS=" + (bPlatformAvatars ? "1" : "0"));
        if (bPlatformAvatars)
            AddEngineThirdPartyPrivateStaticDependencies(Target, "Steamworks");

        // Vorbis rules token exists in UE 5.6:
        AddEngineThirdPartyPrivateStaticDependencies(Target, "Vorbis");

        string EnginePath = Path.GetFullPath(Target.RelativeEnginePath);

        // Vorbis headers:
        PublicSystemIncludePaths.Add(Path.Combine(
            EnginePath, "Source", "ThirdParty", "Vorbis", "libvorbis-1.3.2", "include"));

        // Ogg headers (auto-detect version folder):
        string OggRoot = Path.Combine(EnginePath, "Source", "ThirdParty", "Ogg");
        if (Directory.Exists(OggRoot))
        {
            // Find a folder like "libogg-1.x.x"
            string[] Candidates = Directory.GetDirectories(OggRoot, "libogg-*");
            if (Candidates.Length > 0)
            {
                // Pick the first match (good enough; usually only one)
                string OggInclude = Path.Combine(Candidates[0], "include");
                PublicSystemIncludePaths.Add(OggInclude);
            }
        }

        PrivateIncludePaths.AddRange(new string[]
        {
            Path.Combine(ModuleDirectory, "System"),
            Path.Combine(ModuleDirectory, "Player"),
            Path.Combine(ModuleDirectory, "Hyper"),
            Path.Combine(ModuleDirectory, "Planners"),
            Path.Combine(ModuleDirectory, "Environment"),
            Path.Combine(ModuleDirectory, "Screen"),
            Path.Combine(ModuleDirectory, "Ship"),
            Path.Combine(ModuleDirectory, "Sim"),
            Path.Combine(ModuleDirectory, "AIAgent"),
            Path.Combine(ModuleDirectory, "Game"),
            Path.Combine(ModuleDirectory, "View"),
            Path.Combine(ModuleDirectory, "Display"),
            Path.Combine(ModuleDirectory, "Manager"),
            Path.Combine(ModuleDirectory, "Design"),
            Path.Combine(ModuleDirectory, "Levels"),
            Path.Combine(ModuleDirectory, "Actors"),
            Path.Combine(ModuleDirectory, "Campaign"),
            Path.Combine(ModuleDirectory, "Util"),
            Path.Combine(ModuleDirectory, "Combat"),
            Path.Combine(ModuleDirectory, "Mission"),
        });

        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[]
            {
                "UnrealEd",
                "DataTableEditor",   // depending on UE version; safe to include
                "EditorSubsystem",
                "AssetRegistry",
                "Projects"
            });
        }
    }
}
