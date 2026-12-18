#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "weapons.h"
#include "items.h"
#include "monsters.h"
#include "gamerules.h"
#include "game.h"
#include "hlgold_modes.h"

extern int gmsgGoldHit;
extern int gmsgScoreInfo;
extern BOOL g_fGameOver;

enum ZombiePhase
{
    ZB_WAITING = 0,
    ZB_COUNTDOWN = 1,
    ZB_ACTIVE = 2,
    ZB_ROUNDEND = 3
};

struct GoldPlayerState
{
    float flProtectEnd;
    float flNextHitMsg;
    int   iKillStreak;
    bool  bProtected;
    bool  bIsZombie;
    int   iGunLevel;
    char  szHumanModel[64];
};

static GoldPlayerState g_GoldPlayers[33];
static int   g_iZombiePhase = ZB_WAITING;
static float g_flZombieTimer = 0.0f;
static int   g_iLastCountdownSec = -1;
static int   g_iLastModeSeen = -1;
static bool  g_bAllowGunGive = false;

static const int GUNGAME_MAX_LEVEL = 10;

static void Gold_GetGunLevelInfo( int level, const char **outWeapon, const char **outAmmo, int *outAmmoCount, const char **outName, int *outId )
{
    switch( level )
    {
    case 1:  *outWeapon = "weapon_9mmhandgun"; *outAmmo = "9mm";      *outAmmoCount = 68;  *outName = "Beretta M9";       *outId = WEAPON_GLOCK; break;
    case 2:  *outWeapon = "weapon_shotgun";    *outAmmo = "buckshot"; *outAmmoCount = 32;  *outName = "Escopeta";         *outId = WEAPON_SHOTGUN; break;
    case 3:  *outWeapon = "weapon_9mmAR";      *outAmmo = "9mm";      *outAmmoCount = 120; *outName = "AK-103";           *outId = WEAPON_MP5; break;
    case 4:  *outWeapon = "weapon_357";        *outAmmo = "357";      *outAmmoCount = 24;  *outName = "Desert Eagle";     *outId = WEAPON_PYTHON; break;
    case 5:  *outWeapon = "weapon_crossbow";   *outAmmo = "bolts";    *outAmmoCount = 20;  *outName = "Ballesta";         *outId = WEAPON_CROSSBOW; break;
    case 6:  *outWeapon = "weapon_hornetgun";  *outAmmo = NULL;       *outAmmoCount = 0;   *outName = "Arma Alien";       *outId = WEAPON_HORNETGUN; break;
    case 7:  *outWeapon = "weapon_rpg";        *outAmmo = "rockets";  *outAmmoCount = 5;   *outName = "Lanzacohetes RPG"; *outId = WEAPON_RPG; break;
    case 8:  *outWeapon = "weapon_gauss";      *outAmmo = "uranium";  *outAmmoCount = 60;  *outName = "Canon Gauss";      *outId = WEAPON_GAUSS; break;
    case 9:  *outWeapon = "weapon_egon";       *outAmmo = "uranium";  *outAmmoCount = 60;  *outName = "Canon Gluon";      *outId = WEAPON_EGON; break;
    case 10:
    default: *outWeapon = "weapon_crowbar";    *outAmmo = NULL;       *outAmmoCount = 0;   *outName = "Palanca Dorada";   *outId = WEAPON_CROWBAR; break;
    }
}

int Gold_GetMode( void )
{
    int m = (int)mp_gamemode.value;
    if( m < GOLD_MODE_DM || m > GOLD_MODE_CTF )
        return GOLD_MODE_DM;
    return m;
}

const char *Gold_GetModeName( int mode )
{
    switch( mode )
    {
    case GOLD_MODE_ZOMBIE:  return "Infeccion Zombie";
    case GOLD_MODE_GUNGAME: return "GunGame (Carrera de Armas)";
    case GOLD_MODE_CLASSES: return "Clases y Poderes";
    case GOLD_MODE_CTF:     return "Captura la Bandera";
    case GOLD_MODE_DM:
    default:                return "DM Clasico Gold";
    }
}

static void Gold_ResetPlayerState( int idx )
{
    if( idx < 1 || idx > 32 )
        return;
    g_GoldPlayers[idx].flProtectEnd = 0.0f;
    g_GoldPlayers[idx].flNextHitMsg = 0.0f;
    g_GoldPlayers[idx].iKillStreak = 0;
    g_GoldPlayers[idx].bProtected = false;
    g_GoldPlayers[idx].bIsZombie = false;
    g_GoldPlayers[idx].iGunLevel = 1;
    g_GoldPlayers[idx].szHumanModel[0] = '\0';
}

