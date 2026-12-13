#include "Extensions/NeoStackLegacyExtensionMigration.h"

#include "Dom/JsonObject.h"
#include "Extensions/NeoStackIntegrationTypes.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	FString CanonicalDirectory(FString Path)
	{
		Path = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeDirectoryName(Path);
		return Path;
	}

	bool IsUnderRoot(const FString& Candidate, const FString& Root)
	{
		const FString CanonicalCandidate = CanonicalDirectory(Candidate);
		FString CanonicalRoot = CanonicalDirectory(Root);
		CanonicalRoot += TEXT("/");
		return CanonicalCandidate.StartsWith(CanonicalRoot, ESearchCase::IgnoreCase)
			|| CanonicalCandidate.Equals(CanonicalRoot.LeftChop(1), ESearchCase::IgnoreCase);
	}

	FString PowerShellLiteral(FString Value)
	{
		Value.ReplaceInline(TEXT("'"), TEXT("''"));
		return FString::Printf(TEXT("'%s'"), *Value);
	}

	FString ShellLiteral(FString Value)
	{
		Value.ReplaceInline(TEXT("'"), TEXT("'\"'\"'"));
		return FString::Printf(TEXT("'%s'"), *Value);
	}

	bool LoadJsonObject(const FString& Path, TSharedPtr<FJsonObject>& OutObject)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			return false;
		}
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), OutObject) && OutObject.IsValid();
	}

	bool DescriptorQualifies(
		const FString& DescriptorPath,
		const FNeoStackIntegrationDescriptor& Integration,
		const TArray<FString>& ApprovedRoots)
	{
		const FString Directory = FPaths::GetPath(DescriptorPath);
		bool bApprovedPath = false;
		for (const FString& Root : ApprovedRoots)
		{
			bApprovedPath |= IsUnderRoot(Directory, Root);
		}
		if (!bApprovedPath || !FPaths::GetBaseFilename(DescriptorPath).Equals(Integration.LegacyPluginName, ESearchCase::IgnoreCase))
		{
			return false;
		}

		TSharedPtr<FJsonObject> Descriptor;
		if (!LoadJsonObject(DescriptorPath, Descriptor))
		{
			return false;
		}
		FString Category;
		if (!Descriptor->TryGetStringField(TEXT("Category"), Category) || Category != TEXT("NeoExtensions"))
		{
			return false;
		}

		bool bHasExpectedModule = false;
		const TArray<TSharedPtr<FJsonValue>>* Modules = nullptr;
		if (Descriptor->TryGetArrayField(TEXT("Modules"), Modules) && Modules)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Modules)
			{
				const TSharedPtr<FJsonObject> Module = Value.IsValid() ? Value->AsObject() : nullptr;
				FString Name;
				bHasExpectedModule |= Module.IsValid() && Module->TryGetStringField(TEXT("Name"), Name)
					&& Name.Equals(Integration.LegacyModuleName.ToString(), ESearchCase::IgnoreCase);
			}
		}

		bool bDependsOnCore = false;
		const TArray<TSharedPtr<FJsonValue>>* Plugins = nullptr;
		if (Descriptor->TryGetArrayField(TEXT("Plugins"), Plugins) && Plugins)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Plugins)
			{
				const TSharedPtr<FJsonObject> Plugin = Value.IsValid() ? Value->AsObject() : nullptr;
				FString Name;
				bDependsOnCore |= Plugin.IsValid() && Plugin->TryGetStringField(TEXT("Name"), Name)
					&& Name.Equals(TEXT("NeoStackAI"), ESearchCase::IgnoreCase);
			}
		}
		return bHasExpectedModule && bDependsOnCore;
	}
}

