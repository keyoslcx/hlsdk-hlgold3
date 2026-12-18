#pragma once
#ifndef HLGOLD_MODES_H
#define HLGOLD_MODES_H

enum GoldMode
{
    GOLD_MODE_DM = 0,
    GOLD_MODE_ZOMBIE = 1,
    GOLD_MODE_GUNGAME = 2,
    GOLD_MODE_CLASSES = 3,
    GOLD_MODE_CTF = 4
};

class CHalfLifeGold : public CHalfLifeMultiplay
{
public:
    CHalfLifeGold();

    virtual const char *GetGameDescription( void );
    virtual void Think( void );
    virtual void InitHUD( CBasePlayer *pl );
    virtual void UpdateGameMode( CBasePlayer *pPlayer );
    virtual void ClientDisconnected( edict_t *pClient );
    virtual void ClientUserInfoChanged( CBasePlayer *pPlayer, char *infobuffer );
    virtual BOOL ClientCommand( CBasePlayer *pPlayer, const char *pcmd );
    virtual BOOL IsTeamplay( void );
    virtual BOOL FAllowFlashlight( void );
    virtual int PlayerRelationship( CBaseEntity *pPlayer, CBaseEntity *pTarget );
    virtual const char *GetTeamID( CBaseEntity *pEntity );
    virtual int GetTeamIndex( const char *pTeamName );
    virtual const char *GetIndexedTeamName( int teamIndex );
    virtual edict_t *GetPlayerSpawnSpot( CBasePlayer *pPlayer );
    virtual void PlayerSpawn( CBasePlayer *pPlayer );
    virtual void PlayerThink( CBasePlayer *pPlayer );
    virtual BOOL FPlayerCanTakeDamage( CBasePlayer *pPlayer, CBaseEntity *pAttacker );
    virtual BOOL CanHavePlayerItem( CBasePlayer *pPlayer, CBasePlayerItem *pItem );
    virtual BOOL CanHaveItem( CBasePlayer *pPlayer, CItem *pItem );
    virtual int DeadPlayerWeapons( CBasePlayer *pPlayer );
    virtual int DeadPlayerAmmo( CBasePlayer *pPlayer );
    virtual void PlayerKilled( CBasePlayer *pVictim, entvars_t *pKiller, entvars_t *pInflictor );
};

int Gold_GetMode( void );
const char *Gold_GetModeName( int mode );
void Gold_PrintModeInfo( CBasePlayer *pPlayer );
void Gold_HandleClassCommand( CBasePlayer *pPlayer, const char *arg );
float Gold_ModifyDamage( CBasePlayer *pVictim, CBaseEntity *pAttacker, entvars_t *pevInflictor, float flDamage, int bitsDamageType );
void Gold_OnPlayerDamaged( CBasePlayer *pVictim, CBaseEntity *pAttacker, int dmg, int hitgroup );

#endif
