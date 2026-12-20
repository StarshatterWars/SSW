/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026.
    All Rights Reserved.

    SUBSYSTEM:    StarshatterWars (Unreal Engine)
    FILE:         FormattingUtils.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Implementation for FormattingUtils helpers.
*/

#include "FormattingUtils.h"
#include "GameStructs_System.h"
#include "ShipDesign.h"
#include "ShipDesignRegistry.h"
#include "NavalPennant.h"

#include "UObject/UnrealType.h" // UEnum
#include "Logging/LogMacros.h"


// -----------------------------------------------------------------------------
// Legacy design class table (matches original Starshatter ordering)
// -----------------------------------------------------------------------------
static const char* GShipDesignClassName[32] =
{
    "Drone",          "Fighter",
    "Attack",         "LCA",
    "Courier",        "Cargo",

    "Corvette",       "Freighter",
    "Frigate",        "Destroyer",
    "Cruiser",        "Battleship",

    "Carrier",        "Dreadnaught",
    "Station",        "Farcaster",

    "Mine",           "DEFSAT",
    "COMSAT",         "SWACS",

    "Building",       "Factory",
    "SAM",            "EWR",
    "C3I",            "Starbase",

    "0x04000000",     "0x08000000",
    "0x10000000",     "0x20000000",
    "0x40000000",     "0x80000000"
};

// -----------------------------------------------------------------------------
// Enum display wrappers
// -----------------------------------------------------------------------------
FString UFormattingUtils::GetGroupTypeDisplayName(ECOMBATGROUP_TYPE Type)
{
    return EnumToDisplayString(Type);
}

FString UFormattingUtils::GetUnitTypeDisplayName(ECOMBATUNIT_TYPE Type)
{
    return EnumToDisplayString(Type);
}

// -----------------------------------------------------------------------------
// Ordinals
// -----------------------------------------------------------------------------
FString UFormattingUtils::GetOrdinal(int32 Id)
{
    // Keep behavior deterministic for <= 0 too
    const int32 AbsId = FMath::Abs(Id);
    const int32 LastTwo = AbsId % 100;

    const FString Num = FString::FromInt(Id);

    if (LastTwo >= 11 && LastTwo <= 13)
    {
        return Num + TEXT("th");
    }

    switch (AbsId % 10)
    {
    case 1:  return Num + TEXT("st");
    case 2:  return Num + TEXT("nd");
    case 3:  return Num + TEXT("rd");
    default: return Num + TEXT("th");
    }
}

// -----------------------------------------------------------------------------
// Empire helpers
// -----------------------------------------------------------------------------
EEMPIRE_NAME UFormattingUtils::GetEmpireTypeFromIndex(int32 Index)
{
    UEnum* EnumPtr = StaticEnum<EEMPIRE_NAME>();
    if (EnumPtr && Index >= 0 && Index < EnumPtr->NumEnums())
    {
        const int64 RawValue = EnumPtr->GetValueByIndex(Index);
        return static_cast<EEMPIRE_NAME>(RawValue);
    }

    UE_LOG(LogTemp, Warning, TEXT("GetEmpireTypeFromIndex: Invalid Index=%d"), Index);
    return EEMPIRE_NAME::Terellian;
}

int32 UFormattingUtils::GetIndexFromEmpireType(EEMPIRE_NAME Type)
{
    UEnum* EnumPtr = StaticEnum<EEMPIRE_NAME>();

    // Your old default was 8. Keep it to preserve UI behavior.
    int32 EmpireIndex = 8;

    if (EnumPtr)
    {
        const int64 Value = static_cast<int64>(Type);
        const int32 FoundIndex = EnumPtr->GetIndexByValue(Value);
        if (FoundIndex != INDEX_NONE)
        {
            EmpireIndex = FoundIndex;
        }
    }

    return EmpireIndex;
}

FString UFormattingUtils::GetEmpireTypeNameByIndex(int32 Index)
{
    UEnum* EnumPtr = StaticEnum<EEMPIRE_NAME>();
    if (!EnumPtr)
    {
        return TEXT("Invalid");
    }

    const int64 EnumValue = EnumPtr->GetValueByIndex(Index);
    return EnumPtr->GetDisplayNameTextByValue(EnumValue).ToString();
}

