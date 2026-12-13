#ifndef WITH_NSAI_PROPERTYANIMATOR_INTEGRATION
#define WITH_NSAI_PROPERTYANIMATOR_INTEGRATION 0
#endif
#if WITH_NSAI_PROPERTYANIMATOR_INTEGRATION
#include "AudioAnalyzerNRTFacade.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyTable.h"

#include "Animators/PropertyAnimatorCoreBase.h"
#include "Animators/PropertyAnimatorCounter.h"
#include "Animators/PropertyAnimatorCurve.h"
#include "Animators/PropertyAnimatorNumericBase.h"
#include "Animators/PropertyAnimatorSoundWave.h"
#include "Animators/PropertyAnimatorWiggle.h"
#include "Components/PropertyAnimatorCoreComponent.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "LoudnessNRT.h"
#include "Misc/PackageName.h"
#include "Presets/PropertyAnimatorCoreAnimatorPreset.h"
#include "Presets/PropertyAnimatorCorePresetBase.h"
#include "Presets/PropertyAnimatorCorePresetable.h"
#include "Presets/PropertyAnimatorCorePropertyPreset.h"
#include "Properties/Converters/PropertyAnimatorCoreConverterBase.h"
#include "Properties/Handlers/PropertyAnimatorCoreHandlerBase.h"
#include "Properties/PropertyAnimatorFloatContext.h"
#include "Properties/PropertyAnimatorCoreContext.h"
#include "Properties/PropertyAnimatorCoreData.h"
#include "Properties/PropertyAnimatorCoreResolver.h"
#include "Properties/PropertyAnimatorRotatorContext.h"
#include "Properties/PropertyAnimatorVectorContext.h"
#include "ScopedTransaction.h"
#include "Sound/SoundWave.h"
#include "Subsystems/PropertyAnimatorCoreSubsystem.h"
#include "Templates/Function.h"
#include "TimeSources/PropertyAnimatorCoreTimeSourceBase.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	FString GetPropertyLocatorPathCompat(const FPropertyAnimatorCoreData& Data)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		return Data.GetLocatorPath();
	#else
		FString LocatorPath;
		if (const UPropertyAnimatorCoreResolver* Resolver = Data.GetPropertyResolver())
		{
			LocatorPath += Resolver->GetClass()->GetClassPathName().ToString()
				+ TEXT(":") + Resolver->GetResolverName().ToString() + TEXT(";");
		}
		const AActor* OwningActor = Data.GetOwningActor();
		TArray<const UObject*> Outers;
		for (const UObject* Outer = Data.GetOwner(); Outer && Outer != OwningActor; Outer = Outer->GetOuter())
		{
			Outers.Insert(Outer, 0);
		}
		for (const UObject* Outer : Outers)
		{
			LocatorPath += Outer->GetClass()->GetClassPathName().ToString() + TEXT(":") + Outer->GetName() + TEXT(",");
		}
		LocatorPath.RemoveFromEnd(TEXT(","));
		LocatorPath += TEXT(";");
		for (const FProperty* Property : Data.GetChainProperties())
		{
			if (Property) LocatorPath += Property->GetPathName(OwningActor) + TEXT(",");
		}
		LocatorPath.RemoveFromEnd(TEXT(","));
		return LocatorPath;
	#endif
	}

	const TCHAR* PropertyAnimatorExtensionId = TEXT("neostack.property_animator");

	FNeoStackExtensionDescriptor BuildPropertyAnimatorDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = PropertyAnimatorExtensionId;
		Descriptor.DisplayName = TEXT("Property Animator");
		Descriptor.ModuleName = TEXT("NSAI_PropertyAnimator_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("motion-design");
		Descriptor.Description = TEXT("Author Property Animator workflows from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("motion-design"), TEXT("property-animator") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	FString ToFString(const std::string& Value)
	{
		return UTF8_TO_TCHAR(Value.c_str());
	}

	FString GetPresetDisplayNameString(const UPropertyAnimatorCorePresetBase* Preset)
	{
		if (!Preset)
		{
			return FString();
		}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		return Preset->GetPresetDisplayName().ToString();
#else
		return Preset->GetPresetDisplayName();
#endif
	}

	bool CommitPreparedProperty(UObject* Target, FProperty* Property, TFunctionRef<bool(void*)> PrepareScratch)
	{
		if (!Target || !Property)
		{
			return false;
		}

		void* Scratch = Property->AllocateAndInitializeValue();
		if (!Scratch)
		{
			return false;
		}

		bool bOk = false;
		if (const void* CurrentValue = Property->ContainerPtrToValuePtr<void>(Target))
		{
			Property->CopyCompleteValue(Scratch, CurrentValue);
		}

		if (PrepareScratch(Scratch))
		{
			Target->Modify();
			Target->PreEditChange(Property);
			if (Property->HasSetter())
			{
				Property->CallSetter(Target, Scratch);
			}
			else
			{
				Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(Target), Scratch);
			}
			FPropertyChangedEvent ChangeEvent(Property, EPropertyChangeType::ValueSet);
			Target->PostEditChangeProperty(ChangeEvent);
			bOk = true;
		}

		Property->DestroyAndFreeValue(Scratch);
		return bOk;
	}

	bool SetObjectPathProperty(UObject* Target, const TCHAR* PropertyName, const FString& ObjectPath)
	{
		if (!Target || !PropertyName)
		{
			return false;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(PropertyName));
		FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
		if (!ObjectProperty || !ObjectProperty->PropertyClass)
		{
			return false;
		}

		UObject* Loaded = ObjectPath.IsEmpty()
			? nullptr
			: StaticLoadObject(ObjectProperty->PropertyClass, nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!ObjectPath.IsEmpty() && (!Loaded || !Loaded->IsA(ObjectProperty->PropertyClass)))
		{
			return false;
		}

		return CommitPreparedProperty(Target, Property, [ObjectProperty, Loaded](void* Scratch)
		{
			ObjectProperty->SetObjectPropertyValue(Scratch, Loaded);
			return true;
		});
	}

	bool SetBoolProperty(UObject* Target, const TCHAR* PropertyName, bool bValue)
	{
		if (!Target || !PropertyName)
		{
			return false;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(PropertyName));
		FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property);
		if (!BoolProperty)
		{
			return false;
		}

		return CommitPreparedProperty(Target, Property, [BoolProperty, bValue](void* Scratch)
		{
			BoolProperty->SetPropertyValue(Scratch, bValue);
			return true;
		});
	}

	bool SetNameProperty(UObject* Target, const TCHAR* PropertyName, const FString& Value)
	{
		if (!Target || !PropertyName)
		{
			return false;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(PropertyName));
		FNameProperty* NameProperty = CastField<FNameProperty>(Property);
		if (!NameProperty)
		{
			return false;
		}

		const FName NameValue(*Value);
		return CommitPreparedProperty(Target, Property, [NameProperty, NameValue](void* Scratch)
		{
			NameProperty->SetPropertyValue(Scratch, NameValue);
			return true;
		});
	}

	bool SetNumericProperty(UObject* Target, const TCHAR* PropertyName, double Value)
	{
		if (!Target || !PropertyName)
		{
			return false;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(PropertyName));
		FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property);
		if (!NumericProperty || NumericProperty->IsEnum())
		{
			return false;
		}

		return CommitPreparedProperty(Target, Property, [NumericProperty, Value](void* Scratch)
		{
			if (NumericProperty->IsFloatingPoint())
			{
				NumericProperty->SetFloatingPointPropertyValue(Scratch, Value);
			}
			else if (NumericProperty->IsInteger())
			{
				NumericProperty->SetIntPropertyValue(Scratch, static_cast<int64>(FMath::RoundToInt(Value)));
			}
			else
			{
				return false;
			}
			return true;
		});
	}

	bool SetEnumProperty(UObject* Target, const TCHAR* PropertyName, const FString& Value)
	{
		if (!Target || !PropertyName)
		{
			return false;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(PropertyName));
		FNumericProperty* NumericProperty = nullptr;
		UEnum* Enum = nullptr;
		if (FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			NumericProperty = EnumProperty->GetUnderlyingProperty();
			Enum = EnumProperty->GetEnum();
		}
		else if (FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
		{
			NumericProperty = ByteProperty;
			Enum = ByteProperty->Enum;
		}
		if (!NumericProperty || !Enum)
		{
			return false;
		}

		int64 EnumValue = INDEX_NONE;
		for (int32 Index = 0; Index < Enum->NumEnums(); ++Index)
		{
			const FString ShortName = Enum->GetNameStringByIndex(Index);
			const FString FullName = Enum->GetNameByIndex(Index).ToString();
			if (ShortName.Equals(Value, ESearchCase::IgnoreCase)
				|| FullName.Equals(Value, ESearchCase::IgnoreCase))
			{
				EnumValue = Enum->GetValueByIndex(Index);
				break;
			}
		}
		if (EnumValue == INDEX_NONE)
		{
			return false;
		}

		return CommitPreparedProperty(Target, Property, [NumericProperty, EnumValue](void* Scratch)
		{
			NumericProperty->SetIntPropertyValue(Scratch, EnumValue);
			return true;
		});
	}

	FString OneCharacter(const FString& Value, const TCHAR* Fallback)
	{
		if (Value.IsEmpty())
		{
			return Fallback ? FString(Fallback) : FString();
		}
		return Value.Left(1);
	}

	EPropertyAnimatorCounterRoundingMode ResolveCounterRoundingMode(const FString& Value)
	{
		if (Value.Equals(TEXT("Round"), ESearchCase::IgnoreCase))
		{
			return EPropertyAnimatorCounterRoundingMode::Round;
		}
		if (Value.Equals(TEXT("Floor"), ESearchCase::IgnoreCase))
		{
			return EPropertyAnimatorCounterRoundingMode::Floor;
		}
		if (Value.Equals(TEXT("Ceil"), ESearchCase::IgnoreCase))
		{
			return EPropertyAnimatorCounterRoundingMode::Ceil;
		}
		return EPropertyAnimatorCounterRoundingMode::None;
	}

	FString CounterRoundingModeToString(EPropertyAnimatorCounterRoundingMode Mode)
	{
		switch (Mode)
		{
		case EPropertyAnimatorCounterRoundingMode::Round:
			return TEXT("Round");
		case EPropertyAnimatorCounterRoundingMode::Floor:
			return TEXT("Floor");
		case EPropertyAnimatorCounterRoundingMode::Ceil:
			return TEXT("Ceil");
		case EPropertyAnimatorCounterRoundingMode::None:
		default:
			return TEXT("None");
		}
	}

	FPropertyAnimatorCounterFormat CounterFormatFromTable(const sol::table& Params)
	{
		FPropertyAnimatorCounterFormat Format;
		Format.FormatName = FName(*ToFString(Params.get_or<std::string>("format_name", "LuaCustom")));
		Format.MinIntegerCount = static_cast<uint8>(FMath::Clamp(Params.get_or("min_integer_count", 0), 0, 255));
		Format.MaxDecimalCount = static_cast<uint8>(FMath::Clamp(Params.get_or("max_decimal_count", 3), 0, 255));
		Format.GroupingSize = static_cast<uint8>(FMath::Clamp(Params.get_or("grouping_size", 3), 0, 255));
		Format.DecimalCharacter = OneCharacter(ToFString(Params.get_or<std::string>("decimal_character", ".")), TEXT("."));
		Format.GroupingCharacter = OneCharacter(ToFString(Params.get_or<std::string>("grouping_character", ",")), TEXT(","));
		Format.PaddingCharacter = OneCharacter(ToFString(Params.get_or<std::string>("padding_character", "0")), TEXT("0"));
		Format.RoundingMode = ResolveCounterRoundingMode(ToFString(Params.get_or<std::string>("rounding_mode", "None")));
		Format.bUseSign = Params.get_or("use_sign", false);
		Format.bTruncate = Params.get_or("truncate", false);
		return Format;
	}

	bool SetCounterCustomFormat(UObject* Target, const FPropertyAnimatorCounterFormat& Format)
	{
		if (!Target)
		{
			return false;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(TEXT("CustomFormat")));
		FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		if (!StructProperty)
		{
			return false;
		}

		return CommitPreparedProperty(Target, Property, [&Format](void* Scratch)
		{
			TInstancedStruct<FPropertyAnimatorCounterFormat>* Instanced = static_cast<TInstancedStruct<FPropertyAnimatorCounterFormat>*>(Scratch);
			*Instanced = TInstancedStruct<FPropertyAnimatorCounterFormat>::Make(Format);
			return true;
		});
	}

	sol::table CounterFormatToTable(sol::state_view Lua, const FPropertyAnimatorCounterFormat* Format)
	{
		sol::table Result = Lua.create_table();
		Result["valid"] = Format != nullptr;
		if (!Format)
		{
			return Result;
		}

		Result["format_name"] = TCHAR_TO_UTF8(*Format->FormatName.ToString());
		Result["min_integer_count"] = Format->MinIntegerCount;
		Result["max_decimal_count"] = Format->MaxDecimalCount;
		Result["grouping_size"] = Format->GroupingSize;
		Result["decimal_character"] = TCHAR_TO_UTF8(*Format->DecimalCharacter);
		Result["grouping_character"] = TCHAR_TO_UTF8(*Format->GroupingCharacter);
		Result["padding_character"] = TCHAR_TO_UTF8(*Format->PaddingCharacter);
		Result["rounding_mode"] = TCHAR_TO_UTF8(*CounterRoundingModeToString(Format->RoundingMode));
		Result["use_sign"] = Format->bUseSign;
		Result["truncate"] = Format->bTruncate;
		return Result;
	}

	const FPropertyAnimatorCounterFormat* GetCounterCustomFormat(UObject* Target)
	{
		if (!Target)
		{
			return nullptr;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(TEXT("CustomFormat")));
		FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		if (!StructProperty)
		{
			return nullptr;
		}

		const TInstancedStruct<FPropertyAnimatorCounterFormat>* Instanced =
			static_cast<const TInstancedStruct<FPropertyAnimatorCounterFormat>*>(StructProperty->ContainerPtrToValuePtr<const void>(Target));
		return Instanced ? Instanced->GetPtr<FPropertyAnimatorCounterFormat>() : nullptr;
	}

	ULoudnessNRT* GetSoundWaveAnalyzer(UObject* Target)
	{
		if (!Target)
		{
			return nullptr;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(TEXT("AudioAnalyzer")));
		FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
		if (!ObjectProperty)
		{
			return nullptr;
		}

		return Cast<ULoudnessNRT>(ObjectProperty->GetObjectPropertyValue(ObjectProperty->ContainerPtrToValuePtr<void>(Target)));
	}

	bool EnsureSoundWaveAnalyzerResult(ULoudnessNRT* Analyzer)
	{
		if (!Analyzer || !Analyzer->Sound)
		{
			return false;
		}

		if (Analyzer->DurationInSeconds > 0.f)
		{
			return true;
		}

		USoundWave* Sound = Analyzer->Sound;
		if (Sound->bProcedural || Sound->ChannelSizes.Num() > 0)
		{
			Analyzer->SetResult(nullptr);
			return false;
		}

		TArray<uint8> RawWaveData;
		uint32 SampleRate = 0;
		uint16 NumChannels = 0;
		if (!Sound->GetImportedSoundWaveData(RawWaveData, SampleRate, NumChannels) || SampleRate == 0 || NumChannels == 0)
		{
			Analyzer->SetResult(nullptr);
			return false;
		}

		Audio::FAnalyzerNRTFacade AnalyzerFacade(Analyzer->GetSettings(SampleRate, NumChannels), FName(TEXT("LoudnessNRTFactory")));
		TUniquePtr<Audio::IAnalyzerNRTResult> SyncResult = AnalyzerFacade.AnalyzePCM16Audio(RawWaveData, NumChannels, SampleRate);
		if (!SyncResult.IsValid())
		{
			Analyzer->SetResult(nullptr);
			return false;
		}

		Analyzer->SetResult(UAudioAnalyzerNRT::FResultSharedPtr(SyncResult.Release()));
		return Analyzer->DurationInSeconds > 0.f;
	}

	sol::table SoundWaveAnalyzerToTable(sol::state_view Lua, UPropertyAnimatorSoundWave* Animator, double SampleTime)
	{
		sol::table Result = Lua.create_table();
		ULoudnessNRT* Analyzer = GetSoundWaveAnalyzer(Animator);
		Result["valid"] = Analyzer != nullptr;
		if (!Analyzer)
		{
			return Result;
		}

		Result["analysis_complete"] = EnsureSoundWaveAnalyzerResult(Analyzer);
		Result["class"] = TCHAR_TO_UTF8(*Analyzer->GetClass()->GetName());
		Result["path"] = TCHAR_TO_UTF8(*Analyzer->GetPathName());
		Result["duration"] = Analyzer->DurationInSeconds;
		Result["sample_time"] = SampleTime;
		if (Analyzer->Sound)
		{
			Result["sound"] = TCHAR_TO_UTF8(*Analyzer->Sound->GetPathName());
		}

		float NormalizedLoudness = 0.f;
		Analyzer->GetNormalizedLoudnessAtTime(static_cast<float>(SampleTime), NormalizedLoudness);
		Result["normalized_loudness"] = NormalizedLoudness;
		return Result;
	}

	bool SetCurveEasingProperty(UObject* Target, const TCHAR* PropertyName, const FString& CurvePath, double Duration)
	{
		if (!Target || !PropertyName)
		{
			return false;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(FName(PropertyName));
		FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		if (!StructProperty)
		{
			return false;
		}

		FObjectPropertyBase* EaseCurveProperty = CastField<FObjectPropertyBase>(StructProperty->Struct->FindPropertyByName(TEXT("EaseCurve")));
		FNumericProperty* EaseDurationProperty = CastField<FNumericProperty>(StructProperty->Struct->FindPropertyByName(TEXT("EaseDuration")));
		if (!EaseCurveProperty || !EaseCurveProperty->PropertyClass || !EaseDurationProperty)
		{
			return false;
		}

		UObject* EaseCurve = CurvePath.IsEmpty()
			? nullptr
			: StaticLoadObject(EaseCurveProperty->PropertyClass, nullptr, *CurvePath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!CurvePath.IsEmpty() && (!EaseCurve || !EaseCurve->IsA(EaseCurveProperty->PropertyClass)))
		{
			return false;
		}

		return CommitPreparedProperty(Target, Property, [EaseCurveProperty, EaseDurationProperty, EaseCurve, Duration](void* Scratch)
		{
			EaseCurveProperty->SetObjectPropertyValue(EaseCurveProperty->ContainerPtrToValuePtr<void>(Scratch), EaseCurve);
			EaseDurationProperty->SetFloatingPointPropertyValue(EaseDurationProperty->ContainerPtrToValuePtr<void>(Scratch), Duration);
			return true;
		});
	}

	UPropertyAnimatorCoreComponent* FindAnimatorComponent(AActor* Actor)
	{
		return Actor ? Actor->FindComponentByClass<UPropertyAnimatorCoreComponent>() : nullptr;
	}

	UClass* ResolveClass(const FString& Name)
	{
		if (Name.IsEmpty())
		{
			return nullptr;
		}

		if (UClass* Loaded = LoadObject<UClass>(nullptr, *Name))
		{
			return Loaded;
		}

		const FString WithClassSuffix = Name.EndsWith(TEXT("_C")) ? Name : Name + TEXT("_C");
		if (UClass* Loaded = LoadObject<UClass>(nullptr, *WithClassSuffix))
		{
			return Loaded;
		}

		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (!Class)
			{
				continue;
			}

			if (Class->GetName().Equals(Name, ESearchCase::IgnoreCase)
				|| Class->GetPathName().Equals(Name, ESearchCase::IgnoreCase)
				|| Class->GetClassPathName().ToString().Equals(Name, ESearchCase::IgnoreCase))
			{
				return Class;
			}
		}

		return nullptr;
	}

	UPropertyAnimatorCoreBase* GetAnimatorByIndex(AActor* Actor, int32 LuaIndex)
	{
		UPropertyAnimatorCoreComponent* Component = FindAnimatorComponent(Actor);
		if (!Component || LuaIndex <= 0 || LuaIndex > Component->GetAnimators().Num())
		{
			return nullptr;
		}

		return Component->GetAnimators()[LuaIndex - 1].Get();
	}

	UPropertyAnimatorCoreContext* GetContextByIndex(UPropertyAnimatorCoreBase* Animator, int32 LuaIndex)
	{
		if (!Animator || LuaIndex <= 0 || LuaIndex > Animator->GetLinkedPropertiesContext().Num())
		{
			return nullptr;
		}

		return Animator->GetLinkedPropertiesContext()[LuaIndex - 1];
	}

	FString EnumValueToString(UEnum* Enum, int64 Value)
	{
		return Enum ? Enum->GetNameStringByValue(Value) : FString::FromInt(static_cast<int32>(Value));
	}

	UObject* ResolvePropertyOwner(AActor* Actor, const FString& OwnerKind, const FString& ComponentName)
	{
		if (!Actor)
		{
			return nullptr;
		}

		if (OwnerKind.Equals(TEXT("actor"), ESearchCase::IgnoreCase))
		{
			return Actor;
		}

		if (!ComponentName.IsEmpty())
		{
			for (UActorComponent* Component : Actor->GetComponents())
			{
				if (Component
					&& (Component->GetName().Equals(ComponentName, ESearchCase::IgnoreCase)
						|| Component->GetClass()->GetName().Equals(ComponentName, ESearchCase::IgnoreCase)))
				{
					return Component;
				}
			}
		}

		return Actor->GetRootComponent();
	}

	bool BuildPropertyData(AActor* Actor, const sol::table& Params, FPropertyAnimatorCoreData& OutData, FString& OutError)
	{
		if (!Actor)
		{
			OutError = TEXT("actor is null");
			return false;
		}

		if (auto ResolverName = Params.get<sol::optional<std::string>>("resolver"))
		{
			UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
			if (!Subsystem)
			{
				OutError = TEXT("property animator subsystem unavailable");
				return false;
			}

			const FString RequestedResolver = ToFString(ResolverName.value());
			UPropertyAnimatorCoreResolver* Resolver = nullptr;
			for (TObjectIterator<UClass> It; It; ++It)
			{
				UClass* Class = *It;
				if (!Class
					|| Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
					|| !Class->IsChildOf(UPropertyAnimatorCoreResolver::StaticClass())
					|| !Subsystem->IsResolverClassRegistered(Class))
				{
					continue;
				}

				UPropertyAnimatorCoreResolver* Candidate = Class->GetDefaultObject<UPropertyAnimatorCoreResolver>();
				if (Candidate
					&& (Candidate->GetResolverName().ToString().Equals(RequestedResolver, ESearchCase::IgnoreCase)
						|| Class->GetName().Equals(RequestedResolver, ESearchCase::IgnoreCase)
						|| Class->GetPathName().Equals(RequestedResolver, ESearchCase::IgnoreCase)
						|| Class->GetClassPathName().ToString().Equals(RequestedResolver, ESearchCase::IgnoreCase)))
				{
					Resolver = Candidate;
					break;
				}
			}
			if (!Resolver)
			{
				OutError = FString::Printf(TEXT("resolver '%s' was not found"), *RequestedResolver);
				return false;
			}

			TSet<FPropertyAnimatorCoreData> TemplateProperties;
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
			Resolver->GetTemplateProperties(Actor, TemplateProperties);
#else
			const FPropertyAnimatorCoreData ActorData(Actor, nullptr, nullptr);
			Resolver->GetResolvableProperties(ActorData, TemplateProperties);
#endif
			if (TemplateProperties.IsEmpty())
			{
				OutError = FString::Printf(TEXT("resolver '%s' found no template properties for actor"), *RequestedResolver);
				return false;
			}

			const FString PropertyName = Params.get<sol::optional<std::string>>("property")
				? ToFString(Params.get<std::string>("property"))
				: FString();
			for (const FPropertyAnimatorCoreData& Candidate : TemplateProperties)
			{
				if (PropertyName.IsEmpty()
					|| Candidate.GetMemberPropertyName().ToString().Equals(PropertyName, ESearchCase::IgnoreCase)
					|| Candidate.GetLeafPropertyName().ToString().Equals(PropertyName, ESearchCase::IgnoreCase)
					|| Candidate.GetPropertyDisplayName().Equals(PropertyName, ESearchCase::IgnoreCase))
				{
					OutData = Candidate;
					if (!OutData.IsResolved())
					{
						OutError = TEXT("resolver template property did not resolve");
						return false;
					}
					return true;
				}
			}

			OutError = FString::Printf(TEXT("resolver property '%s' was not found"), *PropertyName);
			return false;
		}

		if (auto Locator = Params.get<sol::optional<std::string>>("locator"))
		{
			OutData = FPropertyAnimatorCoreData(Actor, ToFString(Locator.value()));
			if (!OutData.IsResolved())
			{
				OutError = TEXT("locator did not resolve");
				return false;
			}
			return true;
		}

		const FString OwnerKind = Params.get<sol::optional<std::string>>("owner")
			? ToFString(Params.get<std::string>("owner"))
			: TEXT("component");
		const FString ComponentName = Params.get<sol::optional<std::string>>("component")
			? ToFString(Params.get<std::string>("component"))
			: FString();
		const FString PropertyName = Params.get<sol::optional<std::string>>("property")
			? ToFString(Params.get<std::string>("property"))
			: FString();

		UObject* Owner = ResolvePropertyOwner(Actor, OwnerKind, ComponentName);
		if (!Owner)
		{
			OutError = TEXT("property owner was not found");
			return false;
		}

		FProperty* MemberProperty = FindFProperty<FProperty>(Owner->GetClass(), *PropertyName);
		if (!MemberProperty)
		{
			OutError = FString::Printf(TEXT("property '%s' was not found on %s"), *PropertyName, *Owner->GetClass()->GetName());
			return false;
		}

		OutData = FPropertyAnimatorCoreData(Owner, MemberProperty, MemberProperty);
		if (!OutData.IsResolved())
		{
			OutError = TEXT("property data did not resolve");
			return false;
		}

		return true;
	}

	sol::table PropertyDataToTable(sol::state_view Lua, const FPropertyAnimatorCoreData& Data)
	{
		sol::table Result = Lua.create_table();
		Result["resolved"] = Data.IsResolved();
		Result["display_name"] = TCHAR_TO_UTF8(*Data.GetPropertyDisplayName());
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		Result["locator"] = TCHAR_TO_UTF8(*GetPropertyLocatorPathCompat(Data));
		Result["locator_hash"] = TCHAR_TO_UTF8(*Data.GetLocatorPathHash().ToString());
#else
		Result["locator"] = TCHAR_TO_UTF8(*GetPropertyLocatorPathCompat(Data));
		Result["locator_hash"] = TCHAR_TO_UTF8(*Data.GetPathHash());
#endif
		Result["member_name"] = TCHAR_TO_UTF8(*Data.GetMemberPropertyName().ToString());
		Result["member_type"] = TCHAR_TO_UTF8(*Data.GetMemberPropertyTypeName().ToString());
		Result["leaf_name"] = TCHAR_TO_UTF8(*Data.GetLeafPropertyName().ToString());
		Result["leaf_type"] = TCHAR_TO_UTF8(*Data.GetLeafPropertyTypeName().ToString());
		if (UObject* Owner = Data.GetOwner())
		{
			Result["owner"] = TCHAR_TO_UTF8(*Owner->GetName());
			Result["owner_class"] = TCHAR_TO_UTF8(*Owner->GetClass()->GetName());
		}
		return Result;
	}

	sol::table ResolverToTable(sol::state_view Lua, const FPropertyAnimatorCoreData& Data)
	{
		sol::table Result = Lua.create_table();
		UPropertyAnimatorCoreResolver* Resolver = Data.GetPropertyResolver();
		Result["valid"] = Resolver != nullptr;
		if (!Resolver)
		{
			return Result;
		}

		Result["name"] = TCHAR_TO_UTF8(*Resolver->GetResolverName().ToString());
		Result["class"] = TCHAR_TO_UTF8(*Resolver->GetClass()->GetName());
		Result["path"] = TCHAR_TO_UTF8(*Resolver->GetClass()->GetPathName());
		Result["properties"] = NeoLuaProperty::ReadAsTable(Resolver, Lua);
		return Result;
	}

	bool ConfigureResolver(const FPropertyAnimatorCoreData& Data, const sol::table& Params, FString& OutError)
	{
		UPropertyAnimatorCoreResolver* Resolver = Data.GetPropertyResolver();
		if (!Resolver)
		{
			OutError = TEXT("linked property has no resolver");
			return false;
		}

		if (auto Props = Params.get<sol::optional<sol::table>>("properties"))
		{
			TArray<FString> Warnings;
			if (!NeoLuaProperty::ApplyTable(Resolver, Props.value(), OutError, &Warnings))
			{
				return false;
			}

			for (auto&& Entry : Props.value())
			{
				const sol::object KeyObject = Entry.first;
				const sol::object ValueObject = Entry.second;
				if (!KeyObject.is<std::string>())
				{
					continue;
				}

				const FString PropertyName = ToFString(KeyObject.as<std::string>());
				FProperty* Property = Resolver->GetClass()->FindPropertyByName(FName(*PropertyName));
				if (!Property)
				{
					continue;
				}

				if ((CastField<FEnumProperty>(Property) || CastField<FByteProperty>(Property)) && ValueObject.is<std::string>())
				{
					if (!SetEnumProperty(Resolver, *PropertyName, ToFString(ValueObject.as<std::string>())))
					{
						OutError = FString::Printf(TEXT("failed to set resolver enum property '%s'"), *PropertyName);
						return false;
					}
				}
				else if (CastField<FNumericProperty>(Property) && ValueObject.is<double>())
				{
					if (!SetNumericProperty(Resolver, *PropertyName, ValueObject.as<double>()))
					{
						OutError = FString::Printf(TEXT("failed to set resolver numeric property '%s'"), *PropertyName);
						return false;
					}
				}
				else if (CastField<FNumericProperty>(Property) && ValueObject.is<int>())
				{
					if (!SetNumericProperty(Resolver, *PropertyName, static_cast<double>(ValueObject.as<int>())))
					{
						OutError = FString::Printf(TEXT("failed to set resolver numeric property '%s'"), *PropertyName);
						return false;
					}
				}
			}
		}

		return true;
	}

	sol::table TimeSourceToTable(sol::state_view Lua, UPropertyAnimatorCoreTimeSourceBase* TimeSource)
	{
		sol::table Result = Lua.create_table();
		Result["valid"] = TimeSource != nullptr;
		if (!TimeSource)
		{
			return Result;
		}

		Result["class"] = TCHAR_TO_UTF8(*TimeSource->GetClass()->GetName());
		Result["name"] = TCHAR_TO_UTF8(*TimeSource->GetTimeSourceName().ToString());
		Result["path"] = TCHAR_TO_UTF8(*TimeSource->GetPathName());
		Result["active"] = TimeSource->IsTimeSourceActive();
		Result["use_frame_rate"] = TimeSource->GetUseFrameRate();
		Result["frame_rate"] = TimeSource->GetFrameRate();
		Result["last_time_elapsed"] = TimeSource->GetLastTimeElapsed();
		Result["properties"] = NeoLuaProperty::ReadAsTable(TimeSource, Lua);
		return Result;
	}

	sol::table VectorToTable(sol::state_view Lua, const FVector& Value)
	{
		sol::table Result = Lua.create_table();
		Result["x"] = Value.X;
		Result["y"] = Value.Y;
		Result["z"] = Value.Z;
		Result["X"] = Value.X;
		Result["Y"] = Value.Y;
		Result["Z"] = Value.Z;
		return Result;
	}

	sol::table RotatorToTable(sol::state_view Lua, const FRotator& Value)
	{
		sol::table Result = Lua.create_table();
		Result["pitch"] = Value.Pitch;
		Result["yaw"] = Value.Yaw;
		Result["roll"] = Value.Roll;
		Result["Pitch"] = Value.Pitch;
		Result["Yaw"] = Value.Yaw;
		Result["Roll"] = Value.Roll;
		return Result;
	}

	sol::table ContextToTable(sol::state_view Lua, UPropertyAnimatorCoreContext* Context, int32 Index)
	{
		sol::table Result = Lua.create_table();
		if (!Context)
		{
			Result["valid"] = false;
			return Result;
		}

		Result["valid"] = true;
		Result["index"] = Index;
		Result["class"] = TCHAR_TO_UTF8(*Context->GetClass()->GetName());
		Result["animated"] = Context->IsAnimated();
		Result["magnitude"] = Context->GetMagnitude();
		Result["time_offset"] = Context->GetTimeOffset();
		Result["mode"] = TCHAR_TO_UTF8(*EnumValueToString(StaticEnum<EPropertyAnimatorCoreMode>(), static_cast<int64>(Context->GetMode())));
		Result["property"] = PropertyDataToTable(Lua, Context->GetAnimatedProperty());
		Result["resolver"] = ResolverToTable(Lua, Context->GetAnimatedProperty());
		Result["properties"] = NeoLuaProperty::ReadAsTable(Context, Lua);
		if (UPropertyAnimatorFloatContext* FloatContext = Cast<UPropertyAnimatorFloatContext>(Context))
		{
			Result["amplitude_min"] = FloatContext->GetAmplitudeMin();
			Result["amplitude_max"] = FloatContext->GetAmplitudeMax();
		}
		else if (UPropertyAnimatorVectorContext* VectorContext = Cast<UPropertyAnimatorVectorContext>(Context))
		{
			Result["amplitude_min"] = VectorToTable(Lua, VectorContext->GetAmplitudeMin());
			Result["amplitude_max"] = VectorToTable(Lua, VectorContext->GetAmplitudeMax());
		}
		else if (UPropertyAnimatorRotatorContext* RotatorContext = Cast<UPropertyAnimatorRotatorContext>(Context))
		{
			Result["amplitude_min"] = RotatorToTable(Lua, RotatorContext->GetAmplitudeMin());
			Result["amplitude_max"] = RotatorToTable(Lua, RotatorContext->GetAmplitudeMax());
		}
		return Result;
	}

	sol::table AnimatorToTable(sol::state_view Lua, UPropertyAnimatorCoreBase* Animator, int32 Index)
	{
		sol::table Result = Lua.create_table();
		if (!Animator)
		{
			Result["valid"] = false;
			return Result;
		}

		Result["valid"] = true;
		Result["index"] = Index;
		Result["class"] = TCHAR_TO_UTF8(*Animator->GetClass()->GetName());
		Result["path"] = TCHAR_TO_UTF8(*Animator->GetClass()->GetPathName());
		Result["enabled"] = Animator->GetAnimatorEnabled();
		Result["display_name"] = TCHAR_TO_UTF8(*Animator->GetAnimatorDisplayName().ToString());
		Result["override_time_source"] = Animator->GetOverrideTimeSource();
		Result["time_source_name"] = TCHAR_TO_UTF8(*Animator->GetTimeSourceName().ToString());
		Result["linked_property_count"] = Animator->GetLinkedPropertiesCount();
		Result["properties"] = NeoLuaProperty::ReadAsTable(Animator, Lua);
		if (Cast<UPropertyAnimatorCounter>(Animator))
		{
			Result["counter_format"] = CounterFormatToTable(Lua, GetCounterCustomFormat(Animator));
		}
		if (UPropertyAnimatorSoundWave* SoundWave = Cast<UPropertyAnimatorSoundWave>(Animator))
		{
			const double SampleTime = GetSoundWaveAnalyzer(SoundWave)
				? FMath::Clamp(static_cast<double>(GetSoundWaveAnalyzer(SoundWave)->DurationInSeconds) * 0.5, 0.0, TNumericLimits<double>::Max())
				: 0.0;
			Result["sound_wave_analyzer"] = SoundWaveAnalyzerToTable(Lua, SoundWave, SampleTime);
		}

		sol::table Linked = Lua.create_table();
		int32 LinkedIndex = 0;
		for (UPropertyAnimatorCoreContext* Context : Animator->GetLinkedPropertiesContext())
		{
			Linked[++LinkedIndex] = ContextToTable(Lua, Context, LinkedIndex);
		}
		Result["linked_properties"] = Linked;
		return Result;
	}

	sol::table ActorInfo(sol::state_view Lua, AActor* Actor)
	{
		sol::table Result = Lua.create_table();
		Result["actor"] = Actor ? TCHAR_TO_UTF8(*Actor->GetActorLabel()) : "";
		UPropertyAnimatorCoreComponent* Component = FindAnimatorComponent(Actor);
		Result["has_component"] = Component != nullptr;
		if (!Component)
		{
			Result["animator_count"] = 0;
			Result["animators"] = Lua.create_table();
			return Result;
		}

		Result["component"] = TCHAR_TO_UTF8(*Component->GetName());
		Result["animators_enabled"] = Component->GetAnimatorsEnabled();
		Result["animators_magnitude"] = Component->GetAnimatorsMagnitude();
		Result["animators_time_source_name"] = TCHAR_TO_UTF8(*Component->GetAnimatorsTimeSourceName().ToString());
		Result["active_time_source"] = TimeSourceToTable(Lua, Component->GetAnimatorsActiveTimeSource());
		Result["animator_count"] = Component->GetAnimatorsCount();

		sol::table Animators = Lua.create_table();
		int32 Index = 0;
		for (const TObjectPtr<UPropertyAnimatorCoreBase>& Animator : Component->GetAnimators())
		{
			Animators[++Index] = AnimatorToTable(Lua, Animator.Get(), Index);
		}
		Result["animators"] = Animators;
		return Result;
	}

	UClass* ResolveAnimatorClass(UPropertyAnimatorCoreSubsystem* Subsystem, const FString& Name)
	{
		if (!Subsystem)
		{
			return nullptr;
		}

		if (UClass* DirectClass = ResolveClass(Name))
		{
			if (DirectClass->IsChildOf(UPropertyAnimatorCoreBase::StaticClass()) && Subsystem->IsAnimatorClassRegistered(DirectClass))
			{
				return DirectClass;
			}
		}

		for (UPropertyAnimatorCoreBase* AnimatorCdo : Subsystem->GetAvailableAnimators())
		{
			if (!AnimatorCdo)
			{
				continue;
			}

			UClass* Class = AnimatorCdo->GetClass();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
			const TSharedRef<const FPropertyAnimatorCoreMetadata> Metadata = AnimatorCdo->GetAnimatorMetadata();
			if (Class->GetName().Equals(Name, ESearchCase::IgnoreCase)
				|| Class->GetPathName().Equals(Name, ESearchCase::IgnoreCase)
				|| Metadata->Name.ToString().Equals(Name, ESearchCase::IgnoreCase)
				|| Metadata->DisplayName.ToString().Equals(Name, ESearchCase::IgnoreCase))
#else
			if (Class->GetName().Equals(Name, ESearchCase::IgnoreCase)
				|| Class->GetPathName().Equals(Name, ESearchCase::IgnoreCase)
				|| AnimatorCdo->GetAnimatorOriginalName().ToString().Equals(Name, ESearchCase::IgnoreCase)
				|| AnimatorCdo->GetAnimatorDisplayName().ToString().Equals(Name, ESearchCase::IgnoreCase))
#endif
			{
				return Class;
			}
		}

		return nullptr;
	}

	UClass* ResolvePresetFilterClass(const FString& Kind)
	{
		if (Kind.Equals(TEXT("animator"), ESearchCase::IgnoreCase)
			|| Kind.Equals(TEXT("animators"), ESearchCase::IgnoreCase)
			|| Kind.Equals(TEXT("animator_presets"), ESearchCase::IgnoreCase))
		{
			return UPropertyAnimatorCoreAnimatorPreset::StaticClass();
		}
		if (Kind.Equals(TEXT("property"), ESearchCase::IgnoreCase)
			|| Kind.Equals(TEXT("properties"), ESearchCase::IgnoreCase)
			|| Kind.Equals(TEXT("property_presets"), ESearchCase::IgnoreCase))
		{
			return UPropertyAnimatorCorePropertyPreset::StaticClass();
		}
		return UPropertyAnimatorCorePresetBase::StaticClass();
	}

	UPropertyAnimatorCorePresetBase* ResolvePreset(
		UPropertyAnimatorCoreSubsystem* Subsystem,
		const FString& PresetName,
		UClass* FilterClass,
		AActor* Actor,
		UPropertyAnimatorCoreBase* Animator,
		bool bSupportedOnly)
	{
		if (!Subsystem || PresetName.IsEmpty() || !FilterClass)
		{
			return nullptr;
		}

		const TSet<UPropertyAnimatorCorePresetBase*> Presets = (bSupportedOnly && Actor && Animator)
			? Subsystem->GetSupportedPresets(Actor, Animator, FilterClass)
			: Subsystem->GetAvailablePresets(FilterClass);

		for (UPropertyAnimatorCorePresetBase* Preset : Presets)
		{
			if (!Preset)
			{
				continue;
			}

			const FString Name = Preset->GetPresetName().ToString();
			const FString DisplayName = GetPresetDisplayNameString(Preset);
			const FString ClassName = Preset->GetClass()->GetName();
			if (Name.Equals(PresetName, ESearchCase::IgnoreCase)
				|| DisplayName.Equals(PresetName, ESearchCase::IgnoreCase)
				|| ClassName.Equals(PresetName, ESearchCase::IgnoreCase)
				|| Preset->GetClass()->GetPathName().Equals(PresetName, ESearchCase::IgnoreCase))
			{
				return Preset;
			}
		}

		return nullptr;
	}

	FString NormalizePresetObjectPath(const FString& InPath)
	{
		if (InPath.IsEmpty())
		{
			return FString();
		}

		if (InPath.Contains(TEXT(".")))
		{
			return InPath;
		}

		const FString AssetName = FPackageName::GetLongPackageAssetName(InPath);
		return AssetName.IsEmpty() ? InPath : FString::Printf(TEXT("%s.%s"), *InPath, *AssetName);
	}

	bool ParsePresetAssetPath(const FString& InPath, FString& OutPackageName, FString& OutAssetName, FString& OutError)
	{
		OutPackageName = FPackageName::ObjectPathToPackageName(NormalizePresetObjectPath(InPath));
		OutAssetName = FPackageName::GetLongPackageAssetName(OutPackageName);
		if (OutPackageName.IsEmpty() || OutAssetName.IsEmpty())
		{
			OutError = TEXT("asset_path must be a /Game package path");
			return false;
		}

		FText Reason;
		if (!FPackageName::IsValidLongPackageName(OutPackageName, false, &Reason))
		{
			OutError = FString::Printf(TEXT("invalid package path '%s': %s"), *OutPackageName, *Reason.ToString());
			return false;
		}

		return true;
	}

	UPropertyAnimatorCorePresetBase* LoadPresetAsset(const FString& AssetPath)
	{
		const FString ObjectPath = NormalizePresetObjectPath(AssetPath);
		return ObjectPath.IsEmpty()
			? nullptr
			: Cast<UPropertyAnimatorCorePresetBase>(StaticLoadObject(UPropertyAnimatorCorePresetBase::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet));
	}

	UPropertyAnimatorCorePresetBase* CreatePresetAsset(const FString& AssetPath, UClass* PresetClass, FName PresetName, const TArray<IPropertyAnimatorCorePresetable*>& PresetableItems, FString& OutError)
	{
		if (!PresetClass || !PresetClass->IsChildOf<UPropertyAnimatorCorePresetBase>() || PresetClass->HasAnyClassFlags(CLASS_Abstract))
		{
			OutError = TEXT("preset class is not concrete");
			return nullptr;
		}
		if (PresetableItems.IsEmpty())
		{
			OutError = TEXT("no presetable items selected");
			return nullptr;
		}

		FString PackageName;
		FString AssetName;
		if (!ParsePresetAssetPath(AssetPath, PackageName, AssetName, OutError))
		{
			return nullptr;
		}

		UPackage* Package = CreatePackage(*PackageName);
		if (!Package)
		{
			OutError = TEXT("CreatePackage failed");
			return nullptr;
		}

		if (StaticFindObject(nullptr, Package, *AssetName))
		{
			OutError = FString::Printf(TEXT("asset already exists: %s"), *NormalizePresetObjectPath(PackageName));
			return nullptr;
		}

		UPropertyAnimatorCorePresetBase* Preset = NewObject<UPropertyAnimatorCorePresetBase>(
			Package,
			PresetClass,
			*AssetName,
			RF_Public | RF_Standalone | RF_Transactional);
		if (!Preset)
		{
			OutError = TEXT("NewObject preset failed");
			return nullptr;
		}

		Preset->CreatePreset(PresetName.IsNone() ? FName(*AssetName) : PresetName, PresetableItems);
		if (!Preset->LoadPreset())
		{
			Preset->ClearFlags(RF_Public | RF_Standalone);
			OutError = TEXT("created preset archive did not load");
			return nullptr;
		}

		Package->MarkPackageDirty();
		FAssetRegistryModule::AssetCreated(Preset);
		return Preset;
	}

	sol::table PresetToTable(sol::state_view Lua, UPropertyAnimatorCorePresetBase* Preset, AActor* Actor, UPropertyAnimatorCoreBase* Animator, int32 Index)
	{
		sol::table Entry = Lua.create_table();
		if (!Preset)
		{
			Entry["valid"] = false;
			return Entry;
		}

		Entry["valid"] = true;
		Entry["index"] = Index;
		Entry["class"] = TCHAR_TO_UTF8(*Preset->GetClass()->GetName());
		Entry["path"] = TCHAR_TO_UTF8(*Preset->GetClass()->GetPathName());
		Entry["name"] = TCHAR_TO_UTF8(*Preset->GetPresetName().ToString());
		Entry["display_name"] = TCHAR_TO_UTF8(*GetPresetDisplayNameString(Preset));
		Entry["asset_path"] = TCHAR_TO_UTF8(*Preset->GetPathName());
		Entry["package_name"] = Preset->GetOutermost() ? TCHAR_TO_UTF8(*Preset->GetOutermost()->GetName()) : "";
		Entry["kind"] = Preset->IsA<UPropertyAnimatorCoreAnimatorPreset>() ? "animator"
			: Preset->IsA<UPropertyAnimatorCorePropertyPreset>() ? "property"
			: "base";
		if (UPropertyAnimatorCoreAnimatorPreset* AnimatorPreset = Cast<UPropertyAnimatorCoreAnimatorPreset>(Preset))
		{
			if (UPropertyAnimatorCoreBase* Template = AnimatorPreset->GetAnimatorTemplate())
			{
				Entry["target_animator_class"] = TCHAR_TO_UTF8(*Template->GetClass()->GetName());
			}
		}
		Entry["supported"] = (Actor && Animator) ? Preset->IsPresetSupported(Actor, Animator) : false;
		Entry["applied"] = Animator ? Preset->IsPresetApplied(Animator) : false;
		Entry["properties"] = NeoLuaProperty::ReadAsTable(Preset, Lua);
		return Entry;
	}

	void ConfigureAnimator(UPropertyAnimatorCoreBase* Animator, const sol::table& Params)
	{
		if (!Animator)
		{
			return;
		}

		if (auto Enabled = Params.get<sol::optional<bool>>("enabled"))
		{
			Animator->SetAnimatorEnabled(Enabled.value());
		}
		if (auto DisplayName = Params.get<sol::optional<std::string>>("display_name"))
		{
			Animator->SetAnimatorDisplayName(FName(*ToFString(DisplayName.value())));
		}
		if (auto OverrideTimeSource = Params.get<sol::optional<bool>>("override_time_source"))
		{
			Animator->SetOverrideTimeSource(OverrideTimeSource.value());
		}
		if (auto TimeSource = Params.get<sol::optional<std::string>>("time_source"))
		{
			Animator->SetTimeSourceName(FName(*ToFString(TimeSource.value())));
		}

		if (UPropertyAnimatorNumericBase* Numeric = Cast<UPropertyAnimatorNumericBase>(Animator))
		{
			if (auto Magnitude = Params.get<sol::optional<double>>("magnitude"))
			{
				Numeric->SetMagnitude(static_cast<float>(Magnitude.value()));
			}
			if (auto CycleMode = Params.get<sol::optional<std::string>>("cycle_mode"))
			{
				const FString ModeName = ToFString(CycleMode.value());
				if (ModeName.Equals(TEXT("DoOnce"), ESearchCase::IgnoreCase))
				{
					Numeric->SetCycleMode(EPropertyAnimatorCycleMode::DoOnce);
				}
				else if (ModeName.Equals(TEXT("Loop"), ESearchCase::IgnoreCase))
				{
					Numeric->SetCycleMode(EPropertyAnimatorCycleMode::Loop);
				}
				else if (ModeName.Equals(TEXT("PingPong"), ESearchCase::IgnoreCase))
				{
					Numeric->SetCycleMode(EPropertyAnimatorCycleMode::PingPong);
				}
			}
			if (auto CycleDuration = Params.get<sol::optional<double>>("cycle_duration"))
			{
				Numeric->SetCycleDuration(static_cast<float>(CycleDuration.value()));
			}
			if (auto CycleGap = Params.get<sol::optional<double>>("cycle_gap_duration"))
			{
				Numeric->SetCycleGapDuration(static_cast<float>(CycleGap.value()));
			}
			if (auto RandomOffset = Params.get<sol::optional<bool>>("random_time_offset"))
			{
				Numeric->SetRandomTimeOffset(RandomOffset.value());
			}
			if (auto Seed = Params.get<sol::optional<int>>("seed"))
			{
				Numeric->SetSeed(Seed.value());
			}
		}

		if (UPropertyAnimatorWiggle* Wiggle = Cast<UPropertyAnimatorWiggle>(Animator))
		{
			if (auto Frequency = Params.get<sol::optional<double>>("frequency"))
			{
				Wiggle->SetFrequency(static_cast<float>(Frequency.value()));
			}
		}

		if (UPropertyAnimatorCounter* CounterAnimator = Cast<UPropertyAnimatorCounter>(Animator))
		{
			if (auto bUseCustomFormat = Params.get<sol::optional<bool>>("use_custom_format"))
			{
				SetBoolProperty(CounterAnimator, TEXT("bUseCustomFormat"), bUseCustomFormat.value());
			}
			if (auto PresetFormat = Params.get<sol::optional<std::string>>("preset_format"))
			{
				SetNameProperty(CounterAnimator, TEXT("PresetFormatName"), ToFString(PresetFormat.value()));
			}
			if (auto CustomFormat = Params.get<sol::optional<sol::table>>("custom_format"))
			{
				SetCounterCustomFormat(CounterAnimator, CounterFormatFromTable(CustomFormat.value()));
				SetBoolProperty(CounterAnimator, TEXT("bUseCustomFormat"), true);
			}
		}

		if (UPropertyAnimatorSoundWave* SoundWaveAnimator = Cast<UPropertyAnimatorSoundWave>(Animator))
		{
			if (auto SampledSoundWave = Params.get<sol::optional<std::string>>("sampled_sound_wave"))
			{
				if (USoundWave* SoundWave = LoadObject<USoundWave>(nullptr, *ToFString(SampledSoundWave.value())))
				{
					SoundWaveAnimator->SetSampledSoundWave(SoundWave);
				}
			}
			if (auto bLoop = Params.get<sol::optional<bool>>("loop"))
			{
				SoundWaveAnimator->SetLoop(bLoop.value());
			}
		}

		if (UPropertyAnimatorCurve* CurveAnimator = Cast<UPropertyAnimatorCurve>(Animator))
		{
			if (auto WaveCurve = Params.get<sol::optional<std::string>>("wave_curve"))
			{
				SetObjectPathProperty(CurveAnimator, TEXT("WaveCurve"), ToFString(WaveCurve.value()));
			}
			if (auto bEaseInEnabled = Params.get<sol::optional<bool>>("ease_in_enabled"))
			{
				SetBoolProperty(CurveAnimator, TEXT("bEaseInEnabled"), bEaseInEnabled.value());
			}
			if (auto EaseInCurve = Params.get<sol::optional<std::string>>("ease_in_curve"))
			{
				const double EaseInDuration = Params.get_or("ease_in_duration", 0.0);
				SetCurveEasingProperty(CurveAnimator, TEXT("EaseIn"), ToFString(EaseInCurve.value()), EaseInDuration);
			}
			if (auto bEaseOutEnabled = Params.get<sol::optional<bool>>("ease_out_enabled"))
			{
				SetBoolProperty(CurveAnimator, TEXT("bEaseOutEnabled"), bEaseOutEnabled.value());
			}
			if (auto EaseOutCurve = Params.get<sol::optional<std::string>>("ease_out_curve"))
			{
				const double EaseOutDuration = Params.get_or("ease_out_duration", 0.0);
				SetCurveEasingProperty(CurveAnimator, TEXT("EaseOut"), ToFString(EaseOutCurve.value()), EaseOutDuration);
			}
		}

		if (auto Props = Params.get<sol::optional<sol::table>>("properties"))
		{
			FString Error;
			TArray<FString> Warnings;
			NeoLuaProperty::ApplyTable(Animator, Props.value(), Error, &Warnings);
		}
	}

	void ConfigureContext(UPropertyAnimatorCoreContext* Context, const sol::table& Params)
	{
		if (!Context)
		{
			return;
		}

		if (auto Animated = Params.get<sol::optional<bool>>("animated"))
		{
			Context->SetAnimated(Animated.value());
		}
		if (auto Magnitude = Params.get<sol::optional<double>>("magnitude"))
		{
			Context->SetMagnitude(static_cast<float>(Magnitude.value()));
		}
		if (auto TimeOffset = Params.get<sol::optional<double>>("time_offset"))
		{
			Context->SetTimeOffset(TimeOffset.value());
		}
		if (auto Mode = Params.get<sol::optional<std::string>>("mode"))
		{
			const FString ModeName = ToFString(Mode.value());
			if (ModeName.Equals(TEXT("additive"), ESearchCase::IgnoreCase))
			{
				Context->SetMode(EPropertyAnimatorCoreMode::Additive);
			}
			else if (ModeName.Equals(TEXT("absolute"), ESearchCase::IgnoreCase))
			{
				Context->SetMode(EPropertyAnimatorCoreMode::Absolute);
			}
		}
		if (auto Props = Params.get<sol::optional<sol::table>>("properties"))
		{
			FString Error;
			TArray<FString> Warnings;
			NeoLuaProperty::ApplyTable(Context, Props.value(), Error, &Warnings);
		}
	}
}

class FNSAIPropertyAnimatorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildPropertyAnimatorDescriptor());
		Registrar.RegisterLuaBinding(
			PropertyAnimatorExtensionId,
			TEXT("PropertyAnimator"),
			{
				{ TEXT("property_animator_actor(actor)"), TEXT("Open a Property Animator actor handle by label/name"), TEXT("handle or nil") },
				{ TEXT("handle:info()"), TEXT("Inspect animator component, animators, linked properties, and UPROPERTY state"), TEXT("table") },
				{ TEXT("handle:list(kind, opts?)"), TEXT("List registered animators, time sources, presets, handlers, resolvers, or converters"), TEXT("table[]") },
				{ TEXT("handle:configure_time_source(opts)"), TEXT("Configure the component's active time-source UObject; opts {properties={...}}"), TEXT("time-source table or nil") },
				{ TEXT("handle:add(animator, opts?)"), TEXT("Create an animator through UPropertyAnimatorCoreSubsystem and configure exported fields"), TEXT("animator table or nil") },
				{ TEXT("handle:configure(index, opts)"), TEXT("Configure an animator by 1-based index"), TEXT("animator table or nil") },
				{ TEXT("handle:apply_preset(index, preset, opts?)"), TEXT("Apply a registered Property Animator preset through UPropertyAnimatorCoreSubsystem"), TEXT("animator table or nil") },
				{ TEXT("handle:unapply_preset(index, preset, opts?)"), TEXT("Unapply a registered Property Animator preset through UPropertyAnimatorCoreSubsystem"), TEXT("animator table or nil") },
				{ TEXT("handle:create_preset_asset(kind, index, opts)"), TEXT("Export an animator or linked-property preset into a real UPropertyAnimatorCore preset asset"), TEXT("preset table or nil") },
				{ TEXT("handle:inspect_preset_asset(asset_path, opts?)"), TEXT("Load and inspect a Property Animator preset asset"), TEXT("preset table or nil") },
				{ TEXT("handle:apply_preset_asset(index, asset_path)"), TEXT("Load and apply a Property Animator preset asset through UPropertyAnimatorCoreSubsystem"), TEXT("animator table or nil") },
				{ TEXT("handle:save_counter_format_preset(index)"), TEXT("Invoke Counter animator's real SaveCustomFormatAsPreset editor operation"), TEXT("animator table or nil") },
				{ TEXT("handle:sample_sound_loudness(index, seconds)"), TEXT("Sample a SoundWave animator's ULoudnessNRT normalized loudness"), TEXT("table or nil") },
				{ TEXT("handle:link(index, opts)"), TEXT("Link a reflected or resolver-backed property to an animator; opts {owner?, component?, property?}|{locator?}|{resolver, property?}, context?, resolver_config?"), TEXT("animator table or nil") },
				{ TEXT("handle:configure_property(animator_index, property_index, opts)"), TEXT("Configure linked-property context state and optional resolver_config"), TEXT("context table or nil") },
				{ TEXT("handle:unlink(animator_index, property_index)"), TEXT("Unlink a linked property context"), TEXT("animator table or nil") },
				{ TEXT("handle:remove(index)"), TEXT("Remove an animator through UPropertyAnimatorCoreSubsystem"), TEXT("actor info or nil") },
			},
			FLuaBindingFunc::CreateLambda([](sol::state& Lua, FLuaSessionData& Session)
			{
				Lua.set_function("property_animator_actor", [&Session](const std::string& ActorName, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				UWorld* World = GetEditorWorld();
				if (!World)
				{
					Session.Log(TEXT("[FAIL] property_animator_actor -> no editor world"));
					return sol::lua_nil;
				}

				AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, ToFString(ActorName));
				if (!Actor)
				{
					Session.Log(TEXT("[FAIL] property_animator_actor -> actor not found"));
					return sol::lua_nil;
				}

				sol::table Handle = LuaView.create_table();
				Handle["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());

				Handle["info"] = [Actor](sol::table, sol::this_state InnerS) -> sol::table
				{
					return ActorInfo(sol::state_view(InnerS), Actor);
				};

				Handle["list"] = [Actor](sol::table, sol::optional<std::string> Kind, sol::optional<sol::table> Params, sol::this_state InnerS) -> sol::table
				{
					sol::state_view InnerLua(InnerS);
					sol::table Result = InnerLua.create_table();
					UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
					if (!Subsystem)
					{
						return Result;
					}

					const FString RequestedKind = Kind.has_value() ? ToFString(Kind.value()) : TEXT("animators");
					if (!RequestedKind.Equals(TEXT("animators"), ESearchCase::IgnoreCase))
					{
						if (RequestedKind.Equals(TEXT("time_sources"), ESearchCase::IgnoreCase))
						{
							int32 Index = 0;
							for (TObjectIterator<UClass> It; It; ++It)
							{
								UClass* Class = *It;
								if (!Class
									|| Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
									|| !Class->IsChildOf(UPropertyAnimatorCoreTimeSourceBase::StaticClass())
									|| !Subsystem->IsTimeSourceClassRegistered(Class))
								{
									continue;
								}

								const UPropertyAnimatorCoreTimeSourceBase* TimeSourceCdo = Class->GetDefaultObject<UPropertyAnimatorCoreTimeSourceBase>();
								if (!TimeSourceCdo)
								{
									continue;
								}

								sol::table Entry = InnerLua.create_table();
								Entry["index"] = ++Index;
								Entry["name"] = TCHAR_TO_UTF8(*TimeSourceCdo->GetTimeSourceName().ToString());
								Entry["class"] = TCHAR_TO_UTF8(*Class->GetName());
								Entry["path"] = TCHAR_TO_UTF8(*Class->GetPathName());
								Result[Index] = Entry;
							}
						}
						else if (RequestedKind.Equals(TEXT("presets"), ESearchCase::IgnoreCase))
						{
							int32 AnimatorIndex = 0;
							bool bSupportedOnly = false;
							UClass* PresetFilterClass = UPropertyAnimatorCorePresetBase::StaticClass();
							if (Params.has_value())
							{
								AnimatorIndex = Params.value().get_or("animator_index", 0);
								bSupportedOnly = Params.value().get_or("supported", false);
								if (auto PresetKind = Params.value().get<sol::optional<std::string>>("kind"))
								{
									PresetFilterClass = ResolvePresetFilterClass(ToFString(PresetKind.value()));
								}
							}

							UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, AnimatorIndex);
							const TSet<UPropertyAnimatorCorePresetBase*> Presets = (bSupportedOnly && Animator)
								? Subsystem->GetSupportedPresets(Actor, Animator, PresetFilterClass)
								: Subsystem->GetAvailablePresets(PresetFilterClass);
							int32 Index = 0;
							for (UPropertyAnimatorCorePresetBase* Preset : Presets)
							{
								Result[++Index] = PresetToTable(InnerLua, Preset, Actor, Animator, Index);
							}
						}
						else if (RequestedKind.Equals(TEXT("handlers"), ESearchCase::IgnoreCase)
							|| RequestedKind.Equals(TEXT("resolvers"), ESearchCase::IgnoreCase)
							|| RequestedKind.Equals(TEXT("converters"), ESearchCase::IgnoreCase))
						{
							int32 Index = 0;
							for (TObjectIterator<UClass> It; It; ++It)
							{
								UClass* Class = *It;
								if (!Class || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
								{
									continue;
								}

								bool bRegistered = false;
								FString Name = Class->GetName();
								if (RequestedKind.Equals(TEXT("handlers"), ESearchCase::IgnoreCase)
									&& Class->IsChildOf(UPropertyAnimatorCoreHandlerBase::StaticClass()))
								{
									bRegistered = Subsystem->IsHandlerClassRegistered(Class);
								}
								else if (RequestedKind.Equals(TEXT("resolvers"), ESearchCase::IgnoreCase)
									&& Class->IsChildOf(UPropertyAnimatorCoreResolver::StaticClass()))
								{
									bRegistered = Subsystem->IsResolverClassRegistered(Class);
									if (const UPropertyAnimatorCoreResolver* ResolverCdo = Class->GetDefaultObject<UPropertyAnimatorCoreResolver>())
									{
										Name = ResolverCdo->GetResolverName().ToString();
									}
								}
								else if (RequestedKind.Equals(TEXT("converters"), ESearchCase::IgnoreCase)
									&& Class->IsChildOf(UPropertyAnimatorCoreConverterBase::StaticClass()))
								{
									bRegistered = Subsystem->IsConverterClassRegistered(Class);
								}

								if (!bRegistered)
								{
									continue;
								}

								sol::table Entry = InnerLua.create_table();
								Entry["index"] = ++Index;
								Entry["class"] = TCHAR_TO_UTF8(*Class->GetName());
								Entry["path"] = TCHAR_TO_UTF8(*Class->GetPathName());
								Entry["name"] = TCHAR_TO_UTF8(*Name);
								Result[Index] = Entry;
							}
						}
						return Result;
					}

					int32 Index = 0;
					for (UPropertyAnimatorCoreBase* AnimatorCdo : Subsystem->GetAvailableAnimators())
					{
						if (!AnimatorCdo)
						{
							continue;
							}
							UClass* Class = AnimatorCdo->GetClass();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
							const TSharedRef<const FPropertyAnimatorCoreMetadata> Metadata = AnimatorCdo->GetAnimatorMetadata();
							sol::table Entry = InnerLua.create_table();
							Entry["index"] = ++Index;
						Entry["class"] = TCHAR_TO_UTF8(*Class->GetName());
						Entry["path"] = TCHAR_TO_UTF8(*Class->GetPathName());
							Entry["name"] = TCHAR_TO_UTF8(*Metadata->Name.ToString());
							Entry["display_name"] = TCHAR_TO_UTF8(*Metadata->DisplayName.ToString());
							Entry["category"] = TCHAR_TO_UTF8(*Metadata->Category.ToString());
#else
							sol::table Entry = InnerLua.create_table();
							Entry["index"] = ++Index;
							Entry["class"] = TCHAR_TO_UTF8(*Class->GetName());
							Entry["path"] = TCHAR_TO_UTF8(*Class->GetPathName());
							Entry["name"] = TCHAR_TO_UTF8(*AnimatorCdo->GetAnimatorOriginalName().ToString());
							Entry["display_name"] = TCHAR_TO_UTF8(*AnimatorCdo->GetAnimatorDisplayName().ToString());
							Entry["category"] = TCHAR_TO_UTF8(*AnimatorCdo->GetAnimatorCategory().ToString());
#endif
							Result[Index] = Entry;
					}
					return Result;
				};

				Handle["configure_time_source"] = [Actor, &Session](sol::table, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreComponent* Component = FindAnimatorComponent(Actor);
					if (!Component)
					{
						Session.Log(TEXT("[FAIL] property_animator.configure_time_source -> component not found"));
						return sol::lua_nil;
					}

					UPropertyAnimatorCoreTimeSourceBase* TimeSource = Component->GetAnimatorsActiveTimeSource();
					if (!TimeSource)
					{
						Session.Log(TEXT("[FAIL] property_animator.configure_time_source -> active time source not found"));
						return sol::lua_nil;
					}

					if (auto Props = Params.get<sol::optional<sol::table>>("properties"))
					{
						FString Error;
						TArray<FString> Warnings;
						if (!NeoLuaProperty::ApplyTable(TimeSource, Props.value(), Error, &Warnings))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] property_animator.configure_time_source -> %s"), *Error));
							return sol::lua_nil;
						}
					}

					Session.Log(TEXT("[OK] property_animator.configure_time_source"));
					return sol::make_object(InnerLua, TimeSourceToTable(InnerLua, TimeSource));
				};

				Handle["add"] = [Actor, &Session](sol::table, const std::string& AnimatorName, sol::optional<sol::table> Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
					if (!Subsystem)
					{
						Session.Log(TEXT("[FAIL] property_animator.add -> subsystem unavailable"));
						return sol::lua_nil;
					}

					UClass* AnimatorClass = ResolveAnimatorClass(Subsystem, ToFString(AnimatorName));
					if (!AnimatorClass)
					{
						Session.Log(TEXT("[FAIL] property_animator.add -> animator class unavailable"));
						return sol::lua_nil;
					}

					UPropertyAnimatorCoreBase* Animator = Subsystem->CreateAnimator(Actor, AnimatorClass, nullptr, true);
					if (!Animator)
					{
						Session.Log(TEXT("[FAIL] property_animator.add -> CreateAnimator failed"));
						return sol::lua_nil;
					}

					if (Params.has_value())
					{
						ConfigureAnimator(Animator, Params.value());
					}
					Session.Log(TEXT("[OK] property_animator.add"));
					return sol::make_object(InnerLua, AnimatorToTable(InnerLua, Animator, FindAnimatorComponent(Actor)->GetAnimators().Find(Animator) + 1));
				};

				Handle["configure"] = [Actor, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					if (!Animator)
					{
						Session.Log(TEXT("[FAIL] property_animator.configure -> animator not found"));
						return sol::lua_nil;
					}
					ConfigureAnimator(Animator, Params);
					return sol::make_object(InnerLua, AnimatorToTable(InnerLua, Animator, Index));
				};

				Handle["apply_preset"] = [Actor, &Session](sol::table, int32 Index, const std::string& PresetName, sol::optional<sol::table> Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					if (!Subsystem || !Animator)
					{
						Session.Log(TEXT("[FAIL] property_animator.apply_preset -> animator/subsystem not found"));
						return sol::lua_nil;
					}

					UClass* PresetFilterClass = UPropertyAnimatorCorePresetBase::StaticClass();
					bool bSupportedOnly = true;
					if (Params.has_value())
					{
						bSupportedOnly = Params.value().get_or("supported", true);
						if (auto PresetKind = Params.value().get<sol::optional<std::string>>("kind"))
						{
							PresetFilterClass = ResolvePresetFilterClass(ToFString(PresetKind.value()));
						}
					}

					UPropertyAnimatorCorePresetBase* Preset = ResolvePreset(Subsystem, ToFString(PresetName), PresetFilterClass, Actor, Animator, bSupportedOnly);
					if (!Preset)
					{
						Session.Log(TEXT("[FAIL] property_animator.apply_preset -> preset not found"));
						return sol::lua_nil;
					}

					if (!Subsystem->ApplyAnimatorPreset(Animator, Preset, true))
					{
						Session.Log(TEXT("[FAIL] property_animator.apply_preset -> ApplyAnimatorPreset failed"));
						return sol::lua_nil;
					}

					Session.Log(TEXT("[OK] property_animator.apply_preset"));
					return sol::make_object(InnerLua, AnimatorToTable(InnerLua, Animator, Index));
				};

				Handle["unapply_preset"] = [Actor, &Session](sol::table, int32 Index, const std::string& PresetName, sol::optional<sol::table> Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					if (!Subsystem || !Animator)
					{
						Session.Log(TEXT("[FAIL] property_animator.unapply_preset -> animator/subsystem not found"));
						return sol::lua_nil;
					}

					UClass* PresetFilterClass = UPropertyAnimatorCorePresetBase::StaticClass();
					if (Params.has_value())
					{
						if (auto PresetKind = Params.value().get<sol::optional<std::string>>("kind"))
						{
							PresetFilterClass = ResolvePresetFilterClass(ToFString(PresetKind.value()));
						}
					}

					UPropertyAnimatorCorePresetBase* Preset = ResolvePreset(Subsystem, ToFString(PresetName), PresetFilterClass, Actor, Animator, false);
					if (!Preset)
					{
						Session.Log(TEXT("[FAIL] property_animator.unapply_preset -> preset not found"));
						return sol::lua_nil;
					}

					if (!Subsystem->UnapplyAnimatorPreset(Animator, Preset, true))
					{
						Session.Log(TEXT("[FAIL] property_animator.unapply_preset -> UnapplyAnimatorPreset failed"));
						return sol::lua_nil;
					}

					Session.Log(TEXT("[OK] property_animator.unapply_preset"));
					return sol::make_object(InnerLua, AnimatorToTable(InnerLua, Animator, Index));
				};

				Handle["create_preset_asset"] = [Actor, &Session](sol::table, const std::string& Kind, int32 Index, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					if (!Animator)
					{
						Session.Log(TEXT("[FAIL] property_animator.create_preset_asset -> animator not found"));
						return sol::lua_nil;
					}

					const FString AssetPath = ToFString(Params.get_or<std::string>("asset_path", ""));
					const FString PresetNameString = ToFString(Params.get_or<std::string>("name", ""));
					const FName PresetName = PresetNameString.IsEmpty() ? NAME_None : FName(*PresetNameString);
					TArray<IPropertyAnimatorCorePresetable*> PresetableItems;
					UClass* PresetClass = nullptr;

					const FString RequestedKind = ToFString(Kind);
					if (RequestedKind.Equals(TEXT("animator"), ESearchCase::IgnoreCase)
						|| RequestedKind.Equals(TEXT("animator_preset"), ESearchCase::IgnoreCase))
					{
						PresetClass = UPropertyAnimatorCoreAnimatorPreset::StaticClass();
						if (IPropertyAnimatorCorePresetable* Presetable = Cast<IPropertyAnimatorCorePresetable>(Animator))
						{
							PresetableItems.Add(Presetable);
						}
					}
					else if (RequestedKind.Equals(TEXT("property"), ESearchCase::IgnoreCase)
						|| RequestedKind.Equals(TEXT("property_preset"), ESearchCase::IgnoreCase))
					{
						PresetClass = UPropertyAnimatorCorePropertyPreset::StaticClass();
						TConstArrayView<UPropertyAnimatorCoreContext*> Contexts = Animator->GetLinkedPropertiesContext();
						TSet<int32> RequestedPropertyIndices;
						if (auto PropertyIndices = Params.get<sol::optional<sol::table>>("property_indices"))
						{
							for (auto&& Entry : PropertyIndices.value())
							{
								const sol::object Value = Entry.second;
								if (Value.is<int>())
								{
									RequestedPropertyIndices.Add(Value.as<int>());
								}
							}
						}

						for (int32 ContextIndex = 0; ContextIndex < Contexts.Num(); ++ContextIndex)
						{
							const int32 LuaIndex = ContextIndex + 1;
							if (!RequestedPropertyIndices.IsEmpty() && !RequestedPropertyIndices.Contains(LuaIndex))
							{
								continue;
							}
							if (IPropertyAnimatorCorePresetable* Presetable = Cast<IPropertyAnimatorCorePresetable>(Contexts[ContextIndex]))
							{
								PresetableItems.Add(Presetable);
							}
						}
					}
					else
					{
						Session.Log(TEXT("[FAIL] property_animator.create_preset_asset -> kind must be animator or property"));
						return sol::lua_nil;
					}

					FString Error;
					UPropertyAnimatorCorePresetBase* Preset = CreatePresetAsset(AssetPath, PresetClass, PresetName, PresetableItems, Error);
					if (!Preset)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] property_animator.create_preset_asset -> %s"), *Error));
						return sol::lua_nil;
					}

					Session.Log(TEXT("[OK] property_animator.create_preset_asset"));
					return sol::make_object(InnerLua, PresetToTable(InnerLua, Preset, Actor, Animator, 1));
				};

				Handle["inspect_preset_asset"] = [Actor, &Session](sol::table, const std::string& AssetPath, sol::optional<sol::table> Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCorePresetBase* Preset = LoadPresetAsset(ToFString(AssetPath));
					if (!Preset)
					{
						Session.Log(TEXT("[FAIL] property_animator.inspect_preset_asset -> preset asset not found"));
						return sol::lua_nil;
					}
					if (!Preset->LoadPreset())
					{
						Session.Log(TEXT("[FAIL] property_animator.inspect_preset_asset -> LoadPreset failed"));
						return sol::lua_nil;
					}

					int32 AnimatorIndex = 0;
					if (Params.has_value())
					{
						AnimatorIndex = Params.value().get_or("animator_index", 0);
					}
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, AnimatorIndex);
					return sol::make_object(InnerLua, PresetToTable(InnerLua, Preset, Actor, Animator, 1));
				};

				Handle["apply_preset_asset"] = [Actor, &Session](sol::table, int32 Index, const std::string& AssetPath, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					UPropertyAnimatorCorePresetBase* Preset = LoadPresetAsset(ToFString(AssetPath));
					if (!Subsystem || !Animator || !Preset)
					{
						Session.Log(TEXT("[FAIL] property_animator.apply_preset_asset -> animator/subsystem/preset not found"));
						return sol::lua_nil;
					}
					if (!Preset->LoadPreset())
					{
						Session.Log(TEXT("[FAIL] property_animator.apply_preset_asset -> LoadPreset failed"));
						return sol::lua_nil;
					}
					if (!Subsystem->ApplyAnimatorPreset(Animator, Preset, true))
					{
						Session.Log(TEXT("[FAIL] property_animator.apply_preset_asset -> ApplyAnimatorPreset failed"));
						return sol::lua_nil;
					}

					Session.Log(TEXT("[OK] property_animator.apply_preset_asset"));
					return sol::make_object(InnerLua, AnimatorToTable(InnerLua, Animator, Index));
				};

				Handle["save_counter_format_preset"] = [Actor, &Session](sol::table, int32 Index, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					UPropertyAnimatorCounter* Counter = Cast<UPropertyAnimatorCounter>(Animator);
					if (!Counter)
					{
						Session.Log(TEXT("[FAIL] property_animator.save_counter_format_preset -> counter animator not found"));
						return sol::lua_nil;
					}

					UFunction* SaveFunction = Counter->FindFunction(TEXT("SaveCustomFormatAsPreset"));
					if (!SaveFunction)
					{
						Session.Log(TEXT("[FAIL] property_animator.save_counter_format_preset -> SaveCustomFormatAsPreset unavailable"));
						return sol::lua_nil;
					}

					Counter->Modify();
					Counter->ProcessEvent(SaveFunction, nullptr);
					Session.Log(TEXT("[OK] property_animator.save_counter_format_preset"));
					return sol::make_object(InnerLua, AnimatorToTable(InnerLua, Counter, Index));
				};

				Handle["sample_sound_loudness"] = [Actor, &Session](sol::table, int32 Index, double Seconds, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					UPropertyAnimatorSoundWave* SoundWave = Cast<UPropertyAnimatorSoundWave>(Animator);
					if (!SoundWave)
					{
						Session.Log(TEXT("[FAIL] property_animator.sample_sound_loudness -> sound wave animator not found"));
						return sol::lua_nil;
					}

					ULoudnessNRT* Analyzer = GetSoundWaveAnalyzer(SoundWave);
					if (!Analyzer)
					{
						Session.Log(TEXT("[FAIL] property_animator.sample_sound_loudness -> analyzer not found"));
						return sol::lua_nil;
					}

					return sol::make_object(InnerLua, SoundWaveAnalyzerToTable(InnerLua, SoundWave, Seconds));
				};

				Handle["link"] = [Actor, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
					if (!Animator || !Subsystem)
					{
						Session.Log(TEXT("[FAIL] property_animator.link -> animator/subsystem not found"));
						return sol::lua_nil;
					}

					FPropertyAnimatorCoreData Data;
					FString Error;
					if (!BuildPropertyData(Actor, Params, Data, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] property_animator.link -> %s"), *Error));
						return sol::lua_nil;
					}

					if (!Animator->HasPropertySupport(Data, EPropertyAnimatorPropertySupport::All))
					{
						Session.Log(TEXT("[FAIL] property_animator.link -> animator does not support property"));
						return sol::lua_nil;
					}

					if (!Subsystem->LinkAnimatorProperty(Animator, Data, true))
					{
						Session.Log(TEXT("[FAIL] property_animator.link -> LinkAnimatorProperty failed"));
						return sol::lua_nil;
					}

					UPropertyAnimatorCoreContext* Context = Animator->GetLinkedPropertyContext(Data);
					if (auto ContextParams = Params.get<sol::optional<sol::table>>("context"))
					{
						ConfigureContext(Context, ContextParams.value());
					}
					if (auto ResolverParams = Params.get<sol::optional<sol::table>>("resolver_config"))
					{
						FString ResolverError;
						if (!ConfigureResolver(Data, ResolverParams.value(), ResolverError))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] property_animator.link -> %s"), *ResolverError));
							return sol::lua_nil;
						}
					}

					Session.Log(TEXT("[OK] property_animator.link"));
					return sol::make_object(InnerLua, AnimatorToTable(InnerLua, Animator, Index));
				};

				Handle["configure_property"] = [Actor, &Session](sol::table, int32 AnimatorIndex, int32 PropertyIndex, sol::table Params, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, AnimatorIndex);
					UPropertyAnimatorCoreContext* Context = GetContextByIndex(Animator, PropertyIndex);
					if (!Context)
					{
						Session.Log(TEXT("[FAIL] property_animator.configure_property -> linked property not found"));
						return sol::lua_nil;
					}
					ConfigureContext(Context, Params);
					if (auto ResolverParams = Params.get<sol::optional<sol::table>>("resolver_config"))
					{
						FString ResolverError;
						if (!ConfigureResolver(Context->GetAnimatedProperty(), ResolverParams.value(), ResolverError))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] property_animator.configure_property -> %s"), *ResolverError));
							return sol::lua_nil;
						}
					}
					return sol::make_object(InnerLua, ContextToTable(InnerLua, Context, PropertyIndex));
				};

				Handle["unlink"] = [Actor, &Session](sol::table, int32 AnimatorIndex, int32 PropertyIndex, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, AnimatorIndex);
					UPropertyAnimatorCoreContext* Context = GetContextByIndex(Animator, PropertyIndex);
					UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
					if (!Animator || !Context || !Subsystem)
					{
						Session.Log(TEXT("[FAIL] property_animator.unlink -> linked property not found"));
						return sol::lua_nil;
					}

					FPropertyAnimatorCoreData Data = Context->GetAnimatedProperty();
					if (!Subsystem->UnlinkAnimatorProperty(Animator, Data, true))
					{
						Session.Log(TEXT("[FAIL] property_animator.unlink -> UnlinkAnimatorProperty failed"));
						return sol::lua_nil;
					}
					return sol::make_object(InnerLua, AnimatorToTable(InnerLua, Animator, AnimatorIndex));
				};

				Handle["remove"] = [Actor, &Session](sol::table, int32 Index, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UPropertyAnimatorCoreBase* Animator = GetAnimatorByIndex(Actor, Index);
					UPropertyAnimatorCoreSubsystem* Subsystem = UPropertyAnimatorCoreSubsystem::Get();
					if (!Animator || !Subsystem)
					{
						Session.Log(TEXT("[FAIL] property_animator.remove -> animator not found"));
						return sol::lua_nil;
					}

					if (!Subsystem->RemoveAnimator(Animator, true))
					{
						Session.Log(TEXT("[FAIL] property_animator.remove -> RemoveAnimator failed"));
						return sol::lua_nil;
					}
					return sol::make_object(InnerLua, ActorInfo(InnerLua, Actor));
				};

				return sol::make_object(LuaView, Handle);
			});
			}));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(PropertyAnimatorExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAIPropertyAnimatorModule, NSAI_PropertyAnimator_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIPropertyAnimatorIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIPropertyAnimatorIntegrationUnavailableModule, NSAI_PropertyAnimator_Integration)
#endif