static void Gold_SetModel( CBasePlayer *pPlayer, const char *pszModel )
{
    if( !pPlayer || !pszModel || !pszModel[0] )
        return;
    char *infobuf = g_engfuncs.pfnGetInfoKeyBuffer( pPlayer->edict() );
    g_engfuncs.pfnSetClientKeyValue( ENTINDEX( pPlayer->edict() ), infobuf, "model", (char *)pszModel );
}

static void Gold_SaveHumanModel( CBasePlayer *pPlayer )
{
    if( !pPlayer )
        return;
    int idx = pPlayer->entindex();
    if( idx < 1 || idx > 32 )
        return;
    char *infobuf = g_engfuncs.pfnGetInfoKeyBuffer( pPlayer->edict() );
    const char *cur = g_engfuncs.pfnInfoKeyValue( infobuf, "model" );
    if( cur && cur[0] && !FStrEq( cur, "zombie" ) )
        strlcpy( g_GoldPlayers[idx].szHumanModel, cur, sizeof( g_GoldPlayers[idx].szHumanModel ) );
}

static void Gold_ClearGlow( CBasePlayer *pPlayer )
{
    if( !pPlayer )
        return;
    int idx = pPlayer->entindex();
    if( idx >= 1 && idx <= 32 )
        g_GoldPlayers[idx].bProtected = false;

    pPlayer->pev->renderfx = kRenderFxNone;
    pPlayer->pev->renderamt = 0;
    pPlayer->pev->rendercolor = g_vecZero;
}

static void Gold_GiveGunGameLoadout( CBasePlayer *pPlayer, int level )
{
    if( !pPlayer )
        return;
    const char *wpn = NULL, *ammo = NULL, *name = NULL;
    int ammoCnt = 0, wpnId = 0;
    Gold_GetGunLevelInfo( level, &wpn, &ammo, &ammoCnt, &name, &wpnId );

    int oldAuto = pPlayer->m_iAutoWepSwitch;
    pPlayer->m_iAutoWepSwitch = 1;
    pPlayer->RemoveAllItems( FALSE );
    pPlayer->pev->weapons |= ( 1 << WEAPON_SUIT );

    g_bAllowGunGive = true;
    pPlayer->GiveNamedItem( wpn );
    if( level < GUNGAME_MAX_LEVEL )
        pPlayer->GiveNamedItem( "weapon_crowbar" );
    g_bAllowGunGive = false;

    if( ammo && ammoCnt > 0 )
        pPlayer->GiveAmmo( ammoCnt, (char *)ammo, 250 );

    pPlayer->SelectItem( wpn );
    pPlayer->m_iAutoWepSwitch = oldAuto;

    if( level == GUNGAME_MAX_LEVEL )
    {
        pPlayer->pev->maxspeed = 325.0f;
        pPlayer->pev->renderfx = kRenderFxGlowShell;
        pPlayer->pev->renderamt = 16;
        pPlayer->pev->rendercolor = Vector( 255, 200, 40 );
    }
    else
    {
        pPlayer->pev->maxspeed = 270.0f;
    }

    ClientPrint( pPlayer->pev, HUD_PRINTCENTER, UTIL_VarArgs( "GUNGAME - NIVEL %d / %d: %s", level, GUNGAME_MAX_LEVEL, name ) );
}

static void Gold_MakeZombie( CBasePlayer *pPlayer, bool bAlpha )
{
    if( !pPlayer )
        return;
    int idx = pPlayer->entindex();
    if( idx < 1 || idx > 32 )
        return;

    Gold_SaveHumanModel( pPlayer );
    g_GoldPlayers[idx].bIsZombie = true;
    g_GoldPlayers[idx].bProtected = false;

    Gold_SetModel( pPlayer, "zombie" );
    pPlayer->RemoveAllItems( FALSE );
    pPlayer->pev->weapons |= ( 1 << WEAPON_SUIT );
    pPlayer->GiveNamedItem( "weapon_crowbar" );
    pPlayer->SelectItem( "weapon_crowbar" );

    float hp = bAlpha ? 450.0f : 350.0f;
    pPlayer->pev->max_health = hp;
    pPlayer->pev->health = hp;
    pPlayer->pev->armorvalue = 0;
    pPlayer->pev->gravity = 0.78f;
    pPlayer->pev->maxspeed = 340.0f;
    pPlayer->pev->renderfx = kRenderFxGlowShell;
    pPlayer->pev->renderamt = 14;
    pPlayer->pev->rendercolor = bAlpha ? Vector( 220, 40, 40 ) : Vector( 80, 220, 80 );

    ClientPrint( pPlayer->pev, HUD_PRINTCENTER, bAlpha ? "ERES EL ZOMBIE ALFA! INFECTA A LOS HUMANOS!" : "HAS SIDO INFECTADO! ATRAPA A LOS HUMANOS!" );
}