FString UFormattingUtils::GetEmpireDisplayName(EEMPIRE_NAME Empire)
{
    const UEnum* EnumPtr = StaticEnum<EEMPIRE_NAME>();
    if (!EnumPtr)
    {
        return TEXT("Invalid");
    }

    return EnumPtr->GetDisplayNameTextByValue(static_cast<int64>(Empire)).ToString();
}

FString UFormattingUtils::GetEmpireNameFromType(EEMPIRE_NAME Empire)
{
    switch (Empire)
    {
    case EEMPIRE_NAME::Terellian:    return TEXT("Terellian Alliance");
    case EEMPIRE_NAME::Marakan:      return TEXT("Marakan Hegemony");
    case EEMPIRE_NAME::Independent:  return TEXT("Independent System");
    case EEMPIRE_NAME::Dantari:      return TEXT("Dantari Separatists");
    case EEMPIRE_NAME::Zolon:        return TEXT("Zolon Empire");
    case EEMPIRE_NAME::Other:        return TEXT("Other");
    case EEMPIRE_NAME::Pirate:       return TEXT("Brotherhood of Iron");
    case EEMPIRE_NAME::Neutral:      return TEXT("Neutral");
    case EEMPIRE_NAME::Unknown:      return TEXT("Unknown");
    case EEMPIRE_NAME::Silessian:    return TEXT("Silessian Confederacy");
    case EEMPIRE_NAME::Solus:        return TEXT("Independent System of Solus");
    case EEMPIRE_NAME::Haiche:       return TEXT("Haiche Protectorate");
    default:                         return TEXT("Unknown");
    }
}

// -----------------------------------------------------------------------------
// Unit naming helpers
// -----------------------------------------------------------------------------
FString UFormattingUtils::GetUnitPrefixFromType(ECOMBATUNIT_TYPE Type)
{
    switch (Type)
    {
    case ECOMBATUNIT_TYPE::CRUISER:   return TEXT("CA-");
    case ECOMBATUNIT_TYPE::CARRIER:   return TEXT("CV-");
    case ECOMBATUNIT_TYPE::FRIGATE:   return TEXT("FF-");
    case ECOMBATUNIT_TYPE::DESTROYER: return TEXT("DD-");
    default:                          return TEXT("UNK-");
    }
}

// -----------------------------------------------------------------------------
// Design class helpers (GetDesignClass / GetDesignClassName / Display mask)
// -----------------------------------------------------------------------------
int32 UFormattingUtils::GetDesignClassFromName(const char* ClassName)
{
    if (!ClassName || !ClassName[0])
        return 0;

    for (int32 i = 0; i < 32; ++i)
    {
        if (GShipDesignClassName[i] && !_stricmp(ClassName, GShipDesignClassName[i]))
        {
            return (1 << i);
        }
    }

    return 0;
}

const char* UFormattingUtils::GetDesignClassName(int32 Mask)
{
    if (Mask != 0)
    {
        int32 Index = 0;
        int32 Temp = Mask;

        // Find first set bit
        while ((Temp & 1) == 0)
        {
            Temp >>= 1;
            ++Index;
            if (Index >= 32)
            {
                return "Unknown";
            }
        }

        if (Index >= 0 && Index < 32)
        {
            return GShipDesignClassName[Index] ? GShipDesignClassName[Index] : "Unknown";
        }
    }

    return "Unknown";
}

FString UFormattingUtils::GetDesignClassMaskDisplayString(int32 Mask)
{
    if (Mask == 0)
    {
        return TEXT("None");
    }

    TArray<FString> Parts;
    Parts.Reserve(8);

    for (int32 i = 0; i < 32; ++i)
    {
        const int32 Bit = (1 << i);
        if ((Mask & Bit) != 0)
        {
            const char* Name = GShipDesignClassName[i];
            Parts.Add(Name ? FString(Name) : TEXT("Unknown"));
        }
    }

    return FString::Join(Parts, TEXT(" | "));
}

// -----------------------------------------------------------------------------
// CLASSIFICATION helpers
// -----------------------------------------------------------------------------
static int32 ClassificationToMask(CLASSIFICATION V)
{
    return static_cast<int32>(static_cast<uint32>(V));
}

