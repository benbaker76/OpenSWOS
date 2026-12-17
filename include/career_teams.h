/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
/* career_teams.h — Team cache lookup, save/restore selected teams */
#pragma once
#include "game_types.h"

/* --- Team league lookup (Chunk 151) --- */
int16_t GetTeamLeague(uint16_t teamNumber);

/* --- Team lookup --- */
TeamFileEx *GetTeamPointer(uint16_t teamId);
TeamFileEx *VerifyTeamLoaded(uint16_t teamNum);
void CopySelectedTeamNumbers(uint16_t count, uint8_t *dest);

/* --- Save/Restore --- */
void SaveSelectedTeams(void);
void RestoreSelectedTeams(void);
/* The records SaveSelectedTeams parked (count, records), and their count set (a loaded career's
 * "selected_teams_parked", save_format_json.c). */
TeamFileEx *Career_ParkedTeams(uint16_t *count);
void Career_RepairTmdTeamPool(void);       /* a loaded career: the European clubs' bought players gone */
void Career_SetParkedTeamCount(uint16_t count);

/* --- Key cache (Chunk 76) --- */
uint8_t *TeamSelectionKeyCache_InsertSpaceSorted(uint16_t key, uint16_t insertionBytes);

/* --- TMD team pool management (Chunk 77) --- */
int16_t SearchTeamInTmdFile(uint16_t teamNo);
void Career_RemoveTeamFromTmdTeamPool(uint16_t teamNo);
void Career_AppendTeamToTmdTeamPool(TeamFileEx *team);
void Career_RetireSlotCalendarEntries(uint8_t slot);   /* (before a slot takes another contest mid-season) */
int32_t Career_SlotInCalendar(uint8_t slot);           /* (a load: the slot's contest still drawn in the season's list) */

/* --- Career competition team selection (Chunk 90) --- */
void Career_SortTeamFilePtrsByAvgPlayerPrice(uint16_t extNumber);
void LoadSomeEuroCup(uint8_t *whichCup);
/* A world's first-season foreign clubs into the TMD pool in place of 96/97's three .TMD files:
 * its league phases' 108 clubs, its team files' records (as the Mod's data\world05.tmd). 0 for
 * 96/97 or a world without league phases (then LoadSomeEuroCup, as before). */
int32_t Career_LoadWorldEuropeTmd(void);
void AppendTeamsToSelectionFromTmdOrTeamFile(uint16_t *out, uint16_t *teamIds, uint16_t count);
void Career_TryAddRandomTeamByRegionToLists(void);
void FatalError(void);
void Career_InitCompetitionTeamSelectionFromTableEntrySpec(uint8_t *spec, uint16_t idx);
void Career_InitCompetitionTeamSelectionFromTableHeaderSpec(uint8_t *spec);
void Career_InitCompetitionTeamSelectionFromAltTableHeaderSpec(uint8_t *spec);
void Career_InitCompetitionTeamSelection_Dispatch(uint8_t *spec, uint16_t idx);

/* --- Competition state buffer copy (Chunk 92) --- */
void Career_LoadCompetitionSlotStateFromBuffer(uint8_t *src);
void Career_StoreCompetitionSlotStateToBuffer(uint8_t *dst);
void Career_CopyCompetitionFileBufferToOrFromActive(void);
void Career_CopyCompetitionContextToOrFromActive(void);
void Career_CopyTertiaryCompetitionContextToOrFromActive(void);
void Career_CopyEuroCupsCompetitionContextToOrFromActive(void);

/* --- Team selection key cache navigation (Chunk 92) --- */
uint8_t *TeamSelectionKeyCache_GetListPtr(uint16_t listIndex);
uint8_t *TeamSelectionKeyCache_GetListElementPtr(uint16_t listIndex, uint16_t elementIndex);
uint8_t *TeamSelectionKeyCache_GetCurrentListPtr(void);
uint8_t *TeamSelectionKeyCache_GetCurrentSelectedElementPtr(void);

/* --- Career state management (Chunk 92) --- */
void Career_UpdateCareerFinishedFlag(void);
void Career_AdvanceToNextTeamSelectionKeyCacheEntry(void);

/* --- Career match flow (Chunk 93) --- */
void CareerPlayMatch(void);
void Career_PlayMatchMenuLoop(void);
void Career_NextMatch(void);
void Career_OpenCompetitionSlotMenuAndApplyChanges(uint16_t d2);
void Career_ProcessCurrentCompetitionSlotForMatch(void);
void Career_ProcessCurrentCompetitionSlotAfterMatch(void);

/* --- Career auto-simulate & competition slot advancement (Chunk 94) --- */
void Career_AutoSimulateLeagueFixturesUntilHumanTeam(void);
void Career_AutoSimulateCupMatchesUntilHumanTeam(void);
void Career_AutoSimulatePendingMatchUntilHumanTeam(void);
void Career_AutoPlayOrSimulateLeagueFixtureLoop(void);
void Career_AutoPlayCupMatchAndAdvanceLoop(void);
void Career_UpdateHybridCompetitionProgressAndMaybeAdvanceSlot(void);
void DIY_AdvanceToNextCompetitionSlot(void);

/* --- NationalTeamAddPlayer callbacks (Chunk 108) --- */
void NationalTeamAddPlayerHomeOnSelect(void);
void NationalTeamAddPlayerAbroadOnSelect(void);
void NationalTeamAddPlayerExit(void);

/* --- National team menu update helpers (Chunk 148) --- */
void Career_UpdateNationalTeamMenuEntries(void);
void Career_UpdateRemovePlayersMenuEntry(void);

/* --- Career_CopyUnavailablePlayerToCareerTeamSlot (Chunk 170) --- */
void Career_CopyUnavailablePlayerToCareerTeamSlot(uint8_t *srcPlayer, uint8_t *dstTeam,
    uint8_t *srcName, uint16_t srcTeamNumber, uint16_t srcPlayerIndex, uint16_t dstSlotIndex);

/* --- GetPlayerPositionFromCurrent / Career_RemoveInternationalPlayersByMask (Chunk 171) --- */
uint16_t GetPlayerPositionFromCurrent(uint16_t playerIndex);
void Career_RemoveInternationalPlayersByMask(uint32_t removeMask);

/* --- Career_InitInternationalSquadAndLookupTablesForNewSeason (Chunk 172) --- */
void Career_InitInternationalSquadAndLookupTablesForNewSeason(TeamFileEx *teamPtr);

/* --- TeamSelectionKeyCache builders (Chunk 196) --- */
void TeamSelectionKeyCache_BuildFromCompetitionBlock(uint8_t *blk);
/* A retired calendar row's contest names (career_teams.c, Career_RetireSlotCalendarEntries): the
 * season's list names a row by its own contest, not the one its slot holds now. Saved. */
#define RETIRED_ROWS_MAX 96
#define RETIRED_ROW_NAME 32
void RetiredRows_Reset(void);
void RetiredRows_Add(uint8_t slot, uint8_t season, uint8_t key, const char *longName, const char *shortName);
const char *RetiredRows_Name(uint8_t slot, uint8_t key, int32_t shortName);      /* key: the row's sortKey */
int32_t RetiredRows_Count(void);
int32_t RetiredRows_At(int32_t i, uint8_t *slot, uint8_t *season, uint8_t *key,
                       const char **longName, const char **shortName);