bool FNeoStackLegacyExtensionMigration::DetectAndStage(
	const TArray<FNeoStackIntegrationDescriptor>& Integrations,
	FString& OutMessage)
{
	TArray<FString> LegacyDirectories;
	FString Error;
	if (!FindLegacyInstalls(Integrations, LegacyDirectories, Error))
	{
		OutMessage = Error;
		return true;
	}
	if (LegacyDirectories.IsEmpty())
	{
		OutMessage.Reset();
		return false;
	}

	TSet<FString> LegacyPluginNames;
	for (const FNeoStackIntegrationDescriptor& Integration : Integrations)
	{
		LegacyPluginNames.Add(Integration.LegacyPluginName);
	}
	if (!RemoveLegacyProjectReferences(LegacyPluginNames, Error))
	{
		OutMessage = FString::Printf(TEXT("Legacy extensions found, but project descriptor cleanup failed: %s"), *Error);
		return true;
	}
	if (!WriteCleanupArtifacts(LegacyDirectories, Error))
	{
		OutMessage = FString::Printf(TEXT("Legacy extensions found, but cleanup staging failed: %s"), *Error);
		return true;
	}

	OutMessage = FString::Printf(
		TEXT("%d legacy extension installation(s) will be quarantined after the editor exits. Restart the editor to activate folded integrations."),
		LegacyDirectories.Num());
	return true;
}

bool FNeoStackLegacyExtensionMigration::PrepareForCoreUpdate(
	const TArray<FNeoStackIntegrationDescriptor>& Integrations,
	TArray<FString>& OutLegacyDirectories,
	FString& OutQuarantineRoot,
	FString& OutError) const
{
	if (!FindLegacyInstalls(Integrations, OutLegacyDirectories, OutError))
	{
		return false;
	}
	if (OutLegacyDirectories.IsEmpty())
	{
		OutQuarantineRoot.Reset();
		return true;
	}

	TSet<FString> LegacyPluginNames;
	for (const FNeoStackIntegrationDescriptor& Integration : Integrations)
	{
		LegacyPluginNames.Add(Integration.LegacyPluginName);
	}
	if (!RemoveLegacyProjectReferences(LegacyPluginNames, OutError))
	{
		return false;
	}

	const FString Stamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
	OutQuarantineRoot = FPaths::Combine(
		FPaths::ProjectSavedDir(),
		TEXT("NeoStackAI/LegacyExtensionQuarantine"),
		Stamp + TEXT("-core-update"));
	return true;
}

bool FNeoStackLegacyExtensionMigration::FindLegacyInstalls(
	const TArray<FNeoStackIntegrationDescriptor>& Integrations,
	TArray<FString>& OutDirectories,
	FString& OutError) const
{
	const FString ProjectDir = CanonicalDirectory(FPaths::ProjectDir());
	if (ProjectDir.IsEmpty())
	{
		OutError = TEXT("Project directory is unavailable.");
		return false;
	}
	return FindLegacyInstallsInProject(ProjectDir, Integrations, OutDirectories, OutError);
}