FString UFormattingUtils::GetClassificationName(CLASSIFICATION Value)
{
    // Prefer UENUM DisplayName if you add UMETA(DisplayName="...") in GameStructs.h
    const UEnum* EnumPtr = StaticEnum<CLASSIFICATION>();
    if (EnumPtr)
    {
        // If you pass combined flags, UE will not have a single display name.
        // This function is intended for a single enumerator.
        const int64 Raw = static_cast<int64>(static_cast<uint32>(Value));
        return EnumPtr->GetDisplayNameTextByValue(Raw).ToString();
    }

    // Fallback (should not hit if CLASSIFICATION is a UENUM)
    return TEXT("Unknown");
}

FString UFormattingUtils::GetClassificationMaskDisplayString(int32 Mask)
{
    if (Mask == 0)
    {
        return TEXT("None");
    }

    // Build from enum values, not hardcoded strings.
    // Note: this assumes each leaf enumerator is a single bit (which yours are).
    TArray<FString> Parts;
    Parts.Reserve(8);

    const UEnum* EnumPtr = StaticEnum<CLASSIFICATION>();
    if (!EnumPtr)
    {
        return TEXT("Invalid");
    }

    // Walk all enum entries, include only single-bit leaf flags (skip EMPTY and category masks)
    const int32 Num = EnumPtr->NumEnums();
    for (int32 i = 0; i < Num; ++i)
    {
        const int64 Raw = EnumPtr->GetValueByIndex(i);
        const uint32 V = static_cast<uint32>(Raw);

        if (V == 0)
        {
            continue; // EMPTY
        }

        // leaf = exactly one bit set
        const bool bSingleBit = (V & (V - 1)) == 0;

        // skip your category masks (multi-bit)
        if (!bSingleBit)
        {
            continue;
        }

        if ((static_cast<uint32>(Mask) & V) != 0)
        {
            Parts.Add(EnumPtr->GetDisplayNameTextByValue(Raw).ToString());
        }
    }

    if (Parts.Num() == 0)
    {
        return TEXT("None");
    }

    return FString::Join(Parts, TEXT(" | "));
}

FString UFormattingUtils::SanitizeEnumToken(const FString& In)
{
    FString S = In;
    S.TrimStartAndEndInline();

    // Unify separators:
    S.ReplaceInline(TEXT("\t"), TEXT(" "));
    S.ReplaceInline(TEXT("-"), TEXT("_"));
    S.ReplaceInline(TEXT(" "), TEXT("_"));

    // Collapse repeated underscores:
    while (S.Contains(TEXT("__")))
    {
        S.ReplaceInline(TEXT("__"), TEXT("_"));
    }

    // Optional: remove quotes
    S.ReplaceInline(TEXT("\""), TEXT(""));

    // Some legacy files might use lowercase:
    S = S.ToUpper();

    return S;
}

bool UFormattingUtils::GetRegionTypeFromString(const FString& InString, EOrbitalType& OutValue)
{
    const UEnum* Enum = StaticEnum<EOrbitalType>();
    if (!Enum)
        return false;

    const FString Key = SanitizeEnumToken(InString);

    // 0) Numeric (legacy sometimes stores ints)
    {
        int32 AsInt = 0;
        if (LexTryParseString(AsInt, *Key))
        {
            // Validate the int is a real enumerator value:
            const int32 Idx = Enum->GetIndexByValue((int64)AsInt);
            if (Idx != INDEX_NONE)
            {
                OutValue = static_cast<EOrbitalType>(Enum->GetValueByIndex(Idx));
                return true;
            }
        }
    }

    // 1) Name match (try raw, then try EnumName::Value)
    {
        // Try "PLANET"
        int64 Val = Enum->GetValueByNameString(Key);
        if (Val != INDEX_NONE)
        {
            OutValue = static_cast<EOrbitalType>(Val);
            return true;
        }

        // Try "EOrbitalType::PLANET"
        const FString Prefixed = FString::Printf(TEXT("%s::%s"), *Enum->GetName(), *Key);
        Val = Enum->GetValueByNameString(Prefixed);
        if (Val != INDEX_NONE)
        {
            OutValue = static_cast<EOrbitalType>(Val);
            return true;
        }
    }

    // 2) DisplayName match fallback
    for (int32 i = 0; i < Enum->NumEnums() - 1; ++i)
    {
        const FString Display = SanitizeEnumToken(Enum->GetDisplayNameTextByIndex(i).ToString());
        if (Display.Equals(Key, ESearchCase::IgnoreCase))
        {
            OutValue = static_cast<EOrbitalType>(Enum->GetValueByIndex(i));
            return true;
        }
    }

    return false;
}