static void Gold_GiveHumanZombieLoadout( CBasePlayer *pPlayer )
{
    if( !pPlayer )
        return;
    int oldAuto = pPlayer->m_iAutoWepSwitch;
    pPlayer->m_iAutoWepSwitch = 0;
    pPlayer->RemoveAllItems( FALSE );
    pPlayer->pev->weapons |= ( 1 << WEAPON_SUIT );
    pPlayer->GiveNamedItem( "weapon_crowbar" );
    pPlayer->GiveNamedItem( "weapon_9mmhandgun" );
    pPlayer->GiveNamedItem( "weapon_shotgun" );
    pPlayer->GiveNamedItem( "weapon_9mmAR" );
    pPlayer->GiveAmmo( 120, "9mm", _9MM_MAX_CARRY );
    pPlayer->GiveAmmo( 32, "buckshot", BUCKSHOT_MAX_CARRY );
    pPlayer->SelectItem( "weapon_9mmAR" );
    pPlayer->m_iAutoWepSwitch = oldAuto;

    pPlayer->pev->armorvalue = 50;
    pPlayer->pev->gravity = 1.0f;
    pPlayer->pev->maxspeed = 270.0f;
}

static void Gold_StartNewZombieRound( void )
{
    for( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
        if( plr && plr->IsPlayer() )
        {
            g_GoldPlayers[i].bIsZombie = false;
            if( g_GoldPlayers[i].szHumanModel[0] )
                Gold_SetModel( plr, g_GoldPlayers[i].szHumanModel );
            plr->Spawn();
        }
    }

    int cd = (int)mp_zombietime.value;
    if( cd < 5 ) cd = 5;
    g_iZombiePhase = ZB_COUNTDOWN;
    g_flZombieTimer = gpGlobals->time + (float)cd;
    g_iLastCountdownSec = -1;
}

void Gold_PrintModeInfo( CBasePlayer *pPlayer )
{
    if( !pPlayer )
        return;
    int mode = Gold_GetMode();
    int idx = pPlayer->entindex();
    int streak = ( idx >= 1 && idx <= 32 ) ? g_GoldPlayers[idx].iKillStreak : 0;

    if( mode == GOLD_MODE_GUNGAME && idx >= 1 && idx <= 32 )
    {
        const char *w, *a, *n; int ac, id;
        Gold_GetGunLevelInfo( g_GoldPlayers[idx].iGunLevel, &w, &a, &ac, &n, &id );
        ClientPrint( pPlayer->pev, HUD_PRINTTALK,
            UTIL_VarArgs( "[HL Gold 3.0] Modo: %s | Nivel %d/%d (%s)\n", Gold_GetModeName( mode ), g_GoldPlayers[idx].iGunLevel, GUNGAME_MAX_LEVEL, n ) );
    }
    else
    {
        ClientPrint( pPlayer->pev, HUD_PRINTTALK,
            UTIL_VarArgs( "[HL Gold 3.0] Modo actual: %s | Tu racha: %d bajas\n", Gold_GetModeName( mode ), streak ) );
    }
}

float Gold_ModifyDamage( CBasePlayer *pVictim, CBaseEntity *pAttacker, entvars_t *pevInflictor, float flDamage, int bitsDamageType )
{
    if( !pVictim || !pAttacker || !pAttacker->IsPlayer() )
        return flDamage;

    CBasePlayer *pAtk = (CBasePlayer *)pAttacker;
    int atkIdx = pAtk->entindex();
    if( atkIdx < 1 || atkIdx > 32 )
        return flDamage;

    int mode = Gold_GetMode();
    bool isMelee = ( pevInflictor == pAtk->pev ) && pAtk->m_pActiveItem && ( pAtk->m_pActiveItem->m_iId == WEAPON_CROWBAR );

    if( mode == GOLD_MODE_ZOMBIE && g_GoldPlayers[atkIdx].bIsZombie && isMelee )
        return 65.0f;

    if( mode == GOLD_MODE_GUNGAME && g_GoldPlayers[atkIdx].iGunLevel == GUNGAME_MAX_LEVEL && isMelee )
        return 85.0f;

    return flDamage;
}

