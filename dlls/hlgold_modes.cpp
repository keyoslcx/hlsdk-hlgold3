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
extern int gmsgTeamInfo;
extern int gmsgTeamScore;
extern int gmsgTeamNames;
extern int gmsgGameMode;
extern BOOL g_fGameOver;

enum ZombiePhase
{
    ZB_WAITING = 0,
    ZB_COUNTDOWN = 1,
    ZB_ACTIVE = 2,
    ZB_ROUNDEND = 3
};

enum GoldClass
{
    CLASS_ASSAULT = 1,
    CLASS_TANK = 2,
    CLASS_NINJA = 3,
    CLASS_SCIENTIST = 4
};

struct GoldPlayerState
{
    float flProtectEnd;
    float flNextHitMsg;
    float flFuryEnd;
    float flLowGravEnd;
    float flNextRegen;
    int   iKillStreak;
    bool  bProtected;
    bool  bIsZombie;
    int   iGunLevel;
    int   iClass;
    int   iCTFTeam;
    char  szHumanModel[64];
};

static GoldPlayerState g_GoldPlayers[33];
static int   g_iZombiePhase = ZB_WAITING;
static float g_flZombieTimer = 0.0f;
static int   g_iLastCountdownSec = -1;
static int   g_iLastModeSeen = -1;
static bool  g_bAllowGunGive = false;

static int   g_iCTFScore[3] = { 0, 0, 0 };
static bool  g_bCTFFlagsReady = false;
static float g_flNextPowerupSpawn = 0.0f;

static const int GUNGAME_MAX_LEVEL = 10;

// Stubs de entidades de mapas CTF reales (agctf_ag_crossfire, etc.)
class CGoldPointStub : public CBaseEntity
{
public:
    void Spawn( void )
    {
        pev->solid = SOLID_NOT;
        pev->effects |= EF_NODRAW;
    }
};
LINK_ENTITY_TO_CLASS( info_player_team1, CGoldPointStub );
LINK_ENTITY_TO_CLASS( info_player_team2, CGoldPointStub );
LINK_ENTITY_TO_CLASS( info_hmctfdetect, CGoldPointStub );

// Entidad de Orbe de Poder (Modo 3: Clases y Poderes)
class CGoldPowerup : public CBaseEntity
{
public:
    void Spawn( void );
    void EXPORT PowerThink( void );
    void EXPORT PowerTouch( CBaseEntity *pOther );
    int m_iPowerType;
    float m_flExpireTime;
};
LINK_ENTITY_TO_CLASS( gold_powerup, CGoldPowerup );

void CGoldPowerup::Spawn( void )
{
    PRECACHE_MODEL( "models/w_battery.mdl" );
    SET_MODEL( ENT( pev ), "models/w_battery.mdl" );
    UTIL_SetSize( pev, Vector( -16, -16, 0 ), Vector( 16, 16, 32 ) );
    pev->solid = SOLID_TRIGGER;
    pev->movetype = MOVETYPE_NONE;
    pev->avelocity = Vector( 0, 120, 0 );
    pev->renderfx = kRenderFxGlowShell;
    pev->renderamt = 28;
    m_iPowerType = RANDOM_LONG( 1, 3 );
    if( m_iPowerType == 1 )
        pev->rendercolor = Vector( 255, 190, 40 );   // Furia Dorada
    else if( m_iPowerType == 2 )
        pev->rendercolor = Vector( 60, 220, 255 );   // Escudo Total
    else
        pev->rendercolor = Vector( 185, 90, 255 );   // Salto Lunar

    m_flExpireTime = gpGlobals->time + 30.0f;
    SetTouch( &CGoldPowerup::PowerTouch );
    SetThink( &CGoldPowerup::PowerThink );
    pev->nextthink = gpGlobals->time + 0.1f;
}

void CGoldPowerup::PowerThink( void )
{
    if( Gold_GetMode() != GOLD_MODE_CLASSES || gpGlobals->time >= m_flExpireTime )
    {
        UTIL_Remove( this );
        return;
    }
    pev->angles.y += 6.0f;
    pev->nextthink = gpGlobals->time + 0.05f;
}

void CGoldPowerup::PowerTouch( CBaseEntity *pOther )
{
    if( !pOther || !pOther->IsPlayer() || !pOther->IsAlive() )
        return;

    CBasePlayer *pPlayer = (CBasePlayer *)pOther;
    int idx = pPlayer->entindex();
    if( idx < 1 || idx > 32 )
        return;

    EMIT_SOUND( ENT( pPlayer->pev ), CHAN_ITEM, "items/gunpickup2.wav", 1.0f, ATTN_NORM );

    if( m_iPowerType == 1 )
    {
        g_GoldPlayers[idx].flFuryEnd = gpGlobals->time + 12.0f;
        ClientPrint( pPlayer->pev, HUD_PRINTCENTER, "PODER: FURIA DORADA! (Dano x1.5 y Velocidad por 12s)" );
    }
    else if( m_iPowerType == 2 )
    {
        pPlayer->pev->health = Q_min( pPlayer->pev->health + 100.0f, pPlayer->pev->max_health + 50.0f );
        pPlayer->pev->armorvalue = Q_min( pPlayer->pev->armorvalue + 100.0f, 200.0f );
        ClientPrint( pPlayer->pev, HUD_PRINTCENTER, "PODER: ESCUDO TOTAL! (+100 Vida y +100 Armadura)" );
    }
    else
    {
        g_GoldPlayers[idx].flLowGravEnd = gpGlobals->time + 15.0f;
        pPlayer->m_fLongJump = TRUE;
        g_engfuncs.pfnSetPhysicsKeyValue( pPlayer->edict(), "slj", "1" );
        ClientPrint( pPlayer->pev, HUD_PRINTCENTER, "PODER: SALTO LUNAR! (Gravedad baja + LongJump por 15s)" );
    }

    UTIL_Remove( this );
}