FString UFormattingUtils::FormatTimeHMS(double Seconds)
{
    if (Seconds < 0.0)
        Seconds = 0.0;

    const int64 TotalSeconds = (int64)Seconds;
    const int64 H = TotalSeconds / 3600;
    const int64 M = (TotalSeconds % 3600) / 60;
    const int64 S = (TotalSeconds % 60);

    return FString::Printf(TEXT("%lld:%02lld:%02lld"), H, M, S);
}

FString UFormattingUtils::FormatDateFromUnixSeconds(int64 UnixSeconds)
{
    if (UnixSeconds <= 0)
        return TEXT("");

    const FDateTime DT = FDateTime::FromUnixTimestamp(UnixSeconds);
    return DT.ToString(TEXT("%Y-%m-%d"));
}

EShipEmpire UFormattingUtils::GetShipEmpireFromString(const FString& InString)
{
    if (InString.IsEmpty())
        return EShipEmpire::NONE;

    const FString Normalized = InString.TrimStartAndEnd().ToLower();

    UEnum* Enum = StaticEnum<EShipEmpire>();
    if (!Enum)
        return EShipEmpire::NONE;

    const int32 NumEnums = Enum->NumEnums();

    for (int32 i = 0; i < NumEnums; ++i)
    {
        // Skip hidden _MAX entry
#if WITH_EDITOR
        if (Enum->HasMetaData(TEXT("Hidden"), i)) continue;
#endif
        if (Enum->GetNameStringByIndex(i).EndsWith(TEXT("_MAX"))) continue;

        // Compare enum NAME (Terellian)
        const FString NameString =
            Enum->GetNameStringByIndex(i).ToLower();

        if (NameString == Normalized)
            return static_cast<EShipEmpire>(Enum->GetValueByIndex(i));

        // Compare DisplayName ("Terellian Alliance")
        const FString DisplayString =
            Enum->GetDisplayNameTextByIndex(i).ToString().ToLower();

        if (DisplayString == Normalized)
            return static_cast<EShipEmpire>(Enum->GetValueByIndex(i));
    }

    return EShipEmpire::NONE;
}

EShipEmpire UFormattingUtils::GetShipEmpireFromName(const char* InName)
{
    if (!InName || !InName[0])
        return EShipEmpire::NONE;

    return GetShipEmpireFromString(FString(ANSI_TO_TCHAR(InName)));
}

uint8 UFormattingUtils::ToByteClamp(double v)
{
    // Legacy files sometimes store 0..255, sometimes 0..1.
    // Heuristic: if <= 1.0, treat as normalized.
    if (v <= 1.0)
    {
        v = v * 255.0;
    }
    v = FMath::Clamp(v, 0.0, 255.0);
    return (uint8)FMath::RoundToInt(v);
}

FColor UFormattingUtils::Vec3ToColor255(const FVector& a)
{
    return FColor(ToByteClamp(a.X), ToByteClamp(a.Y), ToByteClamp(a.Z), 255);
}

FColor UFormattingUtils::ToFColor(const Color& c)
{
    // Assuming legacy Color uses 0..255 channels. Adjust if your Color is 0..1 floats.
    return FColor((uint8)c.Red(), (uint8)c.Green(), (uint8)c.Blue(), (uint8)c.Alpha());
}

FString UFormattingUtils::FormatTPlus(uint64 TPlusSeconds)
{
    const uint64 Days = TPlusSeconds / 86400ULL;
    const uint64 Rem = TPlusSeconds % 86400ULL;
    const uint64 Hours = Rem / 3600ULL;
    const uint64 Minutes = (Rem % 3600ULL) / 60ULL;
    const uint64 Seconds = Rem % 60ULL;

    return FString::Printf(TEXT("T+ %02llu/%02llu:%02llu:%02llu"),
        (unsigned long long)Days,
        (unsigned long long)Hours,
        (unsigned long long)Minutes,
        (unsigned long long)Seconds);
}