void Gold_OnPlayerDamaged( CBasePlayer *pVictim, CBaseEntity *pAttacker, int dmg, int hitgroup )
{
    if( !pVictim || !pAttacker || pAttacker == pVictim || !pAttacker->IsPlayer() )
        return;
    if( dmg <= 0 || mp_hitmarker.value <= 0.0f )
        return;

    int atkIdx = pAttacker->entindex();
    if( atkIdx < 1 || atkIdx > 32 )
        return;

    if( gpGlobals->time < g_GoldPlayers[atkIdx].flNextHitMsg )
        return;

    g_GoldPlayers[atkIdx].flNextHitMsg = gpGlobals->time + 0.05f;

    int hitType = 1;
    if( !pVictim->IsAlive() || pVictim->pev->health <= 0 )
        hitType = 2;
    else if( hitgroup == HITGROUP_HEAD )
        hitType = 3;

    if( gmsgGoldHit )
    {
        MESSAGE_BEGIN( MSG_ONE, gmsgGoldHit, NULL, pAttacker->edict() );
            WRITE_BYTE( hitType );
        MESSAGE_END();
    }
}

CHalfLifeGold::CHalfLifeGold() : CHalfLifeMultiplay()
{
    for( int i = 0; i < 33; i++ )
        Gold_ResetPlayerState( i );

    g_iZombiePhase = ZB_WAITING;
    g_flZombieTimer = 0.0f;
    g_iLastCountdownSec = -1;
    g_iLastModeSeen = Gold_GetMode();
}

const char *CHalfLifeGold::GetGameDescription( void )
{
    switch( Gold_GetMode() )
    {
    case GOLD_MODE_ZOMBIE:  return "HL Gold 3.0 [Zombie]";
    case GOLD_MODE_GUNGAME: return "HL Gold 3.0 [GunGame]";
    case GOLD_MODE_CLASSES: return "HL Gold 3.0 [Clases]";
    case GOLD_MODE_CTF:     return "HL Gold 3.0 [CTF]";
    case GOLD_MODE_DM:
    default:                return "HL Gold 3.0 [DM]";
    }
}

BOOL CHalfLifeGold::IsTeamplay( void )
{
    int mode = Gold_GetMode();
    if( mode == GOLD_MODE_ZOMBIE || mode == GOLD_MODE_CTF )
        return TRUE;
    return FALSE;
}

BOOL CHalfLifeGold::FAllowFlashlight( void )
{
    if( Gold_GetMode() == GOLD_MODE_ZOMBIE )
        return TRUE;
    return CHalfLifeMultiplay::FAllowFlashlight();
}

const char *CHalfLifeGold::GetTeamID( CBaseEntity *pEntity )
{
    if( !pEntity || !pEntity->IsPlayer() )
        return "";
    if( Gold_GetMode() == GOLD_MODE_ZOMBIE )
    {
        int idx = pEntity->entindex();
        if( idx >= 1 && idx <= 32 )
            return g_GoldPlayers[idx].bIsZombie ? "ZOMBIES" : "HUMANOS";
    }
    return "";
}

int CHalfLifeGold::PlayerRelationship( CBaseEntity *pPlayer, CBaseEntity *pTarget )
{
    if( !pPlayer || !pTarget || !pPlayer->IsPlayer() || !pTarget->IsPlayer() )
        return GR_NOTTEAMMATE;

    if( Gold_GetMode() == GOLD_MODE_ZOMBIE )
    {
        int i1 = pPlayer->entindex();
        int i2 = pTarget->entindex();
        if( i1 >= 1 && i1 <= 32 && i2 >= 1 && i2 <= 32 )
            return ( g_GoldPlayers[i1].bIsZombie == g_GoldPlayers[i2].bIsZombie ) ? GR_TEAMMATE : GR_ENEMY;
    }
    return GR_NOTTEAMMATE;
}