bool FNeoStackLegacyExtensionMigration::FindLegacyInstallsInProject(
	const FString& ProjectDirectory,
	const TArray<FNeoStackIntegrationDescriptor>& Integrations,
	TArray<FString>& OutDirectories,
	FString& OutError)
{
	OutDirectories.Reset();
	const FString ProjectDir = CanonicalDirectory(ProjectDirectory);
	if (ProjectDir.IsEmpty())
	{
		OutError = TEXT("Project directory is unavailable.");
		return false;
	}

	const FString ExtensionsRoot = FPaths::Combine(ProjectDir, TEXT("Plugins/NeoExtensions"));
	const FString SavedStagingRoot = FPaths::Combine(ProjectDir, TEXT("Saved/NSAI_Extensions"));
	const FString ProjectPluginsRoot = FPaths::Combine(ProjectDir, TEXT("Plugins"));
	TArray<FString> DescriptorPaths;
	IFileManager& Files = IFileManager::Get();
	if (Files.DirectoryExists(*ExtensionsRoot))
	{
		Files.FindFilesRecursive(DescriptorPaths, *ExtensionsRoot, TEXT("*.uplugin"), true, false, true);
	}
	if (Files.DirectoryExists(*SavedStagingRoot))
	{
		Files.FindFilesRecursive(DescriptorPaths, *SavedStagingRoot, TEXT("*.uplugin"), true, false, false);
	}

	for (const FNeoStackIntegrationDescriptor& Integration : Integrations)
	{
		const FString DirectDirectory = FPaths::Combine(ProjectPluginsRoot, Integration.LegacyPluginName);
		const FString DirectDescriptor = FPaths::Combine(DirectDirectory, Integration.LegacyPluginName + TEXT(".uplugin"));
		if (Files.FileExists(*DirectDescriptor))
		{
			DescriptorPaths.Add(DirectDescriptor);
		}

		TArray<FString> BackupDirectories;
		Files.FindFiles(BackupDirectories, *FPaths::Combine(ProjectPluginsRoot, Integration.LegacyPluginName + TEXT(".backup-*")), false, true);
		for (const FString& BackupName : BackupDirectories)
		{
			const FString BackupDescriptor = FPaths::Combine(ProjectPluginsRoot, BackupName, Integration.LegacyPluginName + TEXT(".uplugin"));
			if (Files.FileExists(*BackupDescriptor))
			{
				DescriptorPaths.Add(BackupDescriptor);
			}
		}
	}

	TMap<FString, const FNeoStackIntegrationDescriptor*> IntegrationByPlugin;
	for (const FNeoStackIntegrationDescriptor& Integration : Integrations)
	{
		IntegrationByPlugin.Add(Integration.LegacyPluginName.ToLower(), &Integration);
	}
	for (const FString& DescriptorPath : DescriptorPaths)
	{
		const FString PluginName = FPaths::GetBaseFilename(DescriptorPath);
		const FNeoStackIntegrationDescriptor* const* Integration = IntegrationByPlugin.Find(PluginName.ToLower());
		if (!Integration)
		{
			continue;
		}
		const FString DescriptorDirectory = CanonicalDirectory(FPaths::GetPath(DescriptorPath));
		TArray<FString> ApprovedRoots = { ExtensionsRoot, SavedStagingRoot };
		const FString DirectRoot = FPaths::Combine(ProjectPluginsRoot, (*Integration)->LegacyPluginName);
		if (DescriptorDirectory.Equals(CanonicalDirectory(DirectRoot), ESearchCase::IgnoreCase)
			|| FPaths::GetCleanFilename(DescriptorDirectory).StartsWith((*Integration)->LegacyPluginName + TEXT(".backup-"), ESearchCase::IgnoreCase))
		{
			ApprovedRoots.Add(DescriptorDirectory);
		}
		if (DescriptorQualifies(DescriptorPath, **Integration, ApprovedRoots))
		{
			OutDirectories.AddUnique(DescriptorDirectory);
		}
	}
	return true;
}

bool FNeoStackLegacyExtensionMigration::RemoveLegacyProjectReferences(
	const TSet<FString>& LegacyPluginNames,
	FString& OutError) const
{
	const FString ProjectFile = FPaths::GetProjectFilePath();
	if (ProjectFile.IsEmpty() || !IFileManager::Get().FileExists(*ProjectFile))
	{
		return true;
	}
	bool bChanged = false;
	if (!RemoveLegacyProjectReferencesFromFile(ProjectFile, LegacyPluginNames, bChanged, OutError))
	{
		return false;
	}
	if (bChanged && !IProjectManager::Get().LoadProjectFile(ProjectFile))
	{
		OutError = TEXT("Project descriptor was saved but could not be reloaded in memory.");
		return false;
	}
	return true;
}