int32 UFormattingUtils::ParseDayTimeString(const FString& In)
{
    int32 Day = 0;
    int32 Hour = 0;
    int32 Minute = 0;
    int32 Second = 0;

    if (In.Split(TEXT("/"), nullptr, nullptr))
    {
        TArray<FString> Parts;
        In.ParseIntoArray(Parts, TEXT("/"), true);

        if (Parts.Num() == 2)
        {
            Day = FCString::Atoi(*Parts[0]);

            TArray<FString> TimeParts;
            Parts[1].ParseIntoArray(TimeParts, TEXT(":"), true);

            if (TimeParts.Num() >= 2)
            {
                Hour = FCString::Atoi(*TimeParts[0]);
                Minute = FCString::Atoi(*TimeParts[1]);

                if (TimeParts.Num() >= 3)
                {
                    Second = FCString::Atoi(*TimeParts[2]);
                }
            }
        }
    }

    return ((Day - 1) * 86400) + (Hour * 3600) + (Minute * 60) + Second;
}

int32 UFormattingUtils::ParseStarshatterTime(const FString& InTime)
{
    // Unscheduled campaigns and missions use a zero offset.
    if (InTime.IsEmpty())
        return 0;

    UE_LOG(LogTemp, Log, TEXT("[ParseStarshatterTime] Input = '%s'"), *InTime);

    FString DayPart;
    FString TimePart;

    if (!InTime.Split(TEXT("/"), &DayPart, &TimePart))
    {
        // Legacy training scripts also express elapsed hours, e.g. T7's 129:30:00.
        TArray<FString> ElapsedParts;
        InTime.ParseIntoArray(ElapsedParts, TEXT(":"), false);
        if (ElapsedParts.Num() != 3 || !ElapsedParts[0].IsNumeric() ||
            !ElapsedParts[1].IsNumeric() || !ElapsedParts[2].IsNumeric())
        {
            UE_LOG(LogTemp, Error, TEXT("[ParseStarshatterTime] Invalid time '%s'"), *InTime);
            return 0;
        }
        DayPart = TEXT("1");
        TimePart = InTime;

    }

    UE_LOG(LogTemp, Log, TEXT("[ParseStarshatterTime] DayPart = '%s', TimePart = '%s'"), *DayPart, *TimePart);

    TArray<FString> Parts;
    TimePart.ParseIntoArray(Parts, TEXT(":"), true);

    if (Parts.Num() != 3)
    {
        UE_LOG(LogTemp, Error, TEXT("[ParseStarshatterTime] FAILED split on ':' for '%s' (Num=%d)"), *InTime, Parts.Num());
        return 0;
    }

    UE_LOG(LogTemp, Log, TEXT("[ParseStarshatterTime] Parsed Parts = %s : %s : %s"),
        *Parts[0], *Parts[1], *Parts[2]);

    const int32 Days = FCString::Atoi(*DayPart);
    const int32 Hours = FCString::Atoi(*Parts[0]);
    const int32 Minutes = FCString::Atoi(*Parts[1]);
    const int32 Seconds = FCString::Atoi(*Parts[2]);

    UE_LOG(LogTemp, Log, TEXT("[ParseStarshatterTime] Numeric = Days=%d Hours=%d Minutes=%d Seconds=%d"),
        Days, Hours, Minutes, Seconds);

    const int32 ZeroBasedDays = FMath::Max(0, Days - 1);

    const int32 TotalSeconds =
        (((ZeroBasedDays * 24) + Hours) * 60 + Minutes) * 60 + Seconds;

    UE_LOG(LogTemp, Log, TEXT("[ParseStarshatterTime] ZeroBasedDays=%d TotalSeconds=%d"),
        ZeroBasedDays, TotalSeconds);

    return TotalSeconds;
}

void UFormattingUtils::FormatDayTime(char* Out, int32 TimeValue)
{
    const int32 Days = TimeValue / 86400;
    const int32 Hours = (TimeValue % 86400) / 3600;
    const int32 Minutes = (TimeValue % 3600) / 60;

    sprintf_s(Out, 32, "Day %d %02d:%02d", Days + 1, Hours, Minutes);
}