// Entidad de Bandera CTF (Modo 4: compatible con item_flag_team1 / item_flag_team2 y mapas DM)
enum FlagState
{
    FLAG_AT_BASE = 0,
    FLAG_CARRIED = 1,
    FLAG_DROPPED = 2
};

class CGoldCTFFlag : public CBaseEntity
{
public:
    void Spawn( void );
    void ResetToBase( void );
    void DropAt( Vector vecPos );
    void EXPORT FlagThink( void );
    void EXPORT FlagTouch( CBaseEntity *pOther );

    int    m_iTeam;       // 1 = AZUL, 2 = DORADO
    int    m_iState;
    Vector m_vecHome;
    float  m_flReturnTime;
    EHANDLE m_hCarrier;
};

LINK_ENTITY_TO_CLASS( item_flag_team1, CGoldCTFFlag );
LINK_ENTITY_TO_CLASS( item_flag_team2, CGoldCTFFlag );

static CGoldCTFFlag *g_pFlags[3] = { NULL, NULL, NULL };

void CGoldCTFFlag::Spawn( void )
{
    PRECACHE_MODEL( "models/w_suit.mdl" );
    SET_MODEL( ENT( pev ), "models/w_suit.mdl" );
    UTIL_SetSize( pev, Vector( -24, -24, 0 ), Vector( 24, 24, 48 ) );

    if( FClassnameIs( pev, "item_flag_team1" ) )
        m_iTeam = 1;
    else
        m_iTeam = 2;

    m_vecHome = pev->origin;
    if( m_iTeam == 1 || m_iTeam == 2 )
        g_pFlags[m_iTeam] = this;

    ResetToBase();
    SetTouch( &CGoldCTFFlag::FlagTouch );
    SetThink( &CGoldCTFFlag::FlagThink );
    pev->nextthink = gpGlobals->time + 0.1f;
}

void CGoldCTFFlag::ResetToBase( void )
{
    m_iState = FLAG_AT_BASE;
    m_hCarrier = NULL;
    m_flReturnTime = 0.0f;
    UTIL_SetOrigin( pev, m_vecHome );
    pev->movetype = MOVETYPE_NONE;
    pev->solid = ( Gold_GetMode() == GOLD_MODE_CTF ) ? SOLID_TRIGGER : SOLID_NOT;
    pev->effects = ( Gold_GetMode() == GOLD_MODE_CTF ) ? 0 : EF_NODRAW;
    pev->renderfx = kRenderFxGlowShell;
    pev->renderamt = 35;
    pev->rendercolor = ( m_iTeam == 1 ) ? Vector( 50, 145, 255 ) : Vector( 255, 200, 40 );
}

void CGoldCTFFlag::DropAt( Vector vecPos )
{
    m_iState = FLAG_DROPPED;
    m_hCarrier = NULL;
    m_flReturnTime = gpGlobals->time + 25.0f;
    UTIL_SetOrigin( pev, vecPos + Vector( 0, 0, 16 ) );
    DROP_TO_FLOOR( ENT( pev ) );
    pev->solid = SOLID_TRIGGER;
    pev->effects = 0;
}

void CGoldCTFFlag::FlagThink( void )
{
    if( Gold_GetMode() != GOLD_MODE_CTF )
    {
        if( !( pev->effects & EF_NODRAW ) )
            ResetToBase();
        pev->nextthink = gpGlobals->time + 0.5f;
        return;
    }

    if( pev->effects & EF_NODRAW && m_iState == FLAG_AT_BASE )
        ResetToBase();

    if( m_iState == FLAG_AT_BASE || m_iState == FLAG_DROPPED )
        pev->angles.y += 5.0f;

    if( m_iState == FLAG_DROPPED && gpGlobals->time >= m_flReturnTime )
    {
        UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[CTF] La bandera %s regreso automaticamente a su base!\n",
            ( m_iTeam == 1 ) ? "AZUL" : "DORADA" ) );
        ResetToBase();
    }
    else if( m_iState == FLAG_CARRIED )
    {
        CBaseEntity *pCar = m_hCarrier;
        if( !pCar || !pCar->IsPlayer() || !pCar->IsAlive() )
        {
            if( pCar )
                DropAt( pCar->pev->origin );
            else
                ResetToBase();
        }
        else
        {
            UTIL_SetOrigin( pev, pCar->pev->origin );
        }
    }

    pev->nextthink = gpGlobals->time + 0.05f;
}

static void Gold_SendTeamScores( void )
{
    int mode = Gold_GetMode();
    if( mode == GOLD_MODE_CTF )
    {
        MESSAGE_BEGIN( MSG_ALL, gmsgTeamScore );
            WRITE_STRING( "AZUL" );
            WRITE_SHORT( g_iCTFScore[1] );
            WRITE_SHORT( 0 );
        MESSAGE_END();

        MESSAGE_BEGIN( MSG_ALL, gmsgTeamScore );
            WRITE_STRING( "DORADO" );
            WRITE_SHORT( g_iCTFScore[2] );
            WRITE_SHORT( 0 );
        MESSAGE_END();
    }
}

