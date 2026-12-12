#include "MissionText.h"
#include "Campaign.h"
#include "CombatGroup.h"
#include "FormatUtil.h"
#include "PlayerCharacter.h"

FString MissionText::Expand(const FString& Text, const FTokens& Tokens)
{
    FString Result;
    Result.Reserve(Text.Len());
    for (int32 First = 0; First < Text.Len();)
    {
        if (Text[First] != '$')
        {
            Result.AppendChar(Text[First++]);
            continue;
        }

        int32 End = First + 1;
        while (End < Text.Len() && (FChar::IsAlnum(Text[End]) || Text[End] == '_')) ++End;
        const FStringView Token(*Text + First, End - First);
        if (Token == TEXT("$RANK")) Result += Tokens.Rank;
        else if (Token == TEXT("$NAME")) Result += Tokens.Name;
        else if (Token == TEXT("$GROUP")) Result += Tokens.Group;
        else if (Token == TEXT("$TIME")) Result += Tokens.Time;
        else Result.AppendChars(Token.GetData(), Token.Len());
        First = End;
    }
    return Result;
}

FString MissionText::Resolve(const FString& Text, Campaign* Context, TOptional<double> Time)
{
    if (!Text.Contains(TEXT("$"))) return Text;
    if (!Context) Context = Campaign::GetCampaign();
    const PlayerCharacter* Player = PlayerCharacter::GetCurrentPlayer();
    const CombatGroup* Group = Context ? Context->GetPlayerGroup() : nullptr;

    FTokens Tokens;
    Tokens.Rank = Player ? UTF8_TO_TCHAR(PlayerCharacter::RankName(Player->GetRank())) : TEXT("Duty");
    Tokens.Name = Player && !Player->GetName().IsEmpty() ? Player->GetName() : TEXT("Pilot");
    Tokens.Group = Group ? UTF8_TO_TCHAR(Group->GetDescription()) : TEXT("Flight Command");
    const double Seconds = Time.Get(Context ? Context->GetTime() : 0.0);
    char Timestamp[32] = {};
    FormatDayTime(Timestamp, Seconds, true);
    Tokens.Time = UTF8_TO_TCHAR(Timestamp);
    return Expand(Text, Tokens);
}