FString UFormattingUtils::EmpireToString(EEMPIRE_NAME Empire)
{
    switch (Empire)
    {
    case EEMPIRE_NAME::Terellian:
        return TEXT("TERELLIAN ALLIANCE");

    case EEMPIRE_NAME::Marakan:
        return TEXT("MARAKAN HEGEMONY");

    case EEMPIRE_NAME::Independent:
        return TEXT("INDEPENDENT SYSTEMS");

    case EEMPIRE_NAME::Dantari:
        return TEXT("DANTARI SEPARATISTS");

    case EEMPIRE_NAME::Zolon:
        return TEXT("ZOLON EMPIRE");

    case EEMPIRE_NAME::Pirate:
        return TEXT("BROTHERHOOD OF IRON");

    case EEMPIRE_NAME::Neutral:
        return TEXT("NEUTRAL");

    case EEMPIRE_NAME::Silessian:
        return TEXT("SILESSIAN CONFEDERACY");

    case EEMPIRE_NAME::Solus:
        return TEXT("INDEPENDENT SYSTEM OF SOLUS");

    case EEMPIRE_NAME::Haiche:
        return TEXT("HAICHE PROTECTORATE");

    default:
        return TEXT("UNKNOWN");
    }
}

FString UFormattingUtils::GetUnitDesignIndicator(CombatUnit* Unit)
{
    if (!Unit)
    {
        return TEXT("UN");
    }

    const auto Type = static_cast<CLASSIFICATION>(Unit->GetType());
    if (Type == CLASSIFICATION::CARRIER || Type == CLASSIFICATION::CRUISER ||
        Type == CLASSIFICATION::DESTROYER || Type == CLASSIFICATION::FRIGATE)
    {
        if (const auto* Hull = ShipDesignRegistry::Find(Unit->GetDesignName().data()))
        {
            if (!Hull->Abrv.IsEmpty())
            {
                const auto Code = StringCast<ANSICHAR>(*Hull->Abrv);
                return ANSI_TO_TCHAR(SSWNaval::TransferredCode(Unit, Code.Get()));
            }
        }
    }

    switch (Type)
    {
        // --- SMALL / FLIGHT ---
    case CLASSIFICATION::DRONE:      return TEXT("DR");
    case CLASSIFICATION::FIGHTER:    return TEXT("VF");
    case CLASSIFICATION::ATTACK:     return TEXT("VA");
    case CLASSIFICATION::LCA:        return TEXT("LC");

        // --- SUPPORT / LOGISTICS ---
    case CLASSIFICATION::COURIER:    return TEXT("CR");
    case CLASSIFICATION::CARGO:      return TEXT("CG");
    case CLASSIFICATION::FREIGHTER:  return TEXT("FT");

        // --- CAPITAL SHIPS ---
    case CLASSIFICATION::CORVETTE:   return TEXT("CVT");
    case CLASSIFICATION::FRIGATE:    return TEXT("FF");
    case CLASSIFICATION::DESTROYER:  return TEXT("DD");
    case CLASSIFICATION::CRUISER:    return TEXT("CA");
    case CLASSIFICATION::BATTLESHIP: return TEXT("BB");
    case CLASSIFICATION::CARRIER:    return TEXT("CV");
    case CLASSIFICATION::DREADNAUGHT:return TEXT("DN");

        // --- INSTALLATIONS ---
    case CLASSIFICATION::STATION:    return TEXT("ST");
    case CLASSIFICATION::STARBASE:   return TEXT("SB");
    case CLASSIFICATION::FARCASTER:  return TEXT("FC");

        // --- SPACE STRUCTURES ---
    case CLASSIFICATION::MINE:       return TEXT("MN");
    case CLASSIFICATION::COMSAT:     return TEXT("CS");
    case CLASSIFICATION::DEFSAT:     return TEXT("DS");
    case CLASSIFICATION::SWACS:      return TEXT("SW");

        // --- GROUND ---
    case CLASSIFICATION::BUILDING:   return TEXT("BLD");
    case CLASSIFICATION::FACTORY:    return TEXT("FAC");
    case CLASSIFICATION::SAM:        return TEXT("SAM");
    case CLASSIFICATION::EWR:        return TEXT("EWR");
    case CLASSIFICATION::C3I:        return TEXT("C3");

    default:
        return TEXT("UN");
    }
}

