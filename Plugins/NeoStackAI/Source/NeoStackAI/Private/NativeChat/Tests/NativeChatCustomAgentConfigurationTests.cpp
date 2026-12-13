// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/CustomAgentConfiguration.h"
#include "NativeChat/NativeChatAgentSetupSettings.h"
#include "ACPSettings.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCustomAgentProjectionTest,
	"NeoStack.NativeChat.Settings.CustomAgentConfiguration.RuntimeProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeCustomAgentProjectionTest::RunTest(const FString&)
{
	FACPAgentSettingsEntry Entry;
	Entry.AgentName = TEXT("Fixture adapter");
	Entry.ExecutablePath.FilePath = TEXT("C:/fixture/adapter.exe");
	Entry.Arguments = {TEXT("--stdio"), TEXT("two words"), TEXT("\"literal quotes\""), TEXT("")};
	Entry.EnvironmentVariables.Add(TEXT("FIXTURE_MODE"), TEXT("dummy-value"));
	Entry.EnvironmentVariables.Add(TEXT("FIXTURE_EMPTY"), TEXT(""));
	Entry.WorkingDirectory.Path = TEXT("C:/fixture/legacy-directory");
	Entry.ApiKey = TEXT("dummy-unused-api-key");
	Entry.ModelId = TEXT("dummy-unused-model");
	FACPAgentConfig Config;
	TestTrue(TEXT("Complete custom entry is admitted by the manager projection"),
		NeoStackCustomAgents::BuildRuntimeConfig(Entry, TEXT("C:/fixture/project"), Config));
	TestTrue(TEXT("Arguments retain boundaries, quotes and empty values"), Config.Arguments == Entry.Arguments);
	TestTrue(TEXT("Explicit environment retains every key and empty value"), Config.EnvironmentVariables.Num() == 2
		&& Config.EnvironmentVariables.FindRef(TEXT("FIXTURE_MODE")) == TEXT("dummy-value")
		&& Config.EnvironmentVariables.Contains(TEXT("FIXTURE_EMPTY")) && Config.EnvironmentVariables.FindRef(TEXT("FIXTURE_EMPTY")).IsEmpty());
	TestEqual(TEXT("Legacy cwd is not presented as applied"), Config.WorkingDirectory, FString(TEXT("C:/fixture/project")));
	TestTrue(TEXT("Unsupported scalar credentials and model do not enter runtime config"), Config.ApiKey.IsEmpty() && Config.ModelId.IsEmpty());
	const TSharedPtr<FJsonObject> Row = NeoStackCustomAgents::MakeRuntimeRow(Config, TEXT("fixture-adapter"));
	if (!TestTrue(TEXT("Production exporter builds an owned row"), Row.IsValid())) return false;
	const auto& Args = Row->GetArrayField(TEXT("arguments"));
	TestEqual(TEXT("All argument slots reach hostd JSON"), Args.Num(), 4);
	for (int32 Index = 0; Index < FMath::Min(Args.Num(), Entry.Arguments.Num()); ++Index)
		TestEqual(TEXT("Argument value reaches hostd unchanged"), Args[Index]->AsString(), Entry.Arguments[Index]);
	const auto Env = Row->GetObjectField(TEXT("environment"));
	TestTrue(TEXT("Environment values reach hostd without interpolation"), Env->GetStringField(TEXT("FIXTURE_MODE")) == TEXT("dummy-value")
		&& Env->HasField(TEXT("FIXTURE_EMPTY")) && Env->GetStringField(TEXT("FIXTURE_EMPTY")).IsEmpty());
	for (const TCHAR* Name : {TEXT("cwd"), TEXT("workingDirectory"), TEXT("apiKey"), TEXT("modelId")})
		TestFalse(TEXT("Unsupported legacy field is absent from the spawn contract"), Row->HasField(Name));
	Entry.Arguments[0] = TEXT("changed-draft");
	Entry.EnvironmentVariables[TEXT("FIXTURE_MODE")] = TEXT("changed-draft");
	TestTrue(TEXT("Manager config owns a snapshot independent of subsequent settings edits"), Config.Arguments[0] == TEXT("--stdio")
		&& Config.EnvironmentVariables[TEXT("FIXTURE_MODE")] == TEXT("dummy-value"));
	Config.Arguments[0] = TEXT("new-config"); Config.EnvironmentVariables[TEXT("FIXTURE_MODE")] = TEXT("new-config");
	TestTrue(TEXT("Exported row owns immutable launch values independent of the next config"), Args[0]->AsString() == TEXT("--stdio")
		&& Env->GetStringField(TEXT("FIXTURE_MODE")) == TEXT("dummy-value"));
	Entry.AgentName.Reset();
	TestFalse(TEXT("Incomplete replacement is rejected"), NeoStackCustomAgents::BuildRuntimeConfig(Entry, TEXT("project"), Config));
	TestTrue(TEXT("Rejected replacement cannot retain the previous executable or arguments"), Config.ExecutablePath.IsEmpty() && Config.Arguments.IsEmpty());
	TestFalse(TEXT("Exporter rejects an empty executable"), NeoStackCustomAgents::MakeRuntimeRow(Config, TEXT("fixture-adapter")).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCustomAgentLegacyFieldsTest,
	"NeoStack.NativeChat.Settings.CustomAgentConfiguration.StoredLegacyFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeCustomAgentLegacyFieldsTest::RunTest(const FString&)
{
	FACPAgentSettingsEntry Entry;
	Entry.AgentName = TEXT("Fixture"); Entry.ExecutablePath.FilePath = TEXT("fixture.exe");
	Entry.WorkingDirectory.Path = TEXT("fixture-private-directory");
	Entry.ApiKey = TEXT("fixture-private-key"); Entry.ModelId = TEXT("fixture-private-model");
	Entry.Arguments = {TEXT("fixture-private-argument")};
	Entry.EnvironmentVariables.Add(TEXT("TOKEN"), TEXT("fixture-private-environment"));
	const FString Description = NeoStackCustomAgents::DescribeStoredOnlyFields(Entry);
	TestTrue(TEXT("Diagnostic names all stored-only fields"), Description.Contains(TEXT("Working directory"))
		&& Description.Contains(TEXT("API key")) && Description.Contains(TEXT("Model ID")));
	TestFalse(TEXT("Diagnostic never includes field values"), Description.Contains(TEXT("fixture-private")));
	const FNativeAgentSetupSnapshot Snapshot = CaptureNativeCustomAgentSetup(Entry, 0, TEXT("fixture-runtime.exe"));
	const FNativeAgentSetupView View = FormatNativeAgentSetup(Snapshot, {});
	TestFalse(TEXT("Setup status does not publish private configuration values"),
		(View.Configuration.ToString() + View.Authentication.ToString() + View.Runtime.ToString() + Snapshot.StoredOnlyFields).Contains(TEXT("fixture-private")));
	TestTrue(TEXT("Setup distinguishes saved edits from current runtime configuration"), View.Configuration.ToString().Contains(TEXT("restart"))
		&& View.Configuration.ToString().Contains(TEXT("not used")));
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	TestTrue(TEXT("Compatibility serialization succeeds"), FJsonObjectConverter::UStructToJsonObject(FACPAgentSettingsEntry::StaticStruct(), &Entry, Json, 0, 0));
	FACPAgentSettingsEntry Restored;
	TestTrue(TEXT("Compatibility deserialization succeeds"), FJsonObjectConverter::JsonObjectToUStruct(Json, FACPAgentSettingsEntry::StaticStruct(), &Restored, 0, 0));
	TestTrue(TEXT("Read-only legacy fields retain their stored data"), Restored.WorkingDirectory.Path == Entry.WorkingDirectory.Path
		&& Restored.ApiKey == Entry.ApiKey && Restored.ModelId == Entry.ModelId);
	for (const FName Name : {FName(TEXT("WorkingDirectory")), FName(TEXT("ApiKey")), FName(TEXT("ModelId"))})
	{
		const FProperty* Property = FACPAgentSettingsEntry::StaticStruct()->FindPropertyByName(Name);
		TestTrue(TEXT("Unsupported fields are visible read-only and not deprecated away on save"), Property
			&& Property->HasAnyPropertyFlags(CPF_EditConst) && !Property->HasAnyPropertyFlags(CPF_Deprecated));
	}
	const FProperty* KeyProperty = FACPAgentSettingsEntry::StaticStruct()->FindPropertyByName(TEXT("ApiKey"));
	TestTrue(TEXT("Legacy key retains password masking metadata"), KeyProperty && KeyProperty->GetBoolMetaData(TEXT("PasswordField")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCustomAgentOverrideDiagnosticsTest,
	"NeoStack.NativeChat.Settings.CustomAgentConfiguration.OverrideDiagnostics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeCustomAgentOverrideDiagnosticsTest::RunTest(const FString&)
{
	for (const TCHAR* Id : {TEXT("claude-acp"), TEXT("codex-acp")})
	{
		TestTrue(TEXT("Managed provider overrides remain explicitly unsupported even if a file exists"),
			NeoStackCustomAgents::DescribePathOverride(Id, true, TOptional<bool>(true)).Contains(TEXT("not applied")));
	}
	TestTrue(TEXT("Unchecked override does not imply admission"), NeoStackCustomAgents::DescribePathOverride(TEXT("extra"), true, {}).Contains(TEXT("has not been checked")));
	TestTrue(TEXT("Missing override documents the actual registry fallback"), NeoStackCustomAgents::DescribePathOverride(TEXT("extra"), true, TOptional<bool>(false)).Contains(TEXT("registry distribution")));
	TestTrue(TEXT("Found override does not certify launch compatibility"), NeoStackCustomAgents::DescribePathOverride(TEXT("extra"), true, TOptional<bool>(true)).Contains(TEXT("not verified")));
	TestTrue(TEXT("Absent override adds no misleading diagnostic"), NeoStackCustomAgents::DescribePathOverride(TEXT("extra"), false, {}).IsEmpty());
	FNativeAgentSetupSnapshot Row;
	Row.Family = ENativeAgentSetupFamily::Registry; Row.RegistryId = TEXT("codex-acp"); Row.bHasExecutableOverride = true;
	TestTrue(TEXT("Production native state projection exposes ignored managed override"), FormatNativeAgentSetup(Row, {}).Runtime.ToString().Contains(TEXT("not applied")));
	return true;
}
}
#endif
