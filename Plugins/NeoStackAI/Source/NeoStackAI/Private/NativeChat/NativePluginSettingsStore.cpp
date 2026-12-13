// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativePluginSettings.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "ACPSettings.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativePluginSettingsStore"

namespace NeoStackNativeChat
{
const TArray<FPluginSetting>& NativePluginSettingCatalog()
{
	static const TArray<FPluginSetting> Fields = {
		{"bCheckForUpdates", "Updates", TEXT("Updates"), LOCTEXT("Settingc621da3e65", "Check on startup"), LOCTEXT("Setting1b7c919c96", "Check for plugin updates when Unreal starts. You can always check manually."), EPluginSettingKind::Toggle},
		{"bUseBetaChannel", "Updates", TEXT("Updates"), LOCTEXT("Settingc1b23c6508", "Include beta releases"), LOCTEXT("Settingf4b5331272", "Offer preview builds as well as stable releases. Applies to the next update check."), EPluginSettingKind::Toggle},
		{"bEnableAnalytics", "Privacy", TEXT("Privacy & reports"), LOCTEXT("Setting114cdf5408", "Optional usage analytics"), LOCTEXT("Settinge1d12c7004", "Share product usage events. Turning this off also stops automatic crash reports."), EPluginSettingKind::Toggle},
		{"bEnableCrashReporting", "Privacy", TEXT("Privacy & reports"), LOCTEXT("Setting95f5618be3", "Automatic crash diagnostics"), LOCTEXT("Settingc151e33fda", "Share basic crash metadata when usage analytics is enabled. Full logs always require review and an explicit send."), EPluginSettingKind::Toggle},
		{"bDetachedRuntime", "Advanced", TEXT("Agent runtime"), LOCTEXT("Setting7d3a9c1e42", "Keep agents running when the editor closes"), LOCTEXT("Setting5b8e2f0c17", "Agents survive an editor crash or restart and keep working in the background. Turn off for an in-editor runtime that stops with the editor. Applies to the next runtime connection."), EPluginSettingKind::Toggle},
		{"bEnableIDEConnection", "Advanced", TEXT("Desktop connection"), LOCTEXT("Setting18054401ca", "Connect to NeoStack Desktop"), LOCTEXT("Setting559dc41d9a", "Discover the desktop app automatically for this project. Restart to apply."), EPluginSettingKind::Toggle, 0, 0, true},
		{"MCPServerPort", "Advanced", TEXT("External tools"), LOCTEXT("Settingb5ad45ccab", "Preferred connection port"), LOCTEXT("Settingcb59426a2a", "NeoStack automatically tries another port if this one is occupied. Existing connections are kept until you restart."), EPluginSettingKind::Number, 1, 65535, true},
		{"bAllowBrowserMCPRequests", "Advanced", TEXT("External tools"), LOCTEXT("Setting97be97376e", "Allow browser requests"), LOCTEXT("Settingec3e5543ab", "Allow browser-origin clients to contact this editor. Keep off unless your integration needs it. Applies to new requests."), EPluginSettingKind::Toggle},
		{"bRequireMCPAuth", "Advanced", TEXT("External tools"), LOCTEXT("Settingc25537b20b", "Require connection authentication"), LOCTEXT("Settingfecc63d1fb", "Require a token for browser and non-local requests. Trusted non-browser loopback clients are exempt. Applies to new requests."), EPluginSettingKind::Toggle},
		{"UEToolsetAllowedCalls", "Advanced", TEXT("Unreal tool permissions"), LOCTEXT("Setting65af77083c", "Allowed tool patterns"), LOCTEXT("Settingc485e49eda", "One wildcard pattern per line. Only matching Unreal ToolsetRegistry calls are allowed; blocked patterns take priority. Empty denies all calls."), EPluginSettingKind::Lines},
		{"UEToolsetBlockedCalls", "Advanced", TEXT("Unreal tool permissions"), LOCTEXT("Setting9ac6dfcbbb", "Blocked tool patterns"), LOCTEXT("Setting0dc0e56591", "One wildcard pattern per line. Applies to new calls; existing work is not canceled."), EPluginSettingKind::Lines},
		{"UEToolsetCallTimeoutSeconds", "Advanced", TEXT("Timeouts"), LOCTEXT("Setting66e837e09e", "Unreal tool wait timeout (seconds)"), LOCTEXT("Setting20f7e859ed", "1–300 seconds. Stops waiting, but cannot cancel work already running inside Unreal ToolsetRegistry."), EPluginSettingKind::Number, 1, 300},
		{"ChatHttpTimeoutSeconds", "Advanced", TEXT("Timeouts"), LOCTEXT("Settingb93d741acd", "HTTP chat timeout (seconds)"), LOCTEXT("Setting8d5219c4ee", "30–1800 seconds for new OpenAI-compatible streaming requests. Does not change ACP agent timeouts."), EPluginSettingKind::Number, 30, 1800},
		{"IDEDiscoveryPathOverride", "Developer", TEXT("Developer overrides"), LOCTEXT("Setting9f956d07db", "Desktop discovery file"), LOCTEXT("Settinge8c6a701c1", "Leave empty for automatic project discovery. Restart to apply."), EPluginSettingKind::Text, 0, 0, true},
		{"SharedRuntimeSidecarPath", "Developer", TEXT("Developer overrides"), LOCTEXT("Settingae72f1f174", "Agent runtime executable"), LOCTEXT("Settingbfd92a78b7", "Leave empty for the bundled runtime or NEOSTACK_HOSTD_PATH. Use an absolute path. Restart to apply."), EPluginSettingKind::FilePath, 0, 0, true},
		{"TelemetryEndpointUrl", "Developer", TEXT("Report services"), LOCTEXT("Setting53d3e485d5", "Usage reporting endpoint"), LOCTEXT("Settinge209a413d8", "Normally managed by NeoStack. HTTPS is required except on localhost. Leave empty for the default. Restart to apply."), EPluginSettingKind::Text, 0, 0, true},
		{"CrashReportUrl", "Developer", TEXT("Report services"), LOCTEXT("Setting824d87c400", "Crash reporting endpoint"), LOCTEXT("Setting4253f153d5", "Normally managed by NeoStack. An empty endpoint disables full-log uploads. Existing uploads keep their original destination."), EPluginSettingKind::Text}
	};
	return Fields;
}
FText NativePluginSettingGroup(const FString& Group)
{
	if (Group == TEXT("Updates")) return LOCTEXT("Settingc76d18079a", "Updates");
	if (Group == TEXT("Privacy & reports")) return LOCTEXT("Setting48c6612200", "Privacy & reports");
	if (Group == TEXT("Agent runtime")) return LOCTEXT("Setting2c6f81a9d3", "Agent runtime");
	if (Group == TEXT("Desktop connection")) return LOCTEXT("Settinge1087ed7ad", "Desktop connection");
	if (Group == TEXT("External tools")) return LOCTEXT("Settingab4115a7b2", "External tools");
	if (Group == TEXT("Unreal tool permissions")) return LOCTEXT("Setting7c5f25414a", "Unreal tool permissions");
	if (Group == TEXT("Timeouts")) return LOCTEXT("Setting27a4f2c5a6", "Timeouts");
	if (Group == TEXT("Developer overrides")) return LOCTEXT("Setting1559a02dc4", "Developer overrides");
	if (Group == TEXT("Report services")) return LOCTEXT("Setting5ab887d982", "Report services");
	return FText::AsCultureInvariant(Group);
}

namespace
{
bool Inverted(const FPluginSetting& Field) { return Field.Key == TEXT("bDisableAgentIssueReports"); }
FProperty* Property(const FPluginSetting& Field) { return FindFProperty<FProperty>(UACPSettings::StaticClass(), Field.Key); }
TArray<FString> Lines(const FString& Value)
{
	TArray<FString> Result; Value.ParseIntoArrayLines(Result, true);
	for (FString& Line : Result) Line.TrimStartAndEndInline();
	Result.RemoveAll([](const FString& Line) { return Line.IsEmpty(); }); return Result;
}
bool IsCatalogField(const FPluginSetting& Field)
{
	return NativePluginSettingCatalog().ContainsByPredicate([&](const FPluginSetting& Entry) { return Entry.Key == Field.Key && Entry.Kind == Field.Kind; });
}
}
FString ReadNativePluginSetting(const UACPSettings& Settings, const FPluginSetting& Field)
{
	check(IsInGameThread());
	const FProperty* P = Property(Field); if (!P) return {};
	const void* Data = P->ContainerPtrToValuePtr<void>(&Settings);
	if (const auto* Bool = CastField<FBoolProperty>(P)) return (Bool->GetPropertyValue(Data) != Inverted(Field)) ? TEXT("True") : TEXT("False");
	if (const auto* String = CastField<FStrProperty>(P)) return String->GetPropertyValue(Data);
	if (Field.Kind == EPluginSettingKind::FilePath) return static_cast<const FFilePath*>(Data)->FilePath;
	if (Field.Kind == EPluginSettingKind::Lines) return FString::Join(*static_cast<const TArray<FString>*>(Data), TEXT("\n"));
	if (const auto* Number = CastField<FNumericProperty>(P))
		return Number->IsInteger() ? LexToString(Number->GetSignedIntPropertyValue(Data)) : FString::SanitizeFloat(Number->GetFloatingPointPropertyValue(Data), 0);
	FString Value; P->ExportTextItem_Direct(Value, Data, nullptr, nullptr, PPF_None); return Value;
}
bool ValidateNativePluginSetting(const FPluginSetting& Field, FString& Value, FString& Error)
{
	Error.Reset();
	if (!IsCatalogField(Field)) { Error = LOCTEXT("ThisSettingIsUnavailable952e35", "This setting is unavailable.").ToString(); return false; }
	Value.TrimStartAndEndInline();
	if (Value.Len() > 8192)
	{ Error = LOCTEXT("ThisValueIsTooLongOrContainsAnInvalidCharactera98f91", "This value is too long or contains an invalid character.").ToString(); return false; }
	if (Field.Kind == EPluginSettingKind::Toggle)
	{
		if (Value.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Value == TEXT("1")) Value = TEXT("True");
		else if (Value.Equals(TEXT("false"), ESearchCase::IgnoreCase) || Value == TEXT("0")) Value = TEXT("False");
		else { Error = LOCTEXT("ChooseOnOrOff9a4b21", "Choose on or off.").ToString(); return false; }
	}
	else if (Field.Kind == EPluginSettingKind::Number)
	{
		double Number;
		if (!LexTryParseString(Number, *Value) || !FMath::IsFinite(Number) || Number < Field.Minimum || Number > Field.Maximum
			|| (Field.Key != TEXT("UEToolsetCallTimeoutSeconds") && Field.Key != TEXT("ChatHttpTimeoutSeconds") && FMath::FloorToDouble(Number) != Number))
		{ Error = FText::Format(LOCTEXT("NumberRange", "Enter a valid number from {Minimum} to {Maximum}."), FFormatNamedArguments{{TEXT("Minimum"), Field.Minimum}, {TEXT("Maximum"), Field.Maximum}}).ToString(); return false; }
		Value = Field.Key == TEXT("UEToolsetCallTimeoutSeconds") || Field.Key == TEXT("ChatHttpTimeoutSeconds")
			? FString::SanitizeFloat(Number, 0) : FString::FromInt(static_cast<int32>(Number));
	}
	else if (Field.Kind == EPluginSettingKind::Lines)
	{
		const auto Items = Lines(Value);
		if (Items.Num() > 128 || Items.ContainsByPredicate([](const FString& Item) { return Item.Len() > 256; }))
		{ Error = LOCTEXT("UseAtMost128PatternsEachUpTo256Characters646a4a", "Use at most 128 patterns, each up to 256 characters.").ToString(); return false; }
		Value = FString::Join(Items, TEXT("\n"));
	}
	else
	{
		if (Value.Contains(TEXT("\n")) || Value.Contains(TEXT("\r"))) { Error = LOCTEXT("EnterASingleLineValue66b1bc", "Enter a single-line value.").ToString(); return false; }
		if ((Field.Kind == EPluginSettingKind::FilePath || Field.Key == TEXT("IDEDiscoveryPathOverride")) && !Value.IsEmpty() && FPaths::IsRelative(Value))
		{ Error = LOCTEXT("UseAnAbsolutePathOrLeaveEmptyForAutomaticDiscoverye0c37b", "Use an absolute path, or leave empty for automatic discovery.").ToString(); return false; }
		if ((Field.Key == TEXT("TelemetryEndpointUrl") || Field.Key == TEXT("CrashReportUrl")) && !Value.IsEmpty())
		{
			const bool Secure = Value.StartsWith(TEXT("https://"));
			const bool Local = Value.StartsWith(TEXT("http://localhost:")) || Value.StartsWith(TEXT("http://127.0.0.1:"));
			if ((!Secure && !Local) || Value.Contains(TEXT("@")) || Value.Contains(TEXT(" ")))
			{ Error = LOCTEXT("UseHttpsOrAnHttpLocalhostEndpointForDevelopmentEmbeddedC2c457c", "Use HTTPS, or an HTTP localhost endpoint for development. Embedded credentials are not supported.").ToString(); return false; }
		}
	}
	return true;
}
bool ApplyNativePluginSetting(UACPSettings& Settings, const FPluginSetting& Field, const FString& Value)
{
	check(IsInGameThread());
	FString Valid = Value, Error; if (!ValidateNativePluginSetting(Field, Valid, Error)) return false;
	FProperty* P = Property(Field); if (!P) return false;
	void* Data = P->ContainerPtrToValuePtr<void>(&Settings);
	if (auto* Bool = CastField<FBoolProperty>(P)) Bool->SetPropertyValue(Data, (Valid == TEXT("True")) != Inverted(Field));
	else if (auto* String = CastField<FStrProperty>(P)) String->SetPropertyValue(Data, Valid);
	else if (Field.Kind == EPluginSettingKind::FilePath) static_cast<FFilePath*>(Data)->FilePath = Valid;
	else if (Field.Kind == EPluginSettingKind::Lines) *static_cast<TArray<FString>*>(Data) = Lines(Valid);
	else if (auto* Number = CastField<FNumericProperty>(P))
	{
		double Parsed = FCString::Atod(*Valid);
		if (Number->IsInteger()) Number->SetIntPropertyValue(Data, static_cast<int64>(Parsed)); else Number->SetFloatingPointPropertyValue(Data, Parsed);
	}
	else return false;
	return true;
}
FPluginSettingSnapshot ReadNativePluginSettingFile(const FPluginSettingFiles& Files)
{
	FPluginSettingSnapshot Result; FConfigFile File;
	if (!ReadNativePreferenceIni(Files.Path, File, Result.Error)) return Result;
	for (const auto& Field : NativePluginSettingCatalog())
	{
		TArray<FString> Values; File.GetArray(*Files.Section, *Field.Key.ToString(), Values);
		Result.Values.Add(Field.Key, MoveTemp(Values));
	}
	return Result;
}
bool WriteNativePluginSetting(const FPluginSettingFiles& Files, const FPluginSetting& Field,
	const TArray<FString>& Expected, const FString& Value, FString& Error)
{
	FString Valid = Value;
	if (!ValidateNativePluginSetting(Field, Valid, Error)) return false;
	// Shared with the report-preference writer. Merge one key from the latest file.
	FSystemWideCriticalSection Lock(TEXT("NeoStackAgentIssueReports"), FTimespan::Zero());
	if (!Lock.IsValid()) { Error = LOCTEXT("AnotherEditorIsSavingPluginSettingsTryAgainShortlyecfbcd", "Another editor is saving plugin settings. Try again shortly.").ToString(); return false; }
	FConfigFile File; if (!ReadNativePreferenceIni(Files.Path, File, Error)) return false;
	TArray<FString> Existing; File.GetArray(*Files.Section, *Field.Key.ToString(), Existing);
	if (Existing != Expected) { Error = LOCTEXT("ThisSettingChangedInAnotherEditorReopenThisPageToReloadIcde467", "This setting changed in another editor. Reopen this page to reload it before saving.").ToString(); return false; }
	if (Field.Kind == EPluginSettingKind::Lines)
	{
		auto Items = Lines(Valid);
		// A missing INI array restores inherited defaults. One empty pattern is
		// an explicit empty policy on all supported engines (the policy skips it).
		if (Items.IsEmpty()) Items.Add(FString());
		File.SetArray(*Files.Section, *Field.Key.ToString(), Items);
	}
	else
	{
		if (Inverted(Field)) Valid = Valid == TEXT("True") ? TEXT("False") : TEXT("True");
		if (Field.Kind == EPluginSettingKind::FilePath)
		{
			Valid.ReplaceInline(TEXT("\\"), TEXT("\\\\")); Valid.ReplaceInline(TEXT("\""), TEXT("\\\""));
			Valid = TEXT("(FilePath=\"") + Valid + TEXT("\")");
		}
		File.SetString(*Files.Section, *Field.Key.ToString(), *Valid);
	}
	FString Contents; File.WriteToString(Contents, Files.Path);
	if (FTCHARToUTF8(*Contents).Length() > MaxNativePreferenceBytes) { Error = LOCTEXT("PluginSettingsExceedTheSupported1MibLimitca0bbb", "Plugin settings exceed the supported 1 MiB limit.").ToString(); return false; }
	return NeoStackSettingsPersistence::WriteChecked(Files.Path, Contents, Error);
}
}

#undef LOCTEXT_NAMESPACE