FString UFormattingUtils::GetMissionElementIndicator(MissionElement* Elem)
{
    if (!Elem)
    {
        return TEXT("UN");
    }

    if (CombatUnit* Unit = Elem->GetCombatUnit())
    {
        return GetUnitDesignIndicator(Unit);
    }

    // Fallbacks
    if (Elem->IsStatic())
    {
        return TEXT("ST");
    }

    const auto* Design = Elem->GetShipDesign();
    const FString DesignName = Design ? Design->ShipName.ToUpper() : FString();

    if (Elem->IsStarship())
    {
        if (Design && !Design->Abrv.IsEmpty() &&
            (Design->ShipClass == TEXT("Carrier") || Design->ShipClass == TEXT("Cruiser") ||
             Design->ShipClass == TEXT("Destroyer") || Design->ShipClass == TEXT("Frigate")))
            return Design->Abrv;
        if (DesignName.Contains(TEXT("CORVETTE")))    return TEXT("CVT");
        if (DesignName.Contains(TEXT("FRIGATE")))     return TEXT("FF");
        if (DesignName.Contains(TEXT("DESTROYER")))   return TEXT("DD");
        if (DesignName.Contains(TEXT("CRUISER")))     return TEXT("CA");
        if (DesignName.Contains(TEXT("BATTLESHIP")))  return TEXT("BB");
        if (DesignName.Contains(TEXT("CARRIER")))     return TEXT("CV");
        if (DesignName.Contains(TEXT("DREADNAUGHT"))) return TEXT("DN");

        return TEXT("SHP");
    }

    if (Elem->IsDropship())
    {
        if (DesignName.Contains(TEXT("DRONE")))       return TEXT("DR");
        if (DesignName.Contains(TEXT("INTERCEPT")))   return TEXT("VF");
        if (DesignName.Contains(TEXT("FIGHTER")))     return TEXT("VF");
        if (DesignName.Contains(TEXT("ATTACK")))      return TEXT("VA");
        if (DesignName.Contains(TEXT("LCA")))         return TEXT("LC");
        if (DesignName.Contains(TEXT("TRANSPORT")))   return TEXT("TR");

        return TEXT("VF");
    }

    return TEXT("UN");
}

float UFormattingUtils::RadiansToDegrees360(double Radians)
{
    float Degrees = FMath::RadiansToDegrees(static_cast<float>(Radians));
    while (Degrees < 0.0f)
    {
        Degrees += 360.0f;
    }
    while (Degrees >= 360.0f)
    {
        Degrees -= 360.0f;
    }
    return Degrees;
}

FString UFormattingUtils::GetMonth(int month)
{
    switch (month) {
    case 1:
        return "Jan";
        break;
    case 2:
        return "Feb";
        break;
    case 3:
        return "Mar";
        break;
    case 4:
        return "Apr";
        break;
    case 5:
        return "May";
        break;
    case 6:
        return "Jun";
        break;
    case 7:
        return "Jul";
        break;
    case 8:
        return "Aug";
        break;
    case 9:
        return "Sep";
        break;
    case 10:
        return "Oct";
        break;
    case 11:
        return "Nov";
        break;
    case 12:
        return "Dec";
        break;
    default:
        return "";
        break;
    }
}



FString UFormattingUtils::FormatDistance(double Metres)
{
    if (!FMath::IsFinite(Metres) || Metres < 0.0) return TEXT("--");
    static const TCHAR* Units[] = { TEXT("M"), TEXT("KM"), TEXT("MM"), TEXT("GM"), TEXT("TM") };
    double Value = Metres;
    int32 Unit = 0;
    while (Value >= 1000.0 && Unit < 4) { Value /= 1000.0; ++Unit; }
    if (Value >= 999.95 && Unit < 4) { Value /= 1000.0; ++Unit; }
    if (Value > 0.0 && (Value < 0.001 || Value >= 1000.0))
        return FString::Printf(TEXT("%.3e %s"), Value, Units[Unit]);
    const int32 Decimals = Value > 0.0 ? FMath::Max(1, 3 - FMath::FloorToInt(FMath::LogX(10.0, Value))) : 3;
    return FString::Printf(TEXT("%.*f %s"), Decimals, Value, Units[Unit]);
}
