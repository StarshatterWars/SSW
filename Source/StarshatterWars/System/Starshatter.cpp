#include "Starshatter.h"


DEFINE_LOG_CATEGORY_STATIC(LogStarshatter, Log, All);

Starshatter* Starshatter::instance = nullptr;

// +--------------------------------------------------------------------+

Starshatter::Starshatter()
{
    instance = this;

    UE_LOG(LogStarshatter, Log, TEXT("[Starshatter] Constructor"));
}

// +--------------------------------------------------------------------+

Starshatter::~Starshatter()
{
    UE_LOG(LogStarshatter, Log, TEXT("[Starshatter] Destructor"));

    instance = nullptr;
}

// +--------------------------------------------------------------------+

bool Starshatter::Init()
{
    UE_LOG(LogStarshatter, Log, TEXT("[Starshatter] Init"));

    return true;
}

void Starshatter::SetChatMode(int c)
{
    chat_mode = c;
}

// +--------------------------------------------------------------------+

void Starshatter::BeginCutscene()
{
    ++cutscene;

    UE_LOG(LogStarshatter, Log,
        TEXT("[Starshatter] BeginCutscene (%d)"),
        cutscene);
}

// +--------------------------------------------------------------------+

void Starshatter::EndCutscene()
{
    if (cutscene > 0)
    {
        --cutscene;
    }

    UE_LOG(LogStarshatter, Log,
        TEXT("[Starshatter] EndCutscene (%d)"),
        cutscene);
}