void CGoldCTFFlag::FlagTouch( CBaseEntity *pOther )
{
    if( Gold_GetMode() != GOLD_MODE_CTF || g_fGameOver )
        return;
    if( !pOther || !pOther->IsPlayer() || !pOther->IsAlive() )
        return;

    CBasePlayer *pPlayer = (CBasePlayer *)pOther;
    int idx = pPlayer->entindex();
    if( idx < 1 || idx > 32 )
        return;

    int plrTeam = g_GoldPlayers[idx].iCTFTeam;
    if( plrTeam != 1 && plrTeam != 2 )
        return;

    // Tocar bandera de TU propio equipo
    if( plrTeam == m_iTeam )
    {
        if( m_iState == FLAG_DROPPED )
        {
            ResetToBase();
            UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[CTF] %s devolvio la bandera %s a su base!\n",
                STRING( pPlayer->pev->netname ), ( m_iTeam == 1 ) ? "AZUL" : "DORADA" ) );
            for( int i = 1; i <= gpGlobals->maxClients; i++ )
            {
                CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
                if( plr && plr->IsPlayer() ) CLIENT_COMMAND( plr->edict(), "play buttons/blip1.wav\n" );
            }
            return;
        }

        // Tu bandera esta en base -> verificar si cargas la bandera enemiga!
        if( m_iState == FLAG_AT_BASE )
        {
            int enemyTeam = ( plrTeam == 1 ) ? 2 : 1;
            CGoldCTFFlag *pEnemyFlag = g_pFlags[enemyTeam];
            if( pEnemyFlag && pEnemyFlag->m_iState == FLAG_CARRIED && (CBaseEntity *)pEnemyFlag->m_hCarrier == pPlayer )
            {
                g_iCTFScore[plrTeam]++;
                pPlayer->AddPoints( 5, TRUE );
                pEnemyFlag->ResetToBase();
                Gold_SendTeamScores();

                UTIL_ClientPrintAll( HUD_PRINTCENTER, UTIL_VarArgs( "CAPTURA! %s ANOTO PARA EL EQUIPO %s! (%d - %d)",
                    STRING( pPlayer->pev->netname ),
                    ( plrTeam == 1 ) ? "AZUL" : "DORADO",
                    g_iCTFScore[1], g_iCTFScore[2] ) );
                UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[CTF] %s capturo la bandera! Marcador: AZUL %d - %d DORADO\n",
                    STRING( pPlayer->pev->netname ), g_iCTFScore[1], g_iCTFScore[2] ) );

                for( int i = 1; i <= gpGlobals->maxClients; i++ )
                {
                    CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
                    if( plr && plr->IsPlayer() ) CLIENT_COMMAND( plr->edict(), "play buttons/bell1.wav\n" );
                }

                int targetCaps = (int)mp_ctfcaptures.value;
                if( targetCaps < 1 ) targetCaps = 5;
                if( g_iCTFScore[plrTeam] >= targetCaps )
                {
                    UTIL_ClientPrintAll( HUD_PRINTCENTER, UTIL_VarArgs( "VICTORIA DEL EQUIPO %s!", ( plrTeam == 1 ) ? "AZUL" : "DORADO" ) );
                    g_pGameRules->EndMultiplayerGame();
                }
            }
        }
        return;
    }

    // Tocar bandera ENEMIGA
    if( m_iState == FLAG_AT_BASE || m_iState == FLAG_DROPPED )
    {
        m_iState = FLAG_CARRIED;
        m_hCarrier = pPlayer;
        pev->solid = SOLID_NOT;
        pev->effects |= EF_NODRAW;

        UTIL_ClientPrintAll( HUD_PRINTCENTER, UTIL_VarArgs( "%s TOMO LA BANDERA %s!",
            STRING( pPlayer->pev->netname ), ( m_iTeam == 1 ) ? "AZUL" : "DORADA" ) );
        UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[CTF] %s lleva la bandera %s! Detenganlo!\n",
            STRING( pPlayer->pev->netname ), ( m_iTeam == 1 ) ? "AZUL" : "DORADA" ) );
        CLIENT_COMMAND( pPlayer->edict(), "play buttons/blip1.wav\n" );
    }
}

static void Gold_EnsureCTFFlags( void )
{
    if( g_bCTFFlagsReady )
        return;

    if( g_pFlags[1] && g_pFlags[2] )
    {
        g_bCTFFlagsReady = true;
        return;
    }

    // Buscar los 2 spawns mas lejanos del mapa DM para crear bases automaticas
    CBaseEntity *spots[64];
    int count = 0;
    CBaseEntity *pSpot = NULL;
    while( ( pSpot = UTIL_FindEntityByClassname( pSpot, "info_player_deathmatch" ) ) != NULL && count < 64 )
        spots[count++] = pSpot;

    if( count < 2 )
    {
        pSpot = NULL;
        while( ( pSpot = UTIL_FindEntityByClassname( pSpot, "info_player_start" ) ) != NULL && count < 64 )
            spots[count++] = pSpot;
    }

    if( count >= 2 )
    {
        int bestA = 0, bestB = 1;
        float bestDist = -1.0f;
        for( int i = 0; i < count; i++ )
        {
            for( int j = i + 1; j < count; j++ )
            {
                float d = ( spots[i]->pev->origin - spots[j]->pev->origin ).Length();
                if( d > bestDist )
                {
                    bestDist = d;
                    bestA = i;
                    bestB = j;
                }
            }
        }
        if( !g_pFlags[1] )
            CBaseEntity::Create( "item_flag_team1", spots[bestA]->pev->origin + Vector( 0, 0, 12 ), g_vecZero );
        if( !g_pFlags[2] )
            CBaseEntity::Create( "item_flag_team2", spots[bestB]->pev->origin + Vector( 0, 0, 12 ), g_vecZero );
        g_bCTFFlagsReady = true;
    }
}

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

