#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "weapons.h"
#include "gamerules.h"
#include "game.h"
#include "hlgold_modes.h"

struct GoldPlayerState
{
    float flProtectEnd;
    float flNextHitSound;
    int   iKillStreak;
    bool  bProtected;
};

static GoldPlayerState g_GoldPlayers[33];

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
    case GOLD_MODE_GUNGAME: return "GunGame";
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
    g_GoldPlayers[idx].flNextHitSound = 0.0f;
    g_GoldPlayers[idx].iKillStreak = 0;
    g_GoldPlayers[idx].bProtected = false;
}

static void Gold_ClearProtection( CBasePlayer *pPlayer )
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

void Gold_PrintModeInfo( CBasePlayer *pPlayer )
{
    if( !pPlayer )
        return;
    int mode = Gold_GetMode();
    int idx = pPlayer->entindex();
    int streak = ( idx >= 1 && idx <= 32 ) ? g_GoldPlayers[idx].iKillStreak : 0;

    ClientPrint( pPlayer->pev, HUD_PRINTTALK,
        UTIL_VarArgs( "[HL Gold 3.0] Modo actual: %s | Tu racha: %d bajas\n", Gold_GetModeName( mode ), streak ) );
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

    if( gpGlobals->time < g_GoldPlayers[atkIdx].flNextHitSound )
        return;

    g_GoldPlayers[atkIdx].flNextHitSound = gpGlobals->time + 0.06f;

    if( !pVictim->IsAlive() || pVictim->pev->health <= 0 )
        CLIENT_COMMAND( pAttacker->edict(), "play buttons/bell1.wav\n" );
    else
        CLIENT_COMMAND( pAttacker->edict(), "play buttons/blip1.wav\n" );
}

CHalfLifeGold::CHalfLifeGold() : CHalfLifeMultiplay()
{
    for( int i = 0; i < 33; i++ )
        Gold_ResetPlayerState( i );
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

void CHalfLifeGold::Think( void )
{
    CHalfLifeMultiplay::Think();
}

void CHalfLifeGold::InitHUD( CBasePlayer *pl )
{
    CHalfLifeMultiplay::InitHUD( pl );

    if( pl )
    {
        int idx = pl->entindex();
        Gold_ResetPlayerState( idx );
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
    CHalfLifeMultiplay::PlayerSpawn( pPlayer );

    if( !pPlayer )
        return;

    int idx = pPlayer->entindex();
    float prot = mp_spawnprotect.value;
    if( prot > 0.0f && idx >= 1 && idx <= 32 )
    {
        g_GoldPlayers[idx].bProtected = true;
        g_GoldPlayers[idx].flProtectEnd = gpGlobals->time + prot;

        pPlayer->pev->renderfx = kRenderFxGlowShell;
        pPlayer->pev->renderamt = 18;
        pPlayer->pev->rendercolor = Vector( 255, 195, 50 );
    }
}

void CHalfLifeGold::PlayerThink( CBasePlayer *pPlayer )
{
    CHalfLifeMultiplay::PlayerThink( pPlayer );

    if( !pPlayer || !pPlayer->IsAlive() )
        return;

    int idx = pPlayer->entindex();
    if( idx >= 1 && idx <= 32 && g_GoldPlayers[idx].bProtected )
    {
        bool attacked = ( pPlayer->pev->button & ( IN_ATTACK | IN_ATTACK2 ) ) != 0;
        if( attacked || gpGlobals->time >= g_GoldPlayers[idx].flProtectEnd )
        {
            Gold_ClearProtection( pPlayer );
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

    return CHalfLifeMultiplay::FPlayerCanTakeDamage( pPlayer, pAttacker );
}

void CHalfLifeGold::PlayerKilled( CBasePlayer *pVictim, entvars_t *pKiller, entvars_t *pInflictor )
{
    if( pVictim )
    {
        Gold_ClearProtection( pVictim );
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
        }

        if( peKiller && peKiller != pVictim )
        {
            int kIdx = peKiller->entindex();
            if( kIdx >= 1 && kIdx <= 32 )
            {
                g_GoldPlayers[kIdx].iKillStreak++;
                int s = g_GoldPlayers[kIdx].iKillStreak;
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

    CHalfLifeMultiplay::PlayerKilled( pVictim, pKiller, pInflictor );
}