void CHalfLifeGold::Think( void )
{
    if( CVAR_GET_FLOAT( "sv_maxspeed" ) < 420.0f )
        CVAR_SET_FLOAT( "sv_maxspeed", 420.0f );

    int mode = Gold_GetMode();
    if( mode != g_iLastModeSeen )
    {
        g_iLastModeSeen = mode;
        g_iZombiePhase = ZB_WAITING;
        g_flZombieTimer = 0.0f;
        UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[HL Gold 3.0] Modo cambiado a: %s!\n", Gold_GetModeName( mode ) ) );
        for( int i = 1; i <= gpGlobals->maxClients; i++ )
        {
            CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
            if( plr && plr->IsPlayer() )
            {
                g_GoldPlayers[i].bIsZombie = false;
                g_GoldPlayers[i].iGunLevel = 1;
                if( g_GoldPlayers[i].szHumanModel[0] )
                    Gold_SetModel( plr, g_GoldPlayers[i].szHumanModel );
                plr->Spawn();
            }
        }
    }

    if( mode == GOLD_MODE_ZOMBIE && !g_fGameOver )
    {
        int totalPlayers = 0;
        int aliveHumans = 0;
        int aliveZombies = 0;
        CBasePlayer *candidates[33];
        int candCount = 0;

        for( int i = 1; i <= gpGlobals->maxClients; i++ )
        {
            CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
            if( plr && plr->IsPlayer() )
            {
                totalPlayers++;
                if( plr->IsAlive() )
                {
                    if( g_GoldPlayers[i].bIsZombie )
                        aliveZombies++;
                    else
                    {
                        aliveHumans++;
                        candidates[candCount++] = plr;
                    }
                }
            }
        }

        if( g_iZombiePhase == ZB_WAITING )
        {
            if( totalPlayers >= 2 && candCount >= 2 )
            {
                int cd = (int)mp_zombietime.value;
                if( cd < 5 ) cd = 5;
                g_iZombiePhase = ZB_COUNTDOWN;
                g_flZombieTimer = gpGlobals->time + (float)cd;
                g_iLastCountdownSec = -1;
            }
        }
        else if( g_iZombiePhase == ZB_COUNTDOWN )
        {
            if( totalPlayers < 2 )
            {
                g_iZombiePhase = ZB_WAITING;
            }
            else
            {
                int rem = (int)( g_flZombieTimer - gpGlobals->time + 0.99f );
                if( rem > 0 && rem != g_iLastCountdownSec )
                {
                    g_iLastCountdownSec = rem;
                    if( rem <= 10 || rem == 12 || rem == 15 )
                        UTIL_ClientPrintAll( HUD_PRINTCENTER, UTIL_VarArgs( "INFECCION ZOMBIE EN %d s! BUSQUEN REFUGIO!", rem ) );
                }
                if( gpGlobals->time >= g_flZombieTimer )
                {
                    if( candCount >= 2 )
                    {
                        int numZ = 1;
                        if( candCount >= 16 ) numZ = 3;
                        else if( candCount >= 8 ) numZ = 2;

                        for( int z = 0; z < numZ && candCount > 1; z++ )
                        {
                            int pick = RANDOM_LONG( 0, candCount - 1 );
                            CBasePlayer *chosen = candidates[pick];
                            Gold_MakeZombie( chosen, true );
                            UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[ZOMBIE] %s es el Zombie Alfa!\n", STRING( chosen->pev->netname ) ) );
                            candidates[pick] = candidates[candCount - 1];
                            candCount--;
                        }

                        for( int i = 1; i <= gpGlobals->maxClients; i++ )
                        {
                            CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
                            if( plr && plr->IsPlayer() )
                                CLIENT_COMMAND( plr->edict(), "play fvox/biohazard_detected.wav\n" );
                        }

                        float rt = mp_roundtime.value;
                        if( rt < 30.0f ) rt = 180.0f;
                        g_iZombiePhase = ZB_ACTIVE;
                        g_flZombieTimer = gpGlobals->time + rt;
                    }
                    else
                    {
                        g_iZombiePhase = ZB_WAITING;
                    }
                }
            }
        }
        else if( g_iZombiePhase == ZB_ACTIVE )
        {
            if( totalPlayers < 2 )
            {
                g_iZombiePhase = ZB_WAITING;
            }
            else if( aliveHumans == 0 )
            {
                UTIL_ClientPrintAll( HUD_PRINTCENTER, "LOS ZOMBIES HAN GANADO LA RONDA!" );
                UTIL_ClientPrintAll( HUD_PRINTTALK, "[ZOMBIE] Todos los humanos cayeron. Nueva ronda en 5 segundos!\n" );
                g_iZombiePhase = ZB_ROUNDEND;
                g_flZombieTimer = gpGlobals->time + 5.0f;
            }
            else if( aliveZombies == 0 )
            {
                UTIL_ClientPrintAll( HUD_PRINTCENTER, "EL ZOMBIE SE DESCONECTO - REINICIANDO RONDA!" );
                g_iZombiePhase = ZB_ROUNDEND;
                g_flZombieTimer = gpGlobals->time + 4.0f;
            }
            else if( gpGlobals->time >= g_flZombieTimer )
            {
                UTIL_ClientPrintAll( HUD_PRINTCENTER, "SOBREVIVIERON LOS HUMANOS! GANAN LA RONDA!" );
                UTIL_ClientPrintAll( HUD_PRINTTALK, "[ZOMBIE] Los humanos resistieron! Nueva ronda en 5 segundos!\n" );
                g_iZombiePhase = ZB_ROUNDEND;
                g_flZombieTimer = gpGlobals->time + 5.0f;
            }
        }
        else if( g_iZombiePhase == ZB_ROUNDEND )
        {
            if( gpGlobals->time >= g_flZombieTimer )
                Gold_StartNewZombieRound();
        }
    }

    CHalfLifeMultiplay::Think();
}