static const char *Gold_GetClassName( int c )
{
    switch( c )
    {
    case CLASS_TANK:      return "Tanque";
    case CLASS_NINJA:     return "Ninja";
    case CLASS_SCIENTIST: return "Cientifico";
    case CLASS_ASSAULT:
    default:              return "Asalto";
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
    case GOLD_MODE_CTF:     return "Captura la Bandera (CTF)";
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
    g_GoldPlayers[idx].flFuryEnd = 0.0f;
    g_GoldPlayers[idx].flLowGravEnd = 0.0f;
    g_GoldPlayers[idx].flNextRegen = 0.0f;
    g_GoldPlayers[idx].iKillStreak = 0;
    g_GoldPlayers[idx].bProtected = false;
    g_GoldPlayers[idx].bIsZombie = false;
    g_GoldPlayers[idx].iGunLevel = 1;
    g_GoldPlayers[idx].iClass = CLASS_ASSAULT;
    g_GoldPlayers[idx].iCTFTeam = 0;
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

static void Gold_SyncTeamInfo( CBasePlayer *pPlayer )
{
    if( !pPlayer )
        return;
    const char *tname = g_pGameRules->GetTeamID( pPlayer );
    strlcpy( pPlayer->m_szTeamName, tname, TEAM_NAME_LENGTH );
    int tIdx = g_pGameRules->GetTeamIndex( tname );

    MESSAGE_BEGIN( MSG_ALL, gmsgTeamInfo );
        WRITE_BYTE( ENTINDEX( pPlayer->edict() ) );
        WRITE_STRING( pPlayer->m_szTeamName );
    MESSAGE_END();

    MESSAGE_BEGIN( MSG_ALL, gmsgScoreInfo );
        WRITE_BYTE( ENTINDEX( pPlayer->edict() ) );
        WRITE_SHORT( (int)pPlayer->pev->frags );
        WRITE_SHORT( pPlayer->m_iDeaths );
        WRITE_SHORT( 0 );
        WRITE_SHORT( tIdx + 1 );
    MESSAGE_END();
}

static void Gold_AssignBalancedCTFTeam( CBasePlayer *pPlayer )
{
    if( !pPlayer )
        return;
    int idx = pPlayer->entindex();
    if( idx < 1 || idx > 32 )
        return;
    if( g_GoldPlayers[idx].iCTFTeam == 1 || g_GoldPlayers[idx].iCTFTeam == 2 )
        return;

    int c1 = 0, c2 = 0;
    for( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        if( i == idx ) continue;
        CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
        if( plr && plr->IsPlayer() )
        {
            if( g_GoldPlayers[i].iCTFTeam == 1 ) c1++;
            else if( g_GoldPlayers[i].iCTFTeam == 2 ) c2++;
        }
    }
    g_GoldPlayers[idx].iCTFTeam = ( c1 <= c2 ) ? 1 : 2;
    ClientPrint( pPlayer->pev, HUD_PRINTTALK, UTIL_VarArgs( "[CTF] Fuiste asignado al Equipo %s!\n",
        ( g_GoldPlayers[idx].iCTFTeam == 1 ) ? "AZUL" : "DORADO" ) );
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

static void Gold_ApplyClassLoadout( CBasePlayer *pPlayer, int cls )
{
    if( !pPlayer )
        return;

    int oldAuto = pPlayer->m_iAutoWepSwitch;
    pPlayer->m_iAutoWepSwitch = 0;
    pPlayer->RemoveAllItems( FALSE );
    pPlayer->pev->weapons |= ( 1 << WEAPON_SUIT );
    pPlayer->GiveNamedItem( "weapon_crowbar" );

    pPlayer->m_fLongJump = FALSE;
    g_engfuncs.pfnSetPhysicsKeyValue( pPlayer->edict(), "slj", "0" );

    switch( cls )
    {
    case CLASS_TANK:
        pPlayer->GiveNamedItem( "weapon_shotgun" );
        pPlayer->GiveNamedItem( "weapon_rpg" );
        pPlayer->GiveAmmo( 48, "buckshot", BUCKSHOT_MAX_CARRY );
        pPlayer->GiveAmmo( 4, "rockets", ROCKET_MAX_CARRY );
        pPlayer->SelectItem( "weapon_shotgun" );
        pPlayer->pev->max_health = 200.0f;
        pPlayer->pev->health = 200.0f;
        pPlayer->pev->armorvalue = 150.0f;
        pPlayer->pev->gravity = 1.0f;
        pPlayer->pev->maxspeed = 225.0f;
        break;
    case CLASS_NINJA:
        pPlayer->GiveNamedItem( "weapon_357" );
        pPlayer->GiveNamedItem( "weapon_crossbow" );
        pPlayer->GiveAmmo( 30, "357", _357_MAX_CARRY );
        pPlayer->GiveAmmo( 20, "bolts", BOLT_MAX_CARRY );
        pPlayer->SelectItem( "weapon_357" );
        pPlayer->pev->max_health = 90.0f;
        pPlayer->pev->health = 90.0f;
        pPlayer->pev->armorvalue = 35.0f;
        pPlayer->pev->gravity = 0.65f;
        pPlayer->pev->maxspeed = 355.0f;
        pPlayer->m_fLongJump = TRUE;
        g_engfuncs.pfnSetPhysicsKeyValue( pPlayer->edict(), "slj", "1" );
        break;
    case CLASS_SCIENTIST:
        pPlayer->GiveNamedItem( "weapon_9mmhandgun" );
        pPlayer->GiveNamedItem( "weapon_gauss" );
        pPlayer->GiveAmmo( 68, "9mm", _9MM_MAX_CARRY );
        pPlayer->GiveAmmo( 80, "uranium", URANIUM_MAX_CARRY );
        pPlayer->SelectItem( "weapon_gauss" );
        pPlayer->pev->max_health = 115.0f;
        pPlayer->pev->health = 115.0f;
        pPlayer->pev->armorvalue = 80.0f;
        pPlayer->pev->gravity = 1.0f;
        pPlayer->pev->maxspeed = 270.0f;
        break;
    case CLASS_ASSAULT:
    default:
        pPlayer->GiveNamedItem( "weapon_9mmhandgun" );
        pPlayer->GiveNamedItem( "weapon_9mmAR" );
        pPlayer->GiveAmmo( 150, "9mm", _9MM_MAX_CARRY );
        pPlayer->GiveAmmo( 2, "ARgrenades", M203_GRENADE_MAX_CARRY );
        pPlayer->SelectItem( "weapon_9mmAR" );
        pPlayer->pev->max_health = 100.0f;
        pPlayer->pev->health = 100.0f;
        pPlayer->pev->armorvalue = 75.0f;
        pPlayer->pev->gravity = 1.0f;
        pPlayer->pev->maxspeed = 275.0f;
        break;
    }

    pPlayer->m_iAutoWepSwitch = oldAuto;
    ClientPrint( pPlayer->pev, HUD_PRINTCENTER, UTIL_VarArgs( "CLASE: %s (escribe /clase 1-4 para cambiar)", Gold_GetClassName( cls ) ) );
}

void Gold_HandleClassCommand( CBasePlayer *pPlayer, const char *arg )
{
    if( !pPlayer )
        return;
    int idx = pPlayer->entindex();
    if( idx < 1 || idx > 32 )
        return;

    int nextCls = g_GoldPlayers[idx].iClass + 1;
    if( arg && arg[0] )
    {
        int parsed = atoi( arg );
        if( parsed >= 1 && parsed <= 4 )
            nextCls = parsed;
    }
    if( nextCls > 4 || nextCls < 1 )
        nextCls = 1;

    g_GoldPlayers[idx].iClass = nextCls;
    ClientPrint( pPlayer->pev, HUD_PRINTTALK, UTIL_VarArgs( "[CLASES] Elegiste: %s! Se aplicara al reaparecer (o ahora si estas vivo en base).\n", Gold_GetClassName( nextCls ) ) );
    ClientPrint( pPlayer->pev, HUD_PRINTTALK, "  1=Asalto | 2=Tanque | 3=Ninja | 4=Cientifico\n" );

    if( Gold_GetMode() == GOLD_MODE_CLASSES && pPlayer->IsAlive() && g_GoldPlayers[idx].bProtected )
        Gold_ApplyClassLoadout( pPlayer, nextCls );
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
    Gold_SyncTeamInfo( pPlayer );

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
    Gold_SyncTeamInfo( pPlayer );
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
    else if( mode == GOLD_MODE_CLASSES && idx >= 1 && idx <= 32 )
    {
        ClientPrint( pPlayer->pev, HUD_PRINTTALK,
            UTIL_VarArgs( "[HL Gold 3.0] Modo: %s | Clase: %s (usa /clase 1-4)\n", Gold_GetModeName( mode ), Gold_GetClassName( g_GoldPlayers[idx].iClass ) ) );
    }
    else if( mode == GOLD_MODE_CTF )
    {
        ClientPrint( pPlayer->pev, HUD_PRINTTALK,
            UTIL_VarArgs( "[HL Gold 3.0] CTF | Marcador: AZUL %d - %d DORADO (Meta: %d)\n", g_iCTFScore[1], g_iCTFScore[2], (int)mp_ctfcaptures.value ) );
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

    if( mode == GOLD_MODE_CLASSES )
    {
        if( g_GoldPlayers[atkIdx].iClass == CLASS_NINJA && isMelee )
            flDamage = 50.0f;
        if( gpGlobals->time < g_GoldPlayers[atkIdx].flFuryEnd )
            flDamage *= 1.5f;
    }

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
    g_iCTFScore[1] = g_iCTFScore[2] = 0;
    g_bCTFFlagsReady = false;
    g_pFlags[1] = g_pFlags[2] = NULL;
    g_flNextPowerupSpawn = gpGlobals->time + 15.0f;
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

int CHalfLifeGold::GetTeamIndex( const char *pTeamName )
{
    if( !pTeamName || !pTeamName[0] )
        return -1;
    if( Gold_GetMode() == GOLD_MODE_CTF )
    {
        if( FStrEq( pTeamName, "AZUL" ) ) return 0;
        if( FStrEq( pTeamName, "DORADO" ) ) return 1;
    }
    else if( Gold_GetMode() == GOLD_MODE_ZOMBIE )
    {
        if( FStrEq( pTeamName, "HUMANOS" ) ) return 0;
        if( FStrEq( pTeamName, "ZOMBIES" ) ) return 1;
    }
    return -1;
}

const char *CHalfLifeGold::GetIndexedTeamName( int teamIndex )
{
    if( Gold_GetMode() == GOLD_MODE_CTF )
    {
        if( teamIndex == 0 ) return "AZUL";
        if( teamIndex == 1 ) return "DORADO";
    }
    else if( Gold_GetMode() == GOLD_MODE_ZOMBIE )
    {
        if( teamIndex == 0 ) return "HUMANOS";
        if( teamIndex == 1 ) return "ZOMBIES";
    }
    return "";
}

const char *CHalfLifeGold::GetTeamID( CBaseEntity *pEntity )
{
    if( !pEntity || !pEntity->IsPlayer() )
        return "";
    int idx = pEntity->entindex();
    if( idx < 1 || idx > 32 )
        return "";
    int mode = Gold_GetMode();
    if( mode == GOLD_MODE_ZOMBIE )
        return g_GoldPlayers[idx].bIsZombie ? "ZOMBIES" : "HUMANOS";
    if( mode == GOLD_MODE_CTF )
    {
        if( g_GoldPlayers[idx].iCTFTeam == 1 ) return "AZUL";
        if( g_GoldPlayers[idx].iCTFTeam == 2 ) return "DORADO";
    }
    return "";
}

int CHalfLifeGold::PlayerRelationship( CBaseEntity *pPlayer, CBaseEntity *pTarget )
{
    if( !pPlayer || !pTarget || !pPlayer->IsPlayer() || !pTarget->IsPlayer() )
        return GR_NOTTEAMMATE;

    int mode = Gold_GetMode();
    int i1 = pPlayer->entindex();
    int i2 = pTarget->entindex();
    if( i1 < 1 || i1 > 32 || i2 < 1 || i2 > 32 )
        return GR_NOTTEAMMATE;

    if( mode == GOLD_MODE_ZOMBIE )
        return ( g_GoldPlayers[i1].bIsZombie == g_GoldPlayers[i2].bIsZombie ) ? GR_TEAMMATE : GR_ENEMY;
    if( mode == GOLD_MODE_CTF )
        return ( g_GoldPlayers[i1].iCTFTeam == g_GoldPlayers[i2].iCTFTeam && g_GoldPlayers[i1].iCTFTeam != 0 ) ? GR_TEAMMATE : GR_ENEMY;

    return GR_NOTTEAMMATE;
}

void CHalfLifeGold::UpdateGameMode( CBasePlayer *pPlayer )
{
    MESSAGE_BEGIN( MSG_ONE, gmsgGameMode, NULL, pPlayer->edict() );
        WRITE_BYTE( IsTeamplay() ? 1 : 0 );
    MESSAGE_END();
}

edict_t *CHalfLifeGold::GetPlayerSpawnSpot( CBasePlayer *pPlayer )
{
    if( Gold_GetMode() == GOLD_MODE_CTF && pPlayer )
    {
        int idx = pPlayer->entindex();
        if( idx >= 1 && idx <= 32 )
        {
            Gold_AssignBalancedCTFTeam( pPlayer );
            const char *cls = ( g_GoldPlayers[idx].iCTFTeam == 1 ) ? "info_player_team1" : "info_player_team2";
            CBaseEntity *spots[32];
            int cnt = 0;
            CBaseEntity *pSpot = NULL;
            while( ( pSpot = UTIL_FindEntityByClassname( pSpot, cls ) ) != NULL && cnt < 32 )
                spots[cnt++] = pSpot;

            if( cnt > 0 )
            {
                CBaseEntity *chosen = spots[RANDOM_LONG( 0, cnt - 1 )];
                pPlayer->pev->origin = chosen->pev->origin + Vector( 0, 0, 1 );
                pPlayer->pev->v_angle = g_vecZero;
                pPlayer->pev->velocity = g_vecZero;
                pPlayer->pev->angles = chosen->pev->angles;
                pPlayer->pev->punchangle = g_vecZero;
                pPlayer->pev->fixangle = TRUE;
                return chosen->edict();
            }
        }
    }
    return CHalfLifeMultiplay::GetPlayerSpawnSpot( pPlayer );
}

static void Gold_BroadcastTeamNamesToAll( void )
{
    int mode = Gold_GetMode();
    for( int i = 1; i <= gpGlobals->maxClients; i++ )
    {
        CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
        if( !plr || !plr->IsPlayer() )
            continue;

        MESSAGE_BEGIN( MSG_ONE, gmsgGameMode, NULL, plr->edict() );
            WRITE_BYTE( ( mode == GOLD_MODE_CTF || mode == GOLD_MODE_ZOMBIE ) ? 1 : 0 );
        MESSAGE_END();

        if( mode == GOLD_MODE_CTF )
        {
            MESSAGE_BEGIN( MSG_ONE, gmsgTeamNames, NULL, plr->edict() );
                WRITE_BYTE( 2 );
                WRITE_STRING( "AZUL" );
                WRITE_STRING( "DORADO" );
            MESSAGE_END();
        }
        else if( mode == GOLD_MODE_ZOMBIE )
        {
            MESSAGE_BEGIN( MSG_ONE, gmsgTeamNames, NULL, plr->edict() );
                WRITE_BYTE( 2 );
                WRITE_STRING( "HUMANOS" );
                WRITE_STRING( "ZOMBIES" );
            MESSAGE_END();
        }
        Gold_SyncTeamInfo( plr );
    }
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
        g_iCTFScore[1] = g_iCTFScore[2] = 0;
        g_flNextPowerupSpawn = gpGlobals->time + 10.0f;

        UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[HL Gold 3.0] Modo cambiado a: %s!\n", Gold_GetModeName( mode ) ) );

        for( int i = 1; i <= gpGlobals->maxClients; i++ )
        {
            CBasePlayer *plr = (CBasePlayer *)UTIL_PlayerByIndex( i );
            if( plr && plr->IsPlayer() )
            {
                g_GoldPlayers[i].bIsZombie = false;
                g_GoldPlayers[i].iGunLevel = 1;
                g_GoldPlayers[i].iCTFTeam = 0;
                g_GoldPlayers[i].flFuryEnd = 0.0f;
                g_GoldPlayers[i].flLowGravEnd = 0.0f;
                if( g_GoldPlayers[i].szHumanModel[0] )
                    Gold_SetModel( plr, g_GoldPlayers[i].szHumanModel );
                plr->Spawn();
            }
        }
        Gold_BroadcastTeamNamesToAll();
        if( mode == GOLD_MODE_CTF )
        {
            Gold_EnsureCTFFlags();
            if( g_pFlags[1] ) g_pFlags[1]->ResetToBase();
            if( g_pFlags[2] ) g_pFlags[2]->ResetToBase();
            Gold_SendTeamScores();
        }
    }

    if( mode == GOLD_MODE_CTF )
        Gold_EnsureCTFFlags();

    if( mode == GOLD_MODE_CLASSES && !g_fGameOver && gpGlobals->time >= g_flNextPowerupSpawn )
    {
        g_flNextPowerupSpawn = gpGlobals->time + 25.0f;
        CBaseEntity *spots[48];
        int cnt = 0;
        CBaseEntity *pSpot = NULL;
        while( ( pSpot = UTIL_FindEntityByClassname( pSpot, "info_player_deathmatch" ) ) != NULL && cnt < 48 )
            spots[cnt++] = pSpot;
        if( cnt > 0 )
        {
            CBaseEntity *pick = spots[RANDOM_LONG( 0, cnt - 1 )];
            CBaseEntity::Create( "gold_powerup", pick->pev->origin + Vector( 0, 0, 8 ), g_vecZero );
            UTIL_ClientPrintAll( HUD_PRINTTALK, "[PODERES] Aparecio un Orbe de Poder en el mapa!\n" );
        }
    }

    if( mode == GOLD_MODE_ZOMBIE && !g_fGameOver )
    {
        int totalPlayers = 0, aliveHumans = 0, aliveZombies = 0;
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

        int mode = Gold_GetMode();
        if( mode == GOLD_MODE_CTF )
        {
            Gold_AssignBalancedCTFTeam( pl );
            MESSAGE_BEGIN( MSG_ONE, gmsgTeamNames, NULL, pl->edict() );
                WRITE_BYTE( 2 );
                WRITE_STRING( "AZUL" );
                WRITE_STRING( "DORADO" );
            MESSAGE_END();
            Gold_SyncTeamInfo( pl );
            Gold_SendTeamScores();
        }
        else if( mode == GOLD_MODE_ZOMBIE )
        {
            MESSAGE_BEGIN( MSG_ONE, gmsgTeamNames, NULL, pl->edict() );
                WRITE_BYTE( 2 );
                WRITE_STRING( "HUMANOS" );
                WRITE_STRING( "ZOMBIES" );
            MESSAGE_END();
            Gold_SyncTeamInfo( pl );
        }

        ClientPrint( pl->pev, HUD_PRINTTALK,
            UTIL_VarArgs( "[HL Gold 3.0] Bienvenido! Modo: %s (escribe /modo en el chat)\n", Gold_GetModeName( mode ) ) );
    }
}

void CHalfLifeGold::ClientDisconnected( edict_t *pClient )
{
    if( pClient )
    {
        int idx = ENTINDEX( pClient );
        CBasePlayer *pPlr = (CBasePlayer *)CBaseEntity::Instance( pClient );
        if( pPlr && Gold_GetMode() == GOLD_MODE_CTF )
        {
            for( int t = 1; t <= 2; t++ )
            {
                if( g_pFlags[t] && g_pFlags[t]->m_iState == FLAG_CARRIED && (CBaseEntity *)g_pFlags[t]->m_hCarrier == pPlr )
                    g_pFlags[t]->DropAt( pPlr->pev->origin );
            }
        }
        Gold_ResetPlayerState( idx );
    }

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
    if( FStrEq( pcmd, "clase_next" ) )
    {
        Gold_HandleClassCommand( pPlayer, "" );
        return TRUE;
    }
    if( FStrEq( pcmd, "clase" ) )
    {
        Gold_HandleClassCommand( pPlayer, CMD_ARGC() >= 2 ? CMD_ARGV( 1 ) : "" );
        return TRUE;
    }
    return CHalfLifeMultiplay::ClientCommand( pPlayer, pcmd );
}

void CHalfLifeGold::PlayerSpawn( CBasePlayer *pPlayer )
{
    int mode = Gold_GetMode();
    int idx = pPlayer ? pPlayer->entindex() : 0;

    if( idx >= 1 && idx <= 32 )
    {
        g_GoldPlayers[idx].flFuryEnd = 0.0f;
        g_GoldPlayers[idx].flLowGravEnd = 0.0f;
    }

    if( mode == GOLD_MODE_GUNGAME && pPlayer && idx >= 1 && idx <= 32 )
    {
        if( g_GoldPlayers[idx].iGunLevel < 1 || g_GoldPlayers[idx].iGunLevel > GUNGAME_MAX_LEVEL )
            g_GoldPlayers[idx].iGunLevel = 1;
        Gold_GiveGunGameLoadout( pPlayer, g_GoldPlayers[idx].iGunLevel );
    }
    else if( mode == GOLD_MODE_CLASSES && pPlayer && idx >= 1 && idx <= 32 )
    {
        Gold_ApplyClassLoadout( pPlayer, g_GoldPlayers[idx].iClass );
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
    else if( mode == GOLD_MODE_CTF && pPlayer && idx >= 1 && idx <= 32 )
    {
        Gold_AssignBalancedCTFTeam( pPlayer );
        CHalfLifeMultiplay::PlayerSpawn( pPlayer );
        pPlayer->pev->maxspeed = 270.0f;
        pPlayer->pev->armorvalue = 50.0f;
        Gold_SyncTeamInfo( pPlayer );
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
        pPlayer->pev->gravity = 1.0f;
    }
    else if( mode == GOLD_MODE_CLASSES && idx >= 1 && idx <= 32 )
    {
        int cls = g_GoldPlayers[idx].iClass;
        float spd = 275.0f;
        float grv = 1.0f;
        if( cls == CLASS_TANK ) spd = 225.0f;
        else if( cls == CLASS_NINJA ) { spd = 355.0f; grv = 0.65f; }
        else if( cls == CLASS_SCIENTIST )
        {
            spd = 270.0f;
            if( gpGlobals->time >= g_GoldPlayers[idx].flNextRegen )
            {
                g_GoldPlayers[idx].flNextRegen = gpGlobals->time + 2.0f;
                if( pPlayer->pev->health < pPlayer->pev->max_health )
                    pPlayer->pev->health = Q_min( pPlayer->pev->health + 4.0f, pPlayer->pev->max_health );
            }
        }

        if( gpGlobals->time < g_GoldPlayers[idx].flFuryEnd )
            spd = Q_max( spd, 360.0f );
        if( gpGlobals->time < g_GoldPlayers[idx].flLowGravEnd )
            grv = 0.45f;

        pPlayer->pev->maxspeed = spd;
        pPlayer->pev->gravity = grv;
    }
    else
    {
        pPlayer->pev->maxspeed = 270.0f;
        pPlayer->pev->gravity = 1.0f;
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

    // Brillo de equipo cuando cargas la bandera enemiga en CTF o tienes Furia Dorada
    if( idx >= 1 && idx <= 32 && !g_GoldPlayers[idx].bProtected )
    {
        if( mode == GOLD_MODE_CTF )
        {
            int enemyTeam = ( g_GoldPlayers[idx].iCTFTeam == 1 ) ? 2 : 1;
            if( g_pFlags[enemyTeam] && g_pFlags[enemyTeam]->m_iState == FLAG_CARRIED && (CBaseEntity *)g_pFlags[enemyTeam]->m_hCarrier == pPlayer )
            {
                pPlayer->pev->renderfx = kRenderFxGlowShell;
                pPlayer->pev->renderamt = 24;
                pPlayer->pev->rendercolor = ( enemyTeam == 1 ) ? Vector( 50, 145, 255 ) : Vector( 255, 200, 40 );
            }
            else if( pPlayer->pev->renderfx == kRenderFxGlowShell )
            {
                Gold_ClearGlow( pPlayer );
            }
        }
        else if( mode == GOLD_MODE_CLASSES )
        {
            if( gpGlobals->time < g_GoldPlayers[idx].flFuryEnd )
            {
                pPlayer->pev->renderfx = kRenderFxGlowShell;
                pPlayer->pev->renderamt = 20;
                pPlayer->pev->rendercolor = Vector( 255, 160, 20 );
            }
            else if( pPlayer->pev->renderfx == kRenderFxGlowShell )
            {
                Gold_ClearGlow( pPlayer );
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

    if( IsTeamplay() && pPlayer && pAttacker && pAttacker != pPlayer && pAttacker->IsPlayer() )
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
        return FALSE;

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
    if( mode == GOLD_MODE_GUNGAME || mode == GOLD_MODE_ZOMBIE || mode == GOLD_MODE_CLASSES )
        return GR_PLR_DROP_GUN_NO;
    return CHalfLifeMultiplay::DeadPlayerWeapons( pPlayer );
}

int CHalfLifeGold::DeadPlayerAmmo( CBasePlayer *pPlayer )
{
    int mode = Gold_GetMode();
    if( mode == GOLD_MODE_GUNGAME || mode == GOLD_MODE_ZOMBIE || mode == GOLD_MODE_CLASSES )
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

        if( mode == GOLD_MODE_CTF )
        {
            for( int t = 1; t <= 2; t++ )
            {
                if( g_pFlags[t] && g_pFlags[t]->m_iState == FLAG_CARRIED && (CBaseEntity *)g_pFlags[t]->m_hCarrier == pVictim )
                {
                    g_pFlags[t]->DropAt( pVictim->pev->origin );
                    UTIL_ClientPrintAll( HUD_PRINTTALK, UTIL_VarArgs( "[CTF] %s dejo caer la bandera %s!\n",
                        STRING( pVictim->pev->netname ), ( t == 1 ) ? "AZUL" : "DORADA" ) );
                }
            }
        }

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
                if( mode == GOLD_MODE_CLASSES && peKiller->IsAlive() )
                    peKiller->pev->health = Q_min( peKiller->pev->health + 25.0f, peKiller->pev->max_health );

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
