#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Extensions/NeoStackIntegrationTypes.h"
#include "Extensions/NeoStackLegacyExtensionMigration.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	struct FScopedMigrationFixture
	{
		explicit FScopedMigrationFixture(const FString& InRoot)
			: Root(InRoot)
		{
			IFileManager::Get().MakeDirectory(*Root, true);
		}

		~FScopedMigrationFixture()
		{
			const FString SavedRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
			const FString FixtureRoot = FPaths::ConvertRelativePathToFull(Root);
			if (FixtureRoot.StartsWith(SavedRoot, ESearchCase::IgnoreCase))
			{
				IFileManager::Get().DeleteDirectory(*FixtureRoot, false, true);
			}
		}

		FString Root;
	};

	FNeoStackIntegrationDescriptor MakePcgIntegration()
	{
		FNeoStackIntegrationDescriptor Descriptor;
		Descriptor.ExtensionId = TEXT("neostack.pcg");
		Descriptor.LegacyPluginName = TEXT("NeoStackAI_PCG");
		Descriptor.LegacyModuleName = TEXT("NSAI_PCG");
		Descriptor.ModuleName = TEXT("NSAI_PCG_Integration");
		Descriptor.ModuleType = TEXT("EditorNoCommandlet");
		Descriptor.RequiredPlugins = { TEXT("PCG") };
		Descriptor.MetadataPath = TEXT("PCG/ExtensionUI.json");
		return Descriptor;
	}

	bool WriteLegacyDescriptor(
		const FString& Directory,
		const FString& PluginName,
		const FString& ModuleName,
		const FString& Category = TEXT("NeoExtensions"),
		bool bDependsOnCore = true)
	{
		if (!IFileManager::Get().MakeDirectory(*Directory, true))
		{
			return false;
		}
		const FString CoreDependency = bDependsOnCore
			? TEXT("[{\"Name\":\"NeoStackAI\",\"Enabled\":true}]")
			: TEXT("[]");
		const FString Json = FString::Printf(
			TEXT("{\"FileVersion\":3,\"Category\":\"%s\",\"Modules\":[{\"Name\":\"%s\",\"Type\":\"EditorNoCommandlet\"}],\"Plugins\":%s}"),
			*Category,
			*ModuleName,
			*CoreDependency);
		return FFileHelper::SaveStringToFile(
			Json,
			*FPaths::Combine(Directory, PluginName + TEXT(".uplugin")),
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	bool LoadPluginNames(const FString& ProjectFile, TSet<FString>& OutNames)
	{
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!FFileHelper::LoadFileToString(Text, *ProjectFile)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root)
			|| !Root.IsValid())
		{
			return false;
		}

		const TArray<TSharedPtr<FJsonValue>>* Plugins = nullptr;
		if (!Root->TryGetArrayField(TEXT("Plugins"), Plugins) || !Plugins)
		{
			return true;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Plugins)
		{
			const TSharedPtr<FJsonObject> Plugin = Value.IsValid() ? Value->AsObject() : nullptr;
			FString Name;
			if (Plugin.IsValid() && Plugin->TryGetStringField(TEXT("Name"), Name))
			{
				OutNames.Add(Name);
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackLegacyMigrationDiscoveryTest,
	"NeoStack.IntegrationFold.Migration.DiscoveryAllowlist",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackLegacyMigrationDiscoveryTest::RunTest(const FString& Parameters)
{
	const FString FixtureRoot = FPaths::Combine(
		FPaths::ProjectSavedDir(),
		TEXT("NeoStackAI/Automation"),
		TEXT("LegacyMigration-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FScopedMigrationFixture Fixture(FixtureRoot);
	const FNeoStackIntegrationDescriptor Pcg = MakePcgIntegration();
	const TArray<FNeoStackIntegrationDescriptor> Integrations = { Pcg };

	const FString ExtensionsRoot = FPaths::Combine(FixtureRoot, TEXT("Plugins/NeoExtensions"));
	const FString DirectRoot = FPaths::Combine(FixtureRoot, TEXT("Plugins/NeoStackAI_PCG"));
	const FString BackupRoot = FPaths::Combine(FixtureRoot, TEXT("Plugins/NeoStackAI_PCG.backup-20260719"));
	const FString StagedRoot = FPaths::Combine(FixtureRoot, TEXT("Saved/NSAI_Extensions/NeoStackAI_PCG"));
	TestTrue(TEXT("writes NeoExtensions fixture"), WriteLegacyDescriptor(FPaths::Combine(ExtensionsRoot, TEXT("NeoStackAI_PCG")), Pcg.LegacyPluginName, Pcg.LegacyModuleName.ToString()));
	TestTrue(TEXT("writes direct fixture"), WriteLegacyDescriptor(DirectRoot, Pcg.LegacyPluginName, Pcg.LegacyModuleName.ToString()));
	TestTrue(TEXT("writes backup fixture"), WriteLegacyDescriptor(BackupRoot, Pcg.LegacyPluginName, Pcg.LegacyModuleName.ToString()));
	TestTrue(TEXT("writes staged fixture"), WriteLegacyDescriptor(StagedRoot, Pcg.LegacyPluginName, Pcg.LegacyModuleName.ToString()));

	TestTrue(TEXT("writes wrong-category refusal fixture"), WriteLegacyDescriptor(
		FPaths::Combine(ExtensionsRoot, TEXT("WrongCategory")),
		Pcg.LegacyPluginName,
		Pcg.LegacyModuleName.ToString(),
		TEXT("Other")));
	TestTrue(TEXT("writes wrong-module refusal fixture"), WriteLegacyDescriptor(
		FPaths::Combine(ExtensionsRoot, TEXT("WrongModule")),
		Pcg.LegacyPluginName,
		TEXT("WrongModule")));
	TestTrue(TEXT("writes missing-core refusal fixture"), WriteLegacyDescriptor(
		FPaths::Combine(ExtensionsRoot, TEXT("NoCoreDependency")),
		Pcg.LegacyPluginName,
		Pcg.LegacyModuleName.ToString(),
		TEXT("NeoExtensions"),
		false));
	TestTrue(TEXT("writes excluded ACF fixture"), WriteLegacyDescriptor(
		FPaths::Combine(ExtensionsRoot, TEXT("NeoStackAI_ACF")),
		TEXT("NeoStackAI_ACF"),
		TEXT("NSAI_ACF")));

	TArray<FString> Found;
	FString Error;
	TestTrue(
		TEXT("migration discovery succeeds"),
		FNeoStackLegacyExtensionMigration::FindLegacyInstallsInProject(FixtureRoot, Integrations, Found, Error));
	if (!Error.IsEmpty())
	{
		AddError(Error);
	}
	TestEqual(TEXT("only exact allowlisted fixtures qualify"), Found.Num(), 4);
	TestTrue(TEXT("NeoExtensions install qualifies"), Found.Contains(FPaths::ConvertRelativePathToFull(FPaths::Combine(ExtensionsRoot, TEXT("NeoStackAI_PCG")))));
	TestTrue(TEXT("direct install qualifies"), Found.Contains(FPaths::ConvertRelativePathToFull(DirectRoot)));
	TestTrue(TEXT("backup install qualifies"), Found.Contains(FPaths::ConvertRelativePathToFull(BackupRoot)));
	TestTrue(TEXT("staged install qualifies"), Found.Contains(FPaths::ConvertRelativePathToFull(StagedRoot)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackLegacyMigrationProjectReferenceTest,
	"NeoStack.IntegrationFold.Migration.ProjectReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackLegacyMigrationProjectReferenceTest::RunTest(const FString& Parameters)
{
	const FString FixtureRoot = FPaths::Combine(
		FPaths::ProjectSavedDir(),
		TEXT("NeoStackAI/Automation"),
		TEXT("ProjectReferences-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FScopedMigrationFixture Fixture(FixtureRoot);
	const FString ProjectFile = FPaths::Combine(FixtureRoot, TEXT("Fixture.uproject"));
	const FString ProjectJson = TEXT(
		"{\"FileVersion\":3,\"Plugins\":["
		"{\"Name\":\"NeoStackAI_PCG\",\"Enabled\":true},"
		"{\"Name\":\"PCG\",\"Enabled\":true},"
		"{\"Name\":\"NeoStackAI_ACF\",\"Enabled\":true},"
		"{\"Name\":\"NeoStackAI_BlueprintAssist\",\"Enabled\":false}]}" );
	TestTrue(TEXT("writes project fixture"), FFileHelper::SaveStringToFile(
		ProjectJson,
		*ProjectFile,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));

	bool bChanged = false;
	FString Error;
	TestTrue(
		TEXT("project cleanup succeeds"),
		FNeoStackLegacyExtensionMigration::RemoveLegacyProjectReferencesFromFile(
			ProjectFile,
			{ TEXT("NeoStackAI_PCG") },
			bChanged,
			Error));
	TestTrue(TEXT("cleanup reports a mutation"), bChanged);
	if (!Error.IsEmpty())
	{
		AddError(Error);
	}

	TSet<FString> Names;
	TestTrue(TEXT("cleaned project parses"), LoadPluginNames(ProjectFile, Names));
	TestFalse(TEXT("legacy satellite reference removed"), Names.Contains(TEXT("NeoStackAI_PCG")));
	TestTrue(TEXT("backing engine plugin preserved"), Names.Contains(TEXT("PCG")));
	TestTrue(TEXT("ACF preserved"), Names.Contains(TEXT("NeoStackAI_ACF")));
	TestTrue(TEXT("BlueprintAssist preserved"), Names.Contains(TEXT("NeoStackAI_BlueprintAssist")));

	bChanged = true;
	TestTrue(
		TEXT("cleanup is repeatable"),
		FNeoStackLegacyExtensionMigration::RemoveLegacyProjectReferencesFromFile(
			ProjectFile,
			{ TEXT("NeoStackAI_PCG") },
			bChanged,
			Error));
	TestFalse(TEXT("second cleanup is idempotent"), bChanged);
	return true;
}

#endif
