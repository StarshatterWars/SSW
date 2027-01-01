#pragma once
#include "CoreMinimal.h"

namespace ContactRoleBadge
{
struct Mark { const TCHAR* Name; const TCHAR* Glyph; FColor Color; uint16 Bits; };
inline const Mark* Find(const FString& Key)
{
    static const Mark Codes[]={
        {TEXT("ZodiacPolice"),TEXT("P"),FColor(40,91,205),0b110101110100100},
        {TEXT("ZodiacCargo"),TEXT("C"),FColor(151,92,12),0b111100100100111},
        {TEXT("ZodiacAmbulance"),TEXT("+"),FColor(173,40,58),0b000010111010000},
        {TEXT("JackalAmbulance"),TEXT("+"),FColor(173,40,58),0b000010111010000},
        {TEXT("BerentsMedical"),TEXT("+"),FColor(173,40,58),0b000010111010000},
        {TEXT("BaikalMedical"),TEXT("+"),FColor(173,40,58),0b000010111010000},
        {TEXT("ZodiacSWACS"),TEXT("S"),FColor(8,108,116),0b111100111001111},
        {TEXT("JackalSWACS"),TEXT("S"),FColor(8,108,116),0b111100111001111},
        {TEXT("CrewShuttle"),TEXT("T"),FColor(46,112,58),0b111010010010010},
        {TEXT("Prospector"),TEXT("M"),FColor(139,85,30),0b101111111101101},
        {TEXT("Rockhopper"),TEXT("M"),FColor(139,85,30),0b101111111101101},
        {TEXT("SpectreEW"),TEXT("E"),FColor(110,64,153),0b111100110100111},
        {TEXT("VolnarisEW"),TEXT("E"),FColor(110,64,153),0b111100110100111}
    };
    int32 Dot;
    FStringView Name(Key);
    if(Key.FindLastChar(TEXT('.'),Dot)) Name.RightChopInline(Dot+1);
    if(Name.StartsWith(TEXT("List_"))) Name.RightChopInline(5);
    for(const Mark& M:Codes)
        if(Name.Equals(FStringView(M.Name), ESearchCase::IgnoreCase)) return &M;
    return nullptr;
}
template<class FRect>
inline void Draw(const FString& Key,int32 Right,int32 Bottom,int32 Pixel,FRect Rect)
{
    const Mark* M=Find(Key);
    if (!M) return;
    const int32 X=Right-7*Pixel, Y=Bottom-7*Pixel;
    Rect(X-1,Y-1,Right,Bottom,FColor::Black);
    Rect(X,Y,Right,Bottom,M->Color);
    for (int32 I=0; I<15; ++I)
    {
        if (!(M->Bits & (1 << (14-I)))) continue;
        const int32 L=X+(2+I%3)*Pixel, T=Y+(1+I/3)*Pixel;
        Rect(L,T,L+Pixel,T+Pixel,FColor::White);
    }
}
inline FLinearColor Shade(const FString& Key) {const auto* M=Find(Key);return M?FLinearColor::FromSRGBColor(M->Color):FLinearColor::Transparent;}
inline FText Label(const FString& Key) {const auto* M=Find(Key);return M?FText::FromString(M->Glyph):FText::GetEmpty();}
}
