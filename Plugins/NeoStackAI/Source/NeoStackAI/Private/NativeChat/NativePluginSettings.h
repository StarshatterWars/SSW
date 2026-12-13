// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class UACPSettings;
class SWidget;
namespace NeoStackNativeChat
{
enum class EPluginSettingKind : uint8 { Toggle, Number, Text, Lines, FilePath };
struct FPluginSetting
{
	FName Key, Page;
	FString Group;
	FText Label, Description;
	EPluginSettingKind Kind;
	double Minimum = 0, Maximum = 0;
	bool bRestart = false;
};
const TArray<FPluginSetting>& NativePluginSettingCatalog();
FText NativePluginSettingGroup(const FString& Group);
// The catalog is an explicit allowlist. Internal/obsolete properties never become controls.
FString ReadNativePluginSetting(const UACPSettings& Settings, const FPluginSetting& Field);
bool ValidateNativePluginSetting(const FPluginSetting& Field, FString& Value, FString& Error);
bool ApplyNativePluginSetting(UACPSettings& Settings, const FPluginSetting& Field, const FString& Value);
struct FPluginSettingFiles { FString Path, Section; };
struct FPluginSettingSnapshot { TMap<FName, TArray<FString>> Values; FString Error; };
FPluginSettingSnapshot ReadNativePluginSettingFile(const FPluginSettingFiles& Files);
bool WriteNativePluginSetting(const FPluginSettingFiles& Files, const FPluginSetting& Field,
	const TArray<FString>& Expected, const FString& Value, FString& Error);
TSharedRef<SWidget> BuildNativePluginSettings(FName Page);
void ShutdownNativePluginSettings();
// Settings and recovery can be opened without chat, authentication or hostd.
void OpenStandaloneNativeSettings(FName Section = "Preferences");
void CloseStandaloneNativeSettings();
}