void CHalfLifeGold::InitHUD( CBasePlayer *pl )
{
    CHalfLifeMultiplay::InitHUD( pl );

    if( pl )
    {
        int idx = pl->entindex();
        Gold_ResetPlayerState( idx );
        Gold_SaveHumanModel( pl );
        ClientPrint( pl->pev, HUD_PRINTTALK,
            UTIL_VarArgs( "[HL Gold 3.0] Bienvenido! Modo: %s (escribe /modo en el chat)\n", Gold_GetModeName( Gold_GetMode() ) ) );
    }
}

void CHalfLifeGold::ClientDisconnected( edict_t *pClient )
{
    if( pClient )
        Gold_ResetPlayerState( ENTINDEX( pClient ) );

    CHalfLifeMultiplay::ClientDisconnected( pClient );
}

void CHalfLifeGold::ClientUserInfoChanged( CBasePlayer *pPlayer, char *infobuffer )
{
    CHalfLifeMultiplay::ClientUserInfoChanged( pPlayer, infobuffer );

    if( pPlayer && Gold_GetMode() == GOLD_MODE_ZOMBIE )
    {
        int idx = pPlayer->entindex();
        if( idx >= 1 && idx <= 32 && g_GoldPlayers[idx].bIsZombie )
            Gold_SetModel( pPlayer, "zombie" );
        else
            Gold_SaveHumanModel( pPlayer );
    }
}

BOOL CHalfLifeGold::ClientCommand( CBasePlayer *pPlayer, const char *pcmd )
{
    if( FStrEq( pcmd, "modo" ) || FStrEq( pcmd, "gamemode_info" ) )
    {
        Gold_PrintModeInfo( pPlayer );
        return TRUE;
    }
    return CHalfLifeMultiplay::ClientCommand( pPlayer, pcmd );
}

void CHalfLifeGold::PlayerSpawn( CBasePlayer *pPlayer )
{
    int mode = Gold_GetMode();
    int idx = pPlayer ? pPlayer->entindex() : 0;

    if( mode == GOLD_MODE_GUNGAME && pPlayer && idx >= 1 && idx <= 32 )
    {
        if( g_GoldPlayers[idx].iGunLevel < 1 || g_GoldPlayers[idx].iGunLevel > GUNGAME_MAX_LEVEL )
            g_GoldPlayers[idx].iGunLevel = 1;
        Gold_GiveGunGameLoadout( pPlayer, g_GoldPlayers[idx].iGunLevel );
    }
    else if( mode == GOLD_MODE_ZOMBIE && pPlayer && idx >= 1 && idx <= 32 )
    {
        if( g_iZombiePhase == ZB_ACTIVE && !g_GoldPlayers[idx].bIsZombie )
        {
            int humans = 0, zombies = 0;
            for( int i = 1; i <= gpGlobals->maxClients; i++ )
            {
                CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
                if( plr && plr->IsPlayer() && plr->IsAlive() )
                {
                    if( g_GoldPlayers[i].bIsZombie ) zombies++;
                    else humans++;
                }
            }
            if( zombies > 0 && humans > 0 && zombies * 2 < humans )
                Gold_GiveHumanZombieLoadout( pPlayer );
            else if( zombies > 0 )
                Gold_MakeZombie( pPlayer, false );
            else
                Gold_GiveHumanZombieLoadout( pPlayer );
        }
        else if( g_GoldPlayers[idx].bIsZombie )
        {
            Gold_MakeZombie( pPlayer, false );
        }
        else
        {
            Gold_GiveHumanZombieLoadout( pPlayer );
        }
    }
    else
    {
        CHalfLifeMultiplay::PlayerSpawn( pPlayer );
        if( pPlayer )
            pPlayer->pev->maxspeed = 270.0f;
    }

    if( !pPlayer )
        return;

    if( mode != GOLD_MODE_ZOMBIE || !g_GoldPlayers[idx].bIsZombie )
    {
        float prot = mp_spawnprotect.value;
        if( prot > 0.0f && idx >= 1 && idx <= 32 )
        {
            g_GoldPlayers[idx].bProtected = true;
            g_GoldPlayers[idx].flProtectEnd = gpGlobals->time + prot;

            if( !( mode == GOLD_MODE_GUNGAME && g_GoldPlayers[idx].iGunLevel == GUNGAME_MAX_LEVEL ) )
            {
                pPlayer->pev->renderfx = kRenderFxGlowShell;
                pPlayer->pev->renderamt = 18;
                pPlayer->pev->rendercolor = Vector( 255, 195, 50 );
            }
        }
    }
}