bool FNeoStackLegacyExtensionMigration::RemoveLegacyProjectReferencesFromFile(
	const FString& ProjectFile,
	const TSet<FString>& LegacyPluginNames,
	bool& bOutChanged,
	FString& OutError)
{
	bOutChanged = false;
	if (ProjectFile.IsEmpty() || !IFileManager::Get().FileExists(*ProjectFile))
	{
		return true;
	}

	TSharedPtr<FJsonObject> Project;
	if (!LoadJsonObject(ProjectFile, Project))
	{
		OutError = FString::Printf(TEXT("Unable to parse project descriptor: %s"), *ProjectFile);
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Plugins = nullptr;
	if (!Project->TryGetArrayField(TEXT("Plugins"), Plugins) || Plugins == nullptr)
	{
		return true;
	}

	TArray<TSharedPtr<FJsonValue>> FilteredPlugins;
	bool bChanged = false;
	for (const TSharedPtr<FJsonValue>& Value : *Plugins)
	{
		const TSharedPtr<FJsonObject> Plugin = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Name;
		const bool bLegacy = Plugin.IsValid() && Plugin->TryGetStringField(TEXT("Name"), Name) && LegacyPluginNames.Contains(Name);
		bChanged |= bLegacy;
		if (!bLegacy)
		{
			FilteredPlugins.Add(Value);
		}
	}
	if (!bChanged)
	{
		return true;
	}
	bOutChanged = true;
	Project->SetArrayField(TEXT("Plugins"), FilteredPlugins);

	FString Serialized;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Serialized);
	if (!FJsonSerializer::Serialize(Project.ToSharedRef(), Writer))
	{
		OutError = TEXT("Unable to serialize the cleaned project descriptor.");
		return false;
	}
	const FString TempFile = ProjectFile + TEXT(".neostack-fold.tmp");
	if (!FFileHelper::SaveStringToFile(Serialized, *TempFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("Unable to write temporary project descriptor: %s"), *TempFile);
		return false;
	}
	TSharedPtr<FJsonObject> ValidationObject;
	if (!LoadJsonObject(TempFile, ValidationObject))
	{
		IFileManager::Get().Delete(*TempFile, false, true);
		OutError = TEXT("Temporary project descriptor failed validation.");
		return false;
	}
	if (!IFileManager::Get().Move(*ProjectFile, *TempFile, true, true, false, true))
	{
		IFileManager::Get().Delete(*TempFile, false, true);
		OutError = TEXT("Atomic project descriptor replacement failed.");
		return false;
	}
	return true;
}

