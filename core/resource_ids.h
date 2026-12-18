// Resource IDs shared by assets.rc and the C++ that loads them. Plain #defines:
// the resource compiler reads this file too.
#pragma once
#define GK_RES_FA_SOLID        105
#define GK_RES_FIGTREE         110
#define GK_RES_GEIST_REGULAR   111   // the loader's typeface (assets/fonts/Geist-*.ttf)
#define GK_RES_GEIST_MEDIUM    112
#define GK_RES_GEIST_SEMIBOLD  113
#define GK_RES_ART_ATLAS       120   // assets/game_art.png: the cells are in game/kit.generated.h
// The example scripts (scripts/*.lua): written into the scripts folder when
// it is first made, and by "Restore examples".
#define GK_RES_SCRIPT_CRYPTO     130
#define GK_RES_SCRIPT_MET        131
#define GK_RES_SCRIPT_SOUL_LEAD  132
#define GK_RES_SCRIPT_SESSION    133
#define GK_RES_SCRIPT_CLOCK      134
#define GK_RES_SCRIPT_RADAR      135
#define GK_RES_SCRIPT_DYNAMO     136
#define GK_RES_SCRIPT_CHAT       137
#define GK_RES_SCRIPT_BIRDS      139
#define GK_RES_SCRIPT_DAGGER     138