void CHalfLifeGold::PlayerThink( CBasePlayer *pPlayer )
{
    CHalfLifeMultiplay::PlayerThink( pPlayer );

    if( !pPlayer || !pPlayer->IsAlive() )
        return;

    int idx = pPlayer->entindex();
    int mode = Gold_GetMode();

    if( mode == GOLD_MODE_ZOMBIE && idx >= 1 && idx <= 32 && g_GoldPlayers[idx].bIsZombie )
    {
        pPlayer->pev->maxspeed = 340.0f;
        pPlayer->pev->gravity = 0.78f;
    }
    else if( mode == GOLD_MODE_GUNGAME && idx >= 1 && idx <= 32 && g_GoldPlayers[idx].iGunLevel == GUNGAME_MAX_LEVEL )
    {
        pPlayer->pev->maxspeed = 325.0f;
    }
    else
    {
        pPlayer->pev->maxspeed = 270.0f;
    }

    if( idx >= 1 && idx <= 32 && g_GoldPlayers[idx].bProtected )
    {
        bool attacked = ( pPlayer->pev->button & ( IN_ATTACK | IN_ATTACK2 ) ) != 0;
        if( attacked || gpGlobals->time >= g_GoldPlayers[idx].flProtectEnd )
        {
            Gold_ClearGlow( pPlayer );
            if( mode == GOLD_MODE_GUNGAME && g_GoldPlayers[idx].iGunLevel == GUNGAME_MAX_LEVEL )
            {
                pPlayer->pev->renderfx = kRenderFxGlowShell;
                pPlayer->pev->renderamt = 16;
                pPlayer->pev->rendercolor = Vector( 255, 200, 40 );
            }
        }
    }
}

BOOL CHalfLifeGold::FPlayerCanTakeDamage( CBasePlayer *pPlayer, CBaseEntity *pAttacker )
{
    if( pPlayer )
    {
        int idx = pPlayer->entindex();
        if( idx >= 1 && idx <= 32 && g_GoldPlayers[idx].bProtected )
        {
            if( pAttacker && pAttacker != pPlayer )
                return FALSE;
        }
    }

    if( Gold_GetMode() == GOLD_MODE_ZOMBIE && pPlayer && pAttacker && pAttacker != pPlayer && pAttacker->IsPlayer() )
    {
        if( PlayerRelationship( pPlayer, pAttacker ) == GR_TEAMMATE && friendlyfire.value == 0.0f )
            return FALSE;
    }

    return CHalfLifeMultiplay::FPlayerCanTakeDamage( pPlayer, pAttacker );
}

BOOL CHalfLifeGold::CanHavePlayerItem( CBasePlayer *pPlayer, CBasePlayerItem *pItem )
{
    int mode = Gold_GetMode();
    int idx = pPlayer ? pPlayer->entindex() : 0;

    if( mode == GOLD_MODE_ZOMBIE && idx >= 1 && idx <= 32 && g_GoldPlayers[idx].bIsZombie )
    {
        if( pItem && pItem->m_iId != WEAPON_CROWBAR )
            return FALSE;
    }
    if( mode == GOLD_MODE_GUNGAME && !g_bAllowGunGive )
    {
        return FALSE;
    }

    return CHalfLifeMultiplay::CanHavePlayerItem( pPlayer, pItem );
}

BOOL CHalfLifeGold::CanHaveItem( CBasePlayer *pPlayer, CItem *pItem )
{
    if( Gold_GetMode() == GOLD_MODE_ZOMBIE && pPlayer )
    {
        int idx = pPlayer->entindex();
        if( idx >= 1 && idx <= 32 && g_GoldPlayers[idx].bIsZombie )
            return FALSE;
    }
    return CHalfLifeMultiplay::CanHaveItem( pPlayer, pItem );
}

int CHalfLifeGold::DeadPlayerWeapons( CBasePlayer *pPlayer )
{
    int mode = Gold_GetMode();
    if( mode == GOLD_MODE_GUNGAME || mode == GOLD_MODE_ZOMBIE )
        return GR_PLR_DROP_GUN_NO;
    return CHalfLifeMultiplay::DeadPlayerWeapons( pPlayer );
}

int CHalfLifeGold::DeadPlayerAmmo( CBasePlayer *pPlayer )
{
    int mode = Gold_GetMode();
    if( mode == GOLD_MODE_GUNGAME || mode == GOLD_MODE_ZOMBIE )
        return GR_PLR_DROP_AMMO_NO;
    return CHalfLifeMultiplay::DeadPlayerAmmo( pPlayer );
}