bool FNeoStackLegacyExtensionMigration::WriteCleanupArtifacts(
	const TArray<FString>& LegacyDirectories,
	FString& OutError) const
{
	const FString Stamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
	const FString MigrationRoot = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI/Migration"), Stamp);
	const FString QuarantineRoot = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI/LegacyExtensionQuarantine"), Stamp);
	if (!IFileManager::Get().MakeDirectory(*MigrationRoot, true))
	{
		OutError = FString::Printf(TEXT("Unable to create migration directory: %s"), *MigrationRoot);
		return false;
	}

	TSharedRef<FJsonObject> Manifest = MakeShared<FJsonObject>();
	Manifest->SetNumberField(TEXT("schemaVersion"), 1);
	Manifest->SetNumberField(TEXT("editorPid"), FPlatformProcess::GetCurrentProcessId());
	Manifest->SetStringField(TEXT("quarantineRoot"), QuarantineRoot);
	TArray<TSharedPtr<FJsonValue>> Sources;
	for (const FString& Directory : LegacyDirectories)
	{
		Sources.Add(MakeShared<FJsonValueString>(Directory));
	}
	Manifest->SetArrayField(TEXT("sources"), Sources);
	FString ManifestText;
	FJsonSerializer::Serialize(Manifest, TJsonWriterFactory<>::Create(&ManifestText));
	const FString ManifestPath = FPaths::Combine(MigrationRoot, TEXT("migration.json"));
	if (!FFileHelper::SaveStringToFile(ManifestText, *ManifestPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = TEXT("Unable to write migration manifest.");
		return false;
	}

	const uint32 EditorPid = FPlatformProcess::GetCurrentProcessId();
#if PLATFORM_WINDOWS
	FString Script = TEXT("$ErrorActionPreference = 'Continue'\r\n");
	Script += FString::Printf(TEXT("$editorPid = %u\r\n"), EditorPid);
	Script += FString::Printf(TEXT("$quarantine = %s\r\n"), *PowerShellLiteral(QuarantineRoot));
	Script += FString::Printf(TEXT("$log = %s\r\n"), *PowerShellLiteral(FPaths::Combine(MigrationRoot, TEXT("cleanup.log"))));
	Script += TEXT("while (Get-Process -Id $editorPid -ErrorAction SilentlyContinue) { Start-Sleep -Milliseconds 500 }\r\n");
	Script += TEXT("New-Item -ItemType Directory -Force -LiteralPath $quarantine | Out-Null\r\n");
	for (const FString& Directory : LegacyDirectories)
	{
		Script += FString::Printf(TEXT("$source = %s\r\n"), *PowerShellLiteral(Directory));
		Script += TEXT("if (Test-Path -LiteralPath $source) { try { $leaf = Split-Path -Leaf $source; $dest = Join-Path $quarantine $leaf; if (Test-Path -LiteralPath $dest) { $dest += '-' + [guid]::NewGuid().ToString('N') }; Move-Item -LiteralPath $source -Destination $dest -ErrorAction Stop; Add-Content -LiteralPath $log -Value ('MOVED ' + $source + ' -> ' + $dest) } catch { Add-Content -LiteralPath $log -Value ('REFUSED ' + $source + ': ' + $_.Exception.Message) } }\r\n");
	}
	const FString ScriptPath = FPaths::Combine(MigrationRoot, TEXT("cleanup.ps1"));
	if (!FFileHelper::SaveStringToFile(Script, *ScriptPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = TEXT("Unable to write migration cleanup script.");
		return false;
	}
	const FString Params = FString::Printf(TEXT("-NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"%s\""), *ScriptPath);
	const FProcHandle Process = FPlatformProcess::CreateProc(TEXT("powershell.exe"), *Params, true, true, true, nullptr, 0, *MigrationRoot, nullptr);
#else
	FString Script = TEXT("#!/bin/sh\nset +e\n");
	Script += FString::Printf(TEXT("editor_pid=%u\n"), EditorPid);
	Script += FString::Printf(TEXT("quarantine=%s\n"), *ShellLiteral(QuarantineRoot));
	Script += FString::Printf(TEXT("log=%s\n"), *ShellLiteral(FPaths::Combine(MigrationRoot, TEXT("cleanup.log"))));
	Script += TEXT("while kill -0 \"$editor_pid\" 2>/dev/null; do sleep 1; done\nmkdir -p \"$quarantine\"\n");
	for (const FString& Directory : LegacyDirectories)
	{
		Script += FString::Printf(TEXT("source=%s\n"), *ShellLiteral(Directory));
		Script += TEXT("if [ -e \"$source\" ]; then leaf=$(basename \"$source\"); dest=\"$quarantine/$leaf\"; [ -e \"$dest\" ] && dest=\"$dest-$(date +%s)\"; if mv \"$source\" \"$dest\"; then echo \"MOVED $source -> $dest\" >> \"$log\"; else echo \"REFUSED $source\" >> \"$log\"; fi; fi\n");
	}
	const FString ScriptPath = FPaths::Combine(MigrationRoot, TEXT("cleanup.sh"));
	if (!FFileHelper::SaveStringToFile(Script, *ScriptPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = TEXT("Unable to write migration cleanup script.");
		return false;
	}
	const FString Params = FString::Printf(TEXT("%s"), *ShellLiteral(ScriptPath));
	const FProcHandle Process = FPlatformProcess::CreateProc(TEXT("/bin/sh"), *Params, true, true, true, nullptr, 0, *MigrationRoot, nullptr);
#endif
	if (!Process.IsValid())
	{
		OutError = TEXT("Unable to launch migration cleanup process.");
		return false;
	}
	return true;
}