void CHalfLifeGold::PlayerKilled( CBasePlayer *pVictim, entvars_t *pKiller, entvars_t *pInflictor )
{
    int mode = Gold_GetMode();

    if( pVictim )
    {
        Gold_ClearGlow( pVictim );
        int vIdx = pVictim->entindex();

        CBaseEntity *ktmp = CBaseEntity::Instance( pKiller );
        CBasePlayer *peKiller = ( ktmp && ktmp->IsPlayer() ) ? (CBasePlayer *)ktmp : NULL;

        if( vIdx >= 1 && vIdx <= 32 )
        {
            if( g_GoldPlayers[vIdx].iKillStreak >= 3 && peKiller && peKiller != pVictim )
            {
                UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[HL Gold] %s corto la racha de %d bajas de %s!\n",
                    STRING( peKiller->pev->netname ), g_GoldPlayers[vIdx].iKillStreak, STRING( pVictim->pev->netname ) ) );
            }
            g_GoldPlayers[vIdx].iKillStreak = 0;

            if( mode == GOLD_MODE_ZOMBIE && g_iZombiePhase == ZB_ACTIVE && !g_GoldPlayers[vIdx].bIsZombie )
            {
                if( peKiller && peKiller != pVictim )
                {
                    int kIdx = peKiller->entindex();
                    if( kIdx >= 1 && kIdx <= 32 && g_GoldPlayers[kIdx].bIsZombie )
                    {
                        g_GoldPlayers[vIdx].bIsZombie = true;
                        UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[ZOMBIE] %s infecto a %s!\n",
                            STRING( peKiller->pev->netname ), STRING( pVictim->pev->netname ) ) );
                    }
                }
            }
        }

        if( peKiller && peKiller != pVictim )
        {
            int kIdx = peKiller->entindex();
            if( kIdx >= 1 && kIdx <= 32 )
            {
                g_GoldPlayers[kIdx].iKillStreak++;
                int s = g_GoldPlayers[kIdx].iKillStreak;
                if( mode != GOLD_MODE_GUNGAME )
                {
                    if( s == 3 )
                        UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[RACHA] %s lleva 3 bajas seguidas! (IMPARABLE)\n", STRING( peKiller->pev->netname ) ) );
                    else if( s == 5 )
                        UTIL_ClientPrintAll( HUD_PRINTCENTER, UTIL_VarArgs( "%s ESTA DOMINANDO! (5 bajas)\n", STRING( peKiller->pev->netname ) ) );
                    else if( s == 8 )
                        UTIL_ClientPrintAll( HUD_PRINTCENTER, UTIL_VarArgs( "%s EN MODO DIOS! (8 bajas)\n", STRING( peKiller->pev->netname ) ) );
                    else if( s >= 12 && ( s % 4 == 0 ) )
                        UTIL_ClientPrintAll( HUD_PRINTCENTER, UTIL_VarArgs( "%s ES UNA LEYENDA! (%d bajas)\n", STRING( peKiller->pev->netname ), s ) );
                }
            }
        }
    }

    CHalfLifeMultiplay::PlayerKilled( pVictim, pKiller, pInflictor );

    if( mode == GOLD_MODE_GUNGAME && pVictim && !g_fGameOver )
    {
        CBaseEntity *ktmp = CBaseEntity::Instance( pKiller );
        CBasePlayer *peKiller = ( ktmp && ktmp->IsPlayer() ) ? (CBasePlayer *)ktmp : NULL;

        if( peKiller && peKiller != pVictim && peKiller->IsAlive() )
        {
            int kIdx = peKiller->entindex();
            int vIdx = pVictim->entindex();
            if( kIdx >= 1 && kIdx <= 32 )
            {
                bool usedCrowbar = ( pInflictor == peKiller->pev ) && peKiller->m_pActiveItem && ( peKiller->m_pActiveItem->m_iId == WEAPON_CROWBAR );

                if( g_GoldPlayers[kIdx].iGunLevel >= GUNGAME_MAX_LEVEL )
                {
                    UTIL_ClientPrintAll( HUD_PRINTCENTER, UTIL_VarArgs( "VICTORIA! %s GANO EL GUNGAME!", STRING( peKiller->pev->netname ) ) );
                    UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[GUNGAME] %s gano con la Palanca Dorada!\n", STRING( peKiller->pev->netname ) ) );
                    GoToIntermission();
                    return;
                }

                g_GoldPlayers[kIdx].iGunLevel++;
                if( usedCrowbar && vIdx >= 1 && vIdx <= 32 && g_GoldPlayers[vIdx].iGunLevel > 1 )
                {
                    g_GoldPlayers[vIdx].iGunLevel--;
                    UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[GUNGAME] HUMILLACION! %s robo nivel a %s con la palanca!\n",
                        STRING( peKiller->pev->netname ), STRING( pVictim->pev->netname ) ) );
                }

                Gold_GiveGunGameLoadout( peKiller, g_GoldPlayers[kIdx].iGunLevel );
            }
        }
    }
}

