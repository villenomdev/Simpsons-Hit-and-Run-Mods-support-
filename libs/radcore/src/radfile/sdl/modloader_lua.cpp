#include "modloader_lua.hpp"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

#include <fnmatch.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <vector>
#include <fstream>

#if defined(RAD_ANDROID)
#include <android/log.h>
// Implemented in sdldrive.cpp: forwards to the gamelog hook as well as
// logcat, so Lua handler errors are visible in gamelog.txt.
extern "C" void RadSdlDrive_LogModMessage( const char* fmt, ... );
#define MOD_LOGI(...) RadSdlDrive_LogModMessage(__VA_ARGS__)
#define MOD_LOGE(...) RadSdlDrive_LogModMessage(__VA_ARGS__)
#else
#define MOD_LOGI(...) printf(__VA_ARGS__)
#define MOD_LOGE(...) fprintf(stderr, __VA_ARGS__)
#endif

// Per-invocation execution state
static std::string s_CurrentOutput;
static std::string s_CurrentVirtualPath;
static std::string s_CurrentRedirection;

//------------------------------------------------------------------------------
// Lua Host Callbacks
//------------------------------------------------------------------------------

static int Lua_Output( lua_State* L )
{
    // Lucas Launcher semantics: Output writes only its first argument,
    // exact bytes, text or binary, with nothing appended. Extra return
    // values must be ignored: the common handler pattern
    //   Output(string.gsub(ReadFile(...), "A", "B"))
    // passes (bytes, substitutionCount), and appending the count corrupts
    // a generated binary file (e.g. a Scrooby .p3d gets a trailing "1").
    if( lua_gettop( L ) >= 1 )
    {
        size_t len = 0;
        const char* s = lua_tolstring( L, 1, &len );
        if( s != NULL && len > 0 )
        {
            s_CurrentOutput.append( s, len );
        }
    }
    return 0;
}

static int Lua_GetPath( lua_State* L )
{
    lua_pushstring( L, s_CurrentVirtualPath.c_str() );
    return 1;
}

static int Lua_GetModPath( lua_State* L )
{
    lua_pushstring( L, ModLoaderLua::GetInstance().GetActiveModPath().c_str() );
    return 1;
}

static int Lua_GetModName( lua_State* L )
{
    lua_pushstring( L, ModLoaderLua::GetInstance().GetActiveModName().c_str() );
    return 1;
}

static int Lua_GetSetting( lua_State* L )
{
    const char* name = luaL_checkstring( L, 1 );
    ModSetting setting;
    if( ModLoaderLua::GetInstance().GetSetting( name, setting ) )
    {
        if( strcasecmp( setting.type.c_str(), "TickBox" ) == 0 )
        {
            bool val = ( setting.currentValue == "1" || strcasecmp( setting.currentValue.c_str(), "true" ) == 0 );
            lua_pushboolean( L, val ? 1 : 0 );
            return 1;
        }
        else
        {
            // MultipleChoice values are option indices and Number values
            // are numeric; scripts compare them numerically
            // (Settings.HudSpacing == 1), which is always false against a
            // Lua string. Return a Lua number whenever the whole value
            // parses as one, a string otherwise.
            const char* text = setting.currentValue.c_str();
            char* end = NULL;
            double val = strtod( text, &end );
            if( end != text && end != NULL && *end == '\0' )
            {
                // Integral values must be Lua integers, not floats:
                // scripts concatenate them into generated files
                // ("PAUSE_DIFF_M" .. Settings.Difficulty), and a float
                // 2.0 stringifies as "2.0", growing a binary .p3d by
                // two bytes and invalidating it. The launcher's Lua
                // has no integer/float distinction; integer is the
                // faithful equivalent for whole-number settings.
                if( val == (double)(long long)val )
                {
                    MOD_LOGI( "[ModLoaderLua] GetSetting '%s' type=%s -> integer %lld",
                              name, setting.type.c_str(), (long long)val );
                    lua_pushinteger( L, (lua_Integer)val );
                }
                else
                {
                    MOD_LOGI( "[ModLoaderLua] GetSetting '%s' type=%s -> number %g",
                              name, setting.type.c_str(), val );
                    lua_pushnumber( L, val );
                }
            }
            else
            {
                MOD_LOGI( "[ModLoaderLua] GetSetting '%s' type=%s -> string '%s'",
                          name, setting.type.c_str(), text );
                lua_pushstring( L, text );
            }
            return 1;
        }
    }
    lua_pushnil( L );
    return 1;
}

static int Lua_GetSettings( lua_State* L )
{
    lua_newtable( L );
    return 1;
}

static int Lua_Exists( lua_State* L )
{
    const char* path = luaL_checkstring( L, 1 );
    bool checkFile = lua_isboolean( L, 2 ) ? ( lua_toboolean( L, 2 ) != 0 ) : true;
    bool checkDir = lua_isboolean( L, 3 ) ? ( lua_toboolean( L, 3 ) != 0 ) : false;

    std::string fullPath = ModLoaderLua::GetInstance().ResolveGameDataPath( path );
    struct stat st;
    if( stat( fullPath.c_str(), &st ) == 0 )
    {
        bool isDir = S_ISDIR( st.st_mode );
        bool isReg = S_ISREG( st.st_mode );
        if( checkFile && !checkDir )
        {
            lua_pushboolean( L, isReg ? 1 : 0 );
        }
        else if( checkDir && !checkFile )
        {
            lua_pushboolean( L, isDir ? 1 : 0 );
        }
        else
        {
            lua_pushboolean( L, 1 );
        }
    }
    else
    {
        lua_pushboolean( L, 0 );
    }
    return 1;
}

static int Lua_SetConditionalParameter( lua_State* L )
{
    return 0;
}

static int Lua_GetMainMod( lua_State* L )
{
    lua_pushstring( L, ModLoaderLua::GetInstance().GetMainModName().c_str() );
    return 1;
}

static int Lua_GetModTitle( lua_State* L )
{
    const std::string& title = ModLoaderLua::GetInstance().GetModTitle();
    lua_pushstring( L, !title.empty() ? title.c_str() : ModLoaderLua::GetInstance().GetActiveModName().c_str() );
    return 1;
}

static int Lua_GetModVersion( lua_State* L )
{
    const std::string& ver = ModLoaderLua::GetInstance().GetModVersion();
    lua_pushstring( L, !ver.empty() ? ver.c_str() : "1.0.0" );
    return 1;
}

static int Lua_DirectoryRecursiveCreate( lua_State* L )
{
    const char* dir = luaL_checkstring( L, 1 );
    if( dir != NULL )
    {
        std::string fullDir = ModLoaderLua::GetInstance().ResolveGameDataPath( dir );
        ModLoaderLua::GetInstance().EnsureDirectoryExists( fullDir );
    }
    lua_pushboolean( L, 1 );
    return 1;
}

static int Lua_GetTime( lua_State* L )
{
    lua_pushnumber( L, (double)time( NULL ) );
    return 1;
}

static int Lua_GetLauncherVersion( lua_State* L )
{
    lua_pushstring( L, "1.26" );
    return 1;
}

static int Lua_IsTesting( lua_State* L )
{
    lua_pushboolean( L, 0 );
    return 1;
}

static int Lua_Pause( lua_State* L )
{
    return 0;
}

static int Lua_IsHackLoaded( lua_State* L )
{
    const char* name = luaL_optstring( L, 1, "" );
    lua_pushboolean( L, ModLoaderLua::GetInstance().IsHackRequired( name ) ? 1 : 0 );
    return 1;
}

static int Lua_IsModEnabled( lua_State* L )
{
    const char* name = luaL_checkstring( L, 1 );
    bool enabled = ModLoaderLua::GetInstance().IsModEnabled( name );
    lua_pushboolean( L, enabled ? 1 : 0 );
    return 1;
}

static int Lua_GetEnabledMods( lua_State* L )
{
    if( lua_isfunction( L, 1 ) )
    {
        for( int i = 0; i < ModLoaderLua::GetInstance().GetEnabledModCount(); ++i )
        {
            lua_pushvalue( L, 1 );
            lua_pushstring( L, ModLoaderLua::GetInstance().GetEnabledModName( i ).c_str() );
            if( lua_pcall( L, 1, 0, 0 ) != LUA_OK ) lua_pop( L, 1 );
        }
    }
    return 0;
}

static int Lua_IsLegacyOutput( lua_State* L )
{
    // Output is exact-byte concatenation (see Lua_Output), never legacy.
    lua_pushboolean( L, 0 );
    return 1;
}

static int Lua_Redirect( lua_State* L )
{
    const char* p = luaL_checkstring( L, 1 );
    if( p != NULL )
    {
        s_CurrentRedirection = p;
    }
    return 0;
}

static int Lua_Confirm( lua_State* L )
{
    lua_pushboolean( L, 1 );
    return 1;
}

static int Lua_Alert( lua_State* L )
{
    const char* msg = luaL_optstring( L, 1, "" );
    MOD_LOGI("[Lua Alert] %s", msg);
    return 0;
}

static int Lua_ReadFile( lua_State* L )
{
    const char* path = luaL_checkstring( L, 1 );
    std::string fullPath = ModLoaderLua::GetInstance().ResolveGameDataPath( path );
    FILE* f = fopen( fullPath.c_str(), "rb" );
    if( f == NULL )
    {
        lua_pushnil( L );
        return 1;
    }
    fseek( f, 0, SEEK_END );
    long sz = ftell( f );
    fseek( f, 0, SEEK_SET );
    if( sz < 0 )
    {
        fclose( f );
        lua_pushnil( L );
        return 1;
    }
    std::vector<char> buf( sz );
    if( sz > 0 )
    {
        fread( buf.data(), 1, sz, f );
    }
    fclose( f );
    lua_pushlstring( L, buf.data(), sz );
    return 1;
}

static int Lua_ReadFileOffset( lua_State* L )
{
    const char* path = luaL_checkstring( L, 1 );
    long offset = (long)luaL_checknumber( L, 2 );
    long length = (long)luaL_checknumber( L, 3 );
    std::string fullPath = ModLoaderLua::GetInstance().ResolveGameDataPath( path );
    FILE* f = fopen( fullPath.c_str(), "rb" );
    if( f == NULL )
    {
        lua_pushnil( L );
        return 1;
    }
    fseek( f, offset, SEEK_SET );
    std::vector<char> buf( length > 0 ? length : 0 );
    size_t rd = 0;
    if( length > 0 )
    {
        rd = fread( buf.data(), 1, length, f );
    }
    fclose( f );
    lua_pushlstring( L, buf.data(), rd );
    return 1;
}

static int Lua_WriteFile( lua_State* L )
{
    const char* path = luaL_checkstring( L, 1 );
    size_t len = 0;
    const char* data = luaL_checklstring( L, 2, &len );
    FILE* f = fopen( path, "wb" );
    if( f != NULL )
    {
        if( len > 0 ) fwrite( data, 1, len, f );
        fclose( f );
        lua_pushboolean( L, 1 );
    }
    else
    {
        lua_pushboolean( L, 0 );
    }
    return 1;
}

static int Lua_PathExists( lua_State* L )
{
    const char* path = luaL_checkstring( L, 1 );
    std::string fullPath = ModLoaderLua::GetInstance().ResolveGameDataPath( path );
    lua_pushboolean( L, ( access( fullPath.c_str(), F_OK ) == 0 ) ? 1 : 0 );
    return 1;
}

static int Lua_DirectoryGetEntries( lua_State* L )
{
    const char* dir = luaL_checkstring( L, 1 );
    if( !lua_isfunction( L, 2 ) )
    {
        return 0;
    }
    std::string fullDir = ModLoaderLua::GetInstance().ResolveGameDataPath( dir );
    DIR* d = opendir( fullDir.c_str() );
    if( d == NULL )
    {
        return 0;
    }
    struct dirent* ent;
    while( ( ent = readdir( d ) ) != NULL )
    {
        if( strcmp( ent->d_name, "." ) == 0 || strcmp( ent->d_name, ".." ) == 0 )
        {
            continue;
        }
        lua_pushvalue( L, 2 );
        lua_pushstring( L, ent->d_name );
        lua_pushboolean( L, ( ent->d_type == DT_DIR ) ? 1 : 0 );
        if( lua_pcall( L, 2, 1, 0 ) == LUA_OK )
        {
            int cont = lua_toboolean( L, -1 );
            lua_pop( L, 1 );
            if( !cont )
            {
                break;
            }
        }
        else
        {
            lua_pop( L, 1 );
            break;
        }
    }
    closedir( d );
    return 0;
}

static int Lua_GetFileName( lua_State* L )
{
    const char* p = luaL_checkstring( L, 1 );
    std::string s( p );
    size_t pos = s.find_last_of( "/\\" );
    if( pos != std::string::npos ) s = s.substr( pos + 1 );
    lua_pushstring( L, s.c_str() );
    return 1;
}

static int Lua_GetPathParent( lua_State* L )
{
    const char* p = luaL_checkstring( L, 1 );
    std::string s( p );
    size_t pos = s.find_last_of( "/\\" );
    if( pos != std::string::npos ) s = s.substr( 0, pos );
    else s = "";
    lua_pushstring( L, s.c_str() );
    return 1;
}

static int Lua_GetFileExtension( lua_State* L )
{
    const char* p = luaL_checkstring( L, 1 );
    std::string s( p );
    size_t pos = s.find_last_of( '.' );
    if( pos != std::string::npos ) s = s.substr( pos + 1 );
    else s = "";
    lua_pushstring( L, s.c_str() );
    return 1;
}

static int Lua_RemoveFileExtension( lua_State* L )
{
    const char* p = luaL_checkstring( L, 1 );
    std::string s( p );
    size_t pos = s.find_last_of( '.' );
    if( pos != std::string::npos ) s = s.substr( 0, pos );
    lua_pushstring( L, s.c_str() );
    return 1;
}

static int Lua_FixSlashes( lua_State* L )
{
    const char* p = luaL_checkstring( L, 1 );
    std::string s( p );
    for( size_t i = 0; i < s.size(); i++ )
    {
        if( s[i] == '\\' ) s[i] = '/';
    }
    lua_pushstring( L, s.c_str() );
    return 1;
}

static int Lua_ComparePaths( lua_State* L )
{
    const char* a = luaL_checkstring( L, 1 );
    const char* b = luaL_checkstring( L, 2 );
    lua_pushboolean( L, ( strcasecmp( a, b ) == 0 ) ? 1 : 0 );
    return 1;
}

static int Lua_WildcardMatch( lua_State* L )
{
    const char* pat = luaL_checkstring( L, 1 );
    const char* str = luaL_checkstring( L, 2 );
    lua_pushboolean( L, ( fnmatch( pat, str, FNM_CASEFOLD ) == 0 ) ? 1 : 0 );
    return 1;
}

//------------------------------------------------------------------------------
// ModLoaderLua Class Implementation
//------------------------------------------------------------------------------

ModLoaderLua& ModLoaderLua::GetInstance()
{
    static ModLoaderLua s_instance;
    return s_instance;
}

ModLoaderLua::ModLoaderLua()
    : m_pLuaState( NULL )
    , m_initialized( false )
    , m_currentSlot( -1 )
{
}

ModLoaderLua::~ModLoaderLua()
{
    CloseLuaState();
}

void ModLoaderLua::CloseLuaState()
{
    if( m_pLuaState != NULL )
    {
        lua_close( (lua_State*)m_pLuaState );
        m_pLuaState = NULL;
    }
    m_initialized = false;
}

void ModLoaderLua::Reset()
{
    CloseLuaState();
    m_rules.clear();
    m_contexts[0] = ModLuaContext();
    m_contexts[1] = ModLuaContext();
    m_currentSlot = -1;
    m_gameDirPath.clear();
    m_cacheDir.clear();
}

const ModLuaContext* ModLoaderLua::CurrentContext() const
{
    if( m_currentSlot >= 0 && m_currentSlot < 2 && !m_contexts[m_currentSlot].name.empty() )
        return &m_contexts[m_currentSlot];
    return MainContext();
}

const ModLuaContext* ModLoaderLua::MainContext() const
{
    for( int slot = 0; slot < 2; ++slot )
        if( m_contexts[slot].isMain && !m_contexts[slot].name.empty() ) return &m_contexts[slot];
    for( int slot = 0; slot < 2; ++slot )
        if( !m_contexts[slot].name.empty() ) return &m_contexts[slot];
    return NULL;
}

const std::string& ModLoaderLua::GetActiveModPath() const
{
    static const std::string empty;
    const ModLuaContext* c = CurrentContext();
    return c ? c->path : empty;
}
const std::string& ModLoaderLua::GetActiveModName() const
{
    static const std::string empty;
    const ModLuaContext* c = CurrentContext();
    return c ? c->name : empty;
}
const std::string& ModLoaderLua::GetModTitle() const
{
    static const std::string empty;
    const ModLuaContext* c = CurrentContext();
    return c ? c->title : empty;
}
const std::string& ModLoaderLua::GetModVersion() const
{
    static const std::string empty;
    const ModLuaContext* c = CurrentContext();
    return c ? c->version : empty;
}
const std::string& ModLoaderLua::GetMainModName() const
{
    static const std::string empty;
    const ModLuaContext* c = MainContext();
    if( c == NULL ) return empty;
    return c->internalName.empty() ? c->name : c->internalName;
}
bool ModLoaderLua::IsModEnabled( const char* name ) const
{
    if( name == NULL ) return false;
    for( int slot = 0; slot < 2; ++slot )
    {
        const ModLuaContext& c = m_contexts[slot];
        if( c.name.empty() ) continue;
        if( strcasecmp( name, c.name.c_str() ) == 0 ||
            (!c.title.empty() && strcasecmp( name, c.title.c_str() ) == 0) ||
            (!c.internalName.empty() && strcasecmp( name, c.internalName.c_str() ) == 0) )
            return true;
    }
    return false;
}
int ModLoaderLua::GetEnabledModCount() const
{
    int n = 0;
    for( int slot = 0; slot < 2; ++slot ) if( !m_contexts[slot].name.empty() ) ++n;
    return n;
}
const std::string& ModLoaderLua::GetEnabledModName( int index ) const
{
    static const std::string empty;
    for( int slot = 0; slot < 2; ++slot )
    {
        if( m_contexts[slot].name.empty() ) continue;
        if( index == 0 ) return m_contexts[slot].name;
        --index;
    }
    return empty;
}

bool ModLoaderLua::GetSetting( const std::string& name, ModSetting& outSetting ) const
{
    // A running script only sees its own mod's settings; outside
    // script execution the overlay wins, like file resolution.
    int order[2] = { m_currentSlot, 1 - m_currentSlot };
    int count = 1;
    if( m_currentSlot < 0 ) { order[0] = 1; order[1] = 0; count = 2; }
    for( int k = 0; k < count; ++k )
    {
        const std::map<std::string, ModSetting>& settings = m_contexts[order[k]].settings;
        for( auto it = settings.begin(); it != settings.end(); ++it )
        {
            if( strcasecmp( it->first.c_str(), name.c_str() ) == 0 )
            {
                outSetting = it->second;
                return true;
            }
        }
    }
    return false;
}

void ModLoaderLua::ParseMetaIni( int slot, const std::string& metaPath )
{
    std::ifstream file( metaPath.c_str() );
    if( !file.is_open() ) return;

    std::string line;
    std::string currentSection;
    std::map<std::string, std::string> currentSectionKeys;

    auto finishSection = [this, slot, &currentSection, &currentSectionKeys]()
    {
        if( strcasecmp( currentSection.c_str(), "Setting" ) == 0 )
        {
            if( currentSectionKeys.find( "Name" ) != currentSectionKeys.end() )
            {
                ModSetting s;
                s.name = currentSectionKeys["Name"];
                s.type = currentSectionKeys["Type"];
                if( currentSectionKeys.find( "Default" ) != currentSectionKeys.end() )
                {
                    s.defaultValue = currentSectionKeys["Default"];
                }
                else
                {
                    s.defaultValue = ( strcasecmp( s.type.c_str(), "TickBox" ) == 0 ) ? "0" : "";
                }
                s.currentValue = s.defaultValue;
                m_contexts[slot].settings[s.name] = s;
                MOD_LOGI("[ModLoaderLua] Setting '%s' (type: %s, default: %s)",
                         s.name.c_str(), s.type.c_str(), s.defaultValue.c_str());
            }
        }
        else if( strcasecmp( currentSection.c_str(), "FirstPersonCamera" ) == 0 )
        {
            FirstPersonCameraConfig& cfg = m_contexts[slot].firstPersonCamera;
            cfg.enabled = true;
            for( auto it = currentSectionKeys.begin(); it != currentSectionKeys.end(); ++it )
            {
                const std::string& k = it->first;
                const std::string& v = it->second;
                bool truthy = ( v == "1" || strcasecmp( v.c_str(), "true" ) == 0 );
                if( strcasecmp( k.c_str(), "Enabled" ) == 0 ) cfg.enabled = truthy;
                else if( strcasecmp( k.c_str(), "StartInFirstPerson" ) == 0 ) cfg.startInFirstPerson = truthy;
                else if( strcasecmp( k.c_str(), "FOV" ) == 0 ) cfg.fovDegrees = (float)atof( v.c_str() );
                else if( strcasecmp( k.c_str(), "CarFOV" ) == 0 ) cfg.carFovDegrees = (float)atof( v.c_str() );
                else if( strcasecmp( k.c_str(), "EyeOffset" ) == 0 ) cfg.eyeOffset = (float)atof( v.c_str() );
                else if( strcasecmp( k.c_str(), "EyeAhead" ) == 0 ) cfg.eyeAhead = (float)atof( v.c_str() );
                else if( strcasecmp( k.c_str(), "HideCharacter" ) == 0 ) cfg.hideCharacter = truthy;
                else if( strcasecmp( k.c_str(), "CarLookReturn" ) == 0 ) cfg.carLookReturn = (float)atof( v.c_str() );
            }
            if( cfg.fovDegrees < 0.0f ) cfg.fovDegrees = 0.0f;
            if( cfg.fovDegrees > 120.0f ) cfg.fovDegrees = 120.0f;
            if( cfg.carFovDegrees < 0.0f ) cfg.carFovDegrees = 0.0f;
            if( cfg.carFovDegrees > 120.0f ) cfg.carFovDegrees = 120.0f;
            MOD_LOGI("[ModLoaderLua] FirstPersonCamera declared by slot %d: enabled=%d start=%d fov=%.1f carFov=%.1f",
                     slot + 1, cfg.enabled ? 1 : 0, cfg.startInFirstPerson ? 1 : 0,
                     cfg.fovDegrees, cfg.carFovDegrees);
        }
        else if( strcasecmp( currentSection.c_str(), "Miscellaneous" ) == 0 )
        {
            if( currentSectionKeys.find( "Title" ) != currentSectionKeys.end() )
            {
                m_contexts[slot].title = currentSectionKeys["Title"];
            }
            if( currentSectionKeys.find( "Version" ) != currentSectionKeys.end() )
            {
                m_contexts[slot].version = currentSectionKeys["Version"];
            }
            if( currentSectionKeys.find( "InternalName" ) != currentSectionKeys.end() )
            {
                m_contexts[slot].internalName = currentSectionKeys["InternalName"];
            }
            if( currentSectionKeys.find( "Main" ) != currentSectionKeys.end() )
            {
                const std::string& v = currentSectionKeys["Main"];
                m_contexts[slot].isMain = ( v == "1" || strcasecmp( v.c_str(), "true" ) == 0 );
            }
        }
        currentSectionKeys.clear();
    };

    while( std::getline( file, line ) )
    {
        size_t f = line.find_first_not_of( " \t\r\n" );
        if( f == std::string::npos ) continue;
        size_t l = line.find_last_not_of( " \t\r\n" );
        std::string trimmed = line.substr( f, l - f + 1 );
        if( trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#' ) continue;

        if( trimmed.front() == '[' && trimmed.back() == ']' )
        {
            finishSection();
            currentSection = trimmed.substr( 1, trimmed.size() - 2 );
        }
        else
        {
            size_t eq = trimmed.find( '=' );
            if( eq != std::string::npos )
            {
                std::string k = trimmed.substr( 0, eq );
                std::string v = trimmed.substr( eq + 1 );
                size_t kf = k.find_first_not_of( " \t\r\n" );
                size_t kl = k.find_last_not_of( " \t\r\n" );
                if( kf != std::string::npos ) k = k.substr( kf, kl - kf + 1 );
                size_t vf = v.find_first_not_of( " \t\r\n" );
                size_t vl = v.find_last_not_of( " \t\r\n" );
                if( vf != std::string::npos ) v = v.substr( vf, vl - vf + 1 );
                currentSectionKeys[k] = v;
                // RequiredHack repeats, so the section map above would
                // keep only the last one; collect every occurrence.
                if( strcasecmp( k.c_str(), "RequiredHack" ) == 0 )
                {
                    m_contexts[slot].requiredHacks.push_back( v );
                    if( strcasecmp( v.c_str(), "FirstPersonCameraSupport" ) == 0 )
                    {
                        m_contexts[slot].firstPersonCamera.enabled = true;
                    }
                    MOD_LOGI( "[ModLoaderLua] RequiredHack '%s'", v.c_str() );
                }
            }
        }
    }
    finishSection();
}

void ModLoaderLua::AddPathHandler( const std::string& pattern, const std::string& scriptPath )
{
    AddPathHandlerForSlot( 0, pattern, scriptPath );
}

void ModLoaderLua::AddPathHandlerForSlot( int slot, const std::string& pattern, const std::string& scriptPath )
{
    std::string normPattern;
    normPattern.reserve( pattern.size() );
    for( size_t i = 0; i < pattern.size(); ++i )
    {
        char c = pattern[i];
        if( c == '\\' ) c = '/';
        if( c == '/' && !normPattern.empty() && normPattern.back() == '/' ) continue;
        normPattern.push_back( c );
    }
    while( !normPattern.empty() && ( normPattern.front() == '/' || normPattern.front() == '.' ) )
    {
        normPattern.erase( 0, 1 );
    }
    while( !normPattern.empty() && normPattern.back() == '/' )
    {
        normPattern.pop_back();
    }

    std::string normScript;
    normScript.reserve( scriptPath.size() );
    for( size_t i = 0; i < scriptPath.size(); ++i )
    {
        char c = scriptPath[i];
        if( c == '\\' ) c = '/';
        if( c == '/' && !normScript.empty() && normScript.back() == '/' ) continue;
        normScript.push_back( c );
    }
    while( !normScript.empty() && ( normScript.front() == '/' || normScript.front() == '.' ) )
    {
        normScript.erase( 0, 1 );
    }
    while( !normScript.empty() && normScript.back() == '/' )
    {
        normScript.pop_back();
    }

    ModPathHandlerRule rule;
    rule.pattern = normPattern;
    rule.scriptPath = normScript;
    rule.ownerSlot = ( slot == 1 ) ? 1 : 0;
    m_rules.push_back( rule );
    MOD_LOGI("[ModLoaderLua] Registered PathHandler mod %d: '%s' -> '%s'", rule.ownerSlot + 1, normPattern.c_str(), normScript.c_str());
}

void ModLoaderLua::ClearPathHandlers()
{
    m_rules.clear();
}

bool ModLoaderLua::EnsureDirectoryExists( const std::string& path )
{
    if( path.empty() ) return false;
    std::string current;
    for( size_t i = 0; i < path.size(); i++ )
    {
        if( path[i] == '/' || path[i] == '\\' )
        {
            if( !current.empty() )
            {
                mkdir( current.c_str(), 0777 );
            }
        }
        current.push_back( path[i] );
    }
    mkdir( current.c_str(), 0777 );
    return true;
}

bool ModLoaderLua::InitLuaState()
{
    if( m_pLuaState != NULL )
    {
        return true;
    }

    lua_State* L = luaL_newstate();
    if( L == NULL )
    {
        MOD_LOGE("[ModLoaderLua] Failed to create Lua state!");
        return false;
    }
    luaL_openlibs( L );

    // Register all Lucas Mod Launcher global functions
    lua_register( L, "Output", Lua_Output );
    lua_register( L, "GetPath", Lua_GetPath );
    lua_register( L, "GetModPath", Lua_GetModPath );
    lua_register( L, "GetModName", Lua_GetModName );
    lua_register( L, "GetSetting", Lua_GetSetting );
    lua_register( L, "GetSettings", Lua_GetSettings );
    lua_register( L, "IsHackLoaded", Lua_IsHackLoaded );
    lua_register( L, "IsModEnabled", Lua_IsModEnabled );
    lua_register( L, "GetEnabledMods", Lua_GetEnabledMods );
    lua_register( L, "Redirect", Lua_Redirect );
    lua_register( L, "IsLegacyOutput", Lua_IsLegacyOutput );
    lua_register( L, "Confirm", Lua_Confirm );
    lua_register( L, "Alert", Lua_Alert );
    lua_register( L, "ReadFile", Lua_ReadFile );
    lua_register( L, "ReadFileOffset", Lua_ReadFileOffset );
    lua_register( L, "WriteFile", Lua_WriteFile );
    lua_register( L, "PathExists", Lua_PathExists );
    lua_register( L, "Exists", Lua_Exists );
    lua_register( L, "SetConditionalParameter", Lua_SetConditionalParameter );
    lua_register( L, "GetMainMod", Lua_GetMainMod );
    lua_register( L, "GetModTitle", Lua_GetModTitle );
    lua_register( L, "GetModVersion", Lua_GetModVersion );
    lua_register( L, "DirectoryRecursiveCreate", Lua_DirectoryRecursiveCreate );
    lua_register( L, "GetTime", Lua_GetTime );
    lua_register( L, "GetLauncherVersion", Lua_GetLauncherVersion );
    lua_register( L, "IsTesting", Lua_IsTesting );
    lua_register( L, "Pause", Lua_Pause );
    lua_register( L, "DirectoryGetEntries", Lua_DirectoryGetEntries );
    lua_register( L, "GetFileName", Lua_GetFileName );
    lua_register( L, "GetPathParent", Lua_GetPathParent );
    lua_register( L, "GetFileExtension", Lua_GetFileExtension );
    lua_register( L, "RemoveFileExtension", Lua_RemoveFileExtension );
    lua_register( L, "FixSlashes", Lua_FixSlashes );
    lua_register( L, "ComparePaths", Lua_ComparePaths );
    lua_register( L, "WildcardMatch", Lua_WildcardMatch );

    m_pLuaState = L;

    // Run each mod's CustomFiles.lua low->high in the shared state,
    // with owner context set so GetModPath/GetSetting answer per mod.
    for( int slot = 0; slot < 2; ++slot )
    {
        const ModLuaContext& ctx = m_contexts[slot];
        if( ctx.name.empty() || ctx.path.empty() ) continue;
        std::string cfLua = ctx.path + "/CustomFiles.lua";
        if( access( cfLua.c_str(), R_OK ) != 0 ) cfLua = ctx.path + "/CustomFiles/CustomFiles.lua";
        if( access( cfLua.c_str(), R_OK ) != 0 ) cfLua = ctx.path + "/" + ctx.name + "/CustomFiles.lua";
        if( access( cfLua.c_str(), R_OK ) == 0 )
        {
            MOD_LOGI("[ModLoaderLua] Executing CustomFiles.lua mod %d '%s': '%s'", slot + 1, ctx.name.c_str(), cfLua.c_str());
            m_currentSlot = slot;
            int res = luaL_dofile( L, cfLua.c_str() );
            m_currentSlot = -1;
            if( res != LUA_OK )
            {
                const char* err = lua_tostring( L, -1 );
                MOD_LOGE("[ModLoaderLua] CustomFiles.lua error mod '%s': %s", ctx.name.c_str(), err ? err : "unknown");
                lua_pop( L, 1 );
            }
        }
    }

    return true;
}

void ModLoaderLua::SetupContext( int slot, const char* dir, const char* name )
{
    ModLuaContext& ctx = m_contexts[slot];
    ctx = ModLuaContext();
    if( name == NULL || name[0] == '\0' || strcasecmp( name, "None" ) == 0 ) return;
    ctx.name = name;
    std::string modsDir = dir ? dir : "";
    char testPath[1024];
    snprintf( testPath, sizeof(testPath), "%s/CustomFiles", modsDir.c_str() );
    char testMeta[1024];
    snprintf( testMeta, sizeof(testMeta), "%s/Meta.ini", modsDir.c_str() );
    char testLua[1024];
    snprintf( testLua, sizeof(testLua), "%s/CustomFiles.lua", modsDir.c_str() );
    if( access( testPath, F_OK ) == 0 || access( testMeta, F_OK ) == 0 || access( testLua, F_OK ) == 0 )
    {
        ctx.path = modsDir;
    }
    else if( modsDir.size() >= ctx.name.size() &&
             strcasecmp( modsDir.substr( modsDir.size() - ctx.name.size() ).c_str(), ctx.name.c_str() ) == 0 )
    {
        ctx.path = modsDir;
    }
    else
    {
        ctx.path = modsDir + "/" + ctx.name;
    }
    MOD_LOGI("[ModLoaderLua] Initialized mod %d '%s' at '%s'", slot + 1, ctx.name.c_str(), ctx.path.c_str());
    std::string metaPath = ctx.path + "/Meta.ini";
    if( access( metaPath.c_str(), R_OK ) != 0 ) metaPath = ctx.path + "/" + ctx.name + "/Meta.ini";
    if( access( metaPath.c_str(), R_OK ) == 0 ) ParseMetaIni( slot, metaPath );

    bool needsEncryption = false;
    for( size_t i = 0; i < ctx.requiredHacks.size(); ++i )
        if( strcasecmp( ctx.requiredHacks[i].c_str(), "EncryptionSupport" ) == 0 ) needsEncryption = true;
    struct stat data1Stat;
    if( needsEncryption &&
        stat( (ctx.path + "/Data1").c_str(), &data1Stat ) == 0 &&
        S_ISREG( data1Stat.st_mode ) )
    {
        // Defense in depth for any direct drive/config path that
        // bypasses ModManager: ModManager normally rejects the mod,
        // clears and persists its slot, and shows the single popup
        // before this code is reached. Never keep an encrypted
        // context alive here, and do not show a second popup.
        MOD_LOGE( "[ModLoaderLua] Refusing encrypted mod '%s' in slot %d: EncryptionSupport is not implemented and its files are inside Data1/Data2.",
                  ctx.name.c_str(), slot + 1 );
        ctx = ModLuaContext();
        return;
    }
}

void ModLoaderLua::InitializeMods( const char* dir1, const char* name1,
                                   const char* dir2, const char* name2,
                                   const char* gameDir )
{
    Reset();
    if( gameDir != NULL ) m_gameDirPath = gameDir;
    m_cacheDir = "/storage/emulated/0/Simpsons Hit and Run/files/.mod_cache";
    EnsureDirectoryExists( m_cacheDir );
    SetupContext( 0, dir1, name1 );
    SetupContext( 1, dir2, name2 );
    if( m_contexts[0].isMain && m_contexts[1].isMain )
    {
        MOD_LOGE("[ModLoaderLua] WARNING: both active mods declare Main=1 ('%s' and '%s'); campaigns and saves will conflict. Pair a main mod with a non-main companion instead.",
                 m_contexts[0].name.c_str(), m_contexts[1].name.c_str());
    }
    InitLuaState();
    m_initialized = true;
}

void ModLoaderLua::Initialize( const char* modsDir, const char* activeMod, const char* gameDir )
{
    InitializeMods( modsDir, activeMod, NULL, NULL, gameDir );
}

std::string ModLoaderLua::ResolveGameDataPath( const std::string& path )
{
    std::string clean;
    clean.reserve( path.size() );
    for( size_t i = 0; i < path.size(); ++i )
    {
        char c = path[i];
        if( c == '\\' ) c = '/';
        if( c == '/' && !clean.empty() && clean.back() == '/' ) continue;
        clean.push_back( c );
    }
    while( !clean.empty() && ( clean.front() == '/' || clean.front() == '.' ) ) clean.erase( 0, 1 );
    if( clean.rfind( "GameData/", 0 ) == 0 ) clean = clean.substr( 9 );

    // Merged virtual FS: overlay (slot 2) wins, then base, then game.
    // A running handler reads its own mod first, so a base handler is
    // not silently fed the overlay's same-path file.
    static const char* kSubDirs[] = { "/CustomFiles/", "/AdditionalFiles/", "/Resources/", "/" };
    std::string firstCandidate;
    int order[2] = { 1, 0 };
    if( m_currentSlot >= 0 ) { order[0] = m_currentSlot; order[1] = 1 - m_currentSlot; }
    for( int k = 0; k < 2; ++k )
    {
        int slot = order[k];
        const ModLuaContext& ctx = m_contexts[slot];
        if( ctx.path.empty() ) continue;
        for( size_t d = 0; d < 4; ++d )
        {
            std::string candidate = ctx.path + kSubDirs[d] + clean;
            if( firstCandidate.empty() ) firstCandidate = candidate;
            if( access( candidate.c_str(), F_OK ) == 0 ) return candidate;
        }
    }
    if( !m_gameDirPath.empty() )
    {
        std::string p4 = m_gameDirPath + "/" + clean;
        if( access( p4.c_str(), F_OK ) == 0 ) return p4;
    }
    const char* standardDirs[] = {
        "/storage/emulated/0/Simpsons Hit and Run/game",
        "/storage/emulated/0/Simpsons Hit and Run/files",
        "/storage/emulated/0/Simpsons Hit and Run"
    };
    for( size_t i = 0; i < 3; i++ )
    {
        std::string sp = std::string( standardDirs[i] ) + "/" + clean;
        if( access( sp.c_str(), F_OK ) == 0 ) return sp;
    }
    return firstCandidate.empty() ? clean : firstCandidate;
}

bool ModLoaderLua::MatchPattern( const char* pattern, const char* path )
{
    if( pattern == NULL || path == NULL ) return false;
    if( strcasecmp( pattern, path ) == 0 ) return true;
    return ( fnmatch( pattern, path, FNM_CASEFOLD ) == 0 );
}


namespace
{
    unsigned int ReadU32LE( const std::string& data, size_t offset )
    {
        const unsigned char* b = (const unsigned char*)data.data() + offset;
        return (unsigned int)b[0] | ((unsigned int)b[1] << 8) |
               ((unsigned int)b[2] << 16) | ((unsigned int)b[3] << 24);
    }

    // A Pure3D chunk is id/dataLength/chunkLength (12-byte header); child
    // chunks tile [start+dataLength, start+chunkLength) exactly.
    bool ValidateP3DChunk( const std::string& data, size_t start, size_t parentEnd, int depth )
    {
        if( depth > 32 || start + 12 > parentEnd || parentEnd > data.size() )
        {
            return false;
        }
        unsigned int dataLength = ReadU32LE( data, start + 4 );
        unsigned int chunkLength = ReadU32LE( data, start + 8 );
        if( dataLength < 12 || chunkLength < dataLength ||
            start + chunkLength > parentEnd )
        {
            return false;
        }
        size_t child = start + dataLength;
        size_t end = start + chunkLength;
        while( child < end )
        {
            if( child + 12 > end ||
                !ValidateP3DChunk( data, child, end, depth + 1 ) )
            {
                return false;
            }
            child += ReadU32LE( data, child + 8 );
        }
        return child == end;
    }

    // Only plain little-endian P3D is validated; compressed/big-endian
    // variants pass through untouched. Returns false only on structural
    // impossibility, so a corrupt generated file falls back to the
    // original game file instead of crashing the chunk loader.
    bool ValidateGeneratedP3D( const std::string& data )
    {
        if( data.size() < 12 )
        {
            return false;
        }
        unsigned int rootId = ReadU32LE( data, 0 );
        if( rootId != 0xFF443350u ) // Pure3D::DATA_FILE
        {
            return rootId == 0x5A443350u || rootId == 0x503344FFu ||
                   rootId == 0x5033445Au;
        }
        if( ReadU32LE( data, 8 ) != data.size() )
        {
            return false;
        }
        return ValidateP3DChunk( data, 0, data.size(), 0 );
    }

    bool HasP3DExtension( const std::string& path )
    {
        if( path.size() < 4 )
        {
            return false;
        }
        return strcasecmp( path.c_str() + path.size() - 4, ".p3d" ) == 0;
    }
}

bool ModLoaderLua::HandleFileRequest( const char* cleanFileName, std::string& outResolvedPath )
{
    // Overlay handlers first, then base (per-layer callers use
    // HandleFileRequestForSlot to interleave plain files correctly).
    return HandleFileRequestForSlot( 1, cleanFileName, outResolvedPath ) ||
           HandleFileRequestForSlot( 0, cleanFileName, outResolvedPath );
}

bool ModLoaderLua::HandleFileRequestForSlot( int slot, const char* cleanFileName, std::string& outResolvedPath )
{
    if( !m_initialized || cleanFileName == NULL || cleanFileName[0] == '\0' )
    {
        return false;
    }

    std::string normReq;
    normReq.reserve( strlen( cleanFileName ) );
    for( size_t i = 0; cleanFileName[i] != '\0'; ++i )
    {
        char c = cleanFileName[i];
        if( c == '\\' ) c = '/';
        if( c == '/' && !normReq.empty() && normReq.back() == '/' ) continue;
        normReq.push_back( c );
    }
    while( !normReq.empty() && ( normReq.front() == '/' || normReq.front() == '.' ) )
    {
        normReq.erase( 0, 1 );
    }
    while( !normReq.empty() && normReq.back() == '/' )
    {
        normReq.pop_back();
    }

    for( size_t i = 0; i < m_rules.size(); i++ )
    {
        const ModPathHandlerRule& rule = m_rules[i];
        if( rule.ownerSlot != slot ) continue;
        const ModLuaContext& owner = m_contexts[rule.ownerSlot];
        if( MatchPattern( rule.pattern.c_str(), normReq.c_str() ) )
        {
            MOD_LOGI("[ModLoaderLua] File '%s' matched PathHandler '%s' -> '%s'",
                     normReq.c_str(), rule.pattern.c_str(), rule.scriptPath.c_str());

            // Resolve full script path
            std::string scriptFile = owner.path + "/" + rule.scriptPath;
            if( access( scriptFile.c_str(), R_OK ) != 0 )
            {
                scriptFile = owner.path + "/CustomFiles/" + rule.scriptPath;
            }
            if( access( scriptFile.c_str(), R_OK ) != 0 )
            {
                scriptFile = owner.path + "/" + owner.name + "/" + rule.scriptPath;
            }

            if( access( scriptFile.c_str(), R_OK ) != 0 )
            {
                MOD_LOGE("[ModLoaderLua] Script not found: '%s'", scriptFile.c_str());
                continue;
            }

            InitLuaState();
            lua_State* L = (lua_State*)m_pLuaState;
            if( L == NULL ) return false;

            s_CurrentOutput.clear();
            s_CurrentVirtualPath = normReq;
            s_CurrentRedirection.clear();

            m_currentSlot = rule.ownerSlot;
            int status = luaL_dofile( L, scriptFile.c_str() );
            m_currentSlot = -1;
            if( status != LUA_OK )
            {
                const char* err = lua_tostring( L, -1 );
                MOD_LOGE("[ModLoaderLua] Execution error in '%s': %s", scriptFile.c_str(), err ? err : "unknown");
                lua_pop( L, 1 );
                continue;
            }

            // Check if handler called Redirect(...)
            if( !s_CurrentRedirection.empty() )
            {
                std::string redirected = ResolveGameDataPath( s_CurrentRedirection );
                if( access( redirected.c_str(), R_OK ) != 0 )
                {
                    // Never serve a path that does not exist; fall
                    // through to the next rule / lower layer instead.
                    MOD_LOGE("[ModLoaderLua] Handler redirect target '%s' -> '%s' does not exist; falling through",
                             normReq.c_str(), redirected.c_str());
                    continue;
                }
                MOD_LOGI("[ModLoaderLua] Handler redirected '%s' -> '%s'", normReq.c_str(), redirected.c_str());
                outResolvedPath = redirected;
                return true;
            }

            // Check if handler called Output(...)
            if( !s_CurrentOutput.empty() )
            {
                if( HasP3DExtension( normReq ) &&
                    !ValidateGeneratedP3D( s_CurrentOutput ) )
                {
                    unsigned int rootLength = s_CurrentOutput.size() >= 12
                        ? ReadU32LE( s_CurrentOutput, 8 ) : 0;
                    MOD_LOGE("[ModLoaderLua] Generated '%s' is not a valid P3D "
                             "(%zu bytes, root chunkLength %u); "
                             "falling back to the original file",
                             normReq.c_str(), s_CurrentOutput.size(), rootLength);
                    continue;
                }

                // Per-mod generated cache: the shared .mod_cache root let
                // one mod's generated file shadow another mod's request
                // for the same virtual path.
                std::string modSegment = owner.name;
                for( size_t i = 0; i < modSegment.size(); i++ )
                {
                    if( modSegment[i] == '/' || modSegment[i] == '\\' )
                    {
                        modSegment[i] = '_';
                    }
                }
                if( modSegment.empty() )
                {
                    modSegment = "unknown-mod";
                }
                std::string cacheFile = m_cacheDir + "/.generated/" + modSegment + "/" + normReq;
                size_t slash = cacheFile.find_last_of( "/\\" );
                if( slash != std::string::npos )
                {
                    EnsureDirectoryExists( cacheFile.substr( 0, slash ) );
                }

                FILE* cf = fopen( cacheFile.c_str(), "wb" );
                if( cf != NULL )
                {
                    size_t written = fwrite( s_CurrentOutput.data(), 1, s_CurrentOutput.size(), cf );
                    int closeResult = fclose( cf );
                    if( written != s_CurrentOutput.size() || closeResult != 0 )
                    {
                        MOD_LOGE("[ModLoaderLua] Failed writing generated '%s' (%zu of %zu bytes)",
                                 cacheFile.c_str(), written, s_CurrentOutput.size());
                        continue;
                    }
                    MOD_LOGI("[ModLoaderLua] Generated cached virtual file: '%s' (%zu bytes)",
                             cacheFile.c_str(), s_CurrentOutput.size());
                    outResolvedPath = cacheFile;
                    return true;
                }
                MOD_LOGE("[ModLoaderLua] Could not open generated cache file '%s'", cacheFile.c_str());
            }
            else
            {
                // Side-effect-only handler (e.g. camset.lua sets Arena
                // globals and produces no file): it has run above;
                // fall through to the CustomFiles/original file.
                MOD_LOGI("[ModLoaderLua] Handler for '%s' produced no output; "
                         "using original file", normReq.c_str());
            }
        }
    }

    return false;
}

bool ModLoaderLua::GetFirstPersonCameraConfig( FirstPersonCameraConfig& out ) const
{
    // Overlay wins file conflicts, so it also wins camera declaration.
    for( int slot = 1; slot >= 0; --slot )
    {
        if( m_contexts[slot].firstPersonCamera.enabled )
        {
            out = m_contexts[slot].firstPersonCamera;
            return true;
        }
    }
    return false;
}

bool ModLoaderLua::IsHackRequired( const std::string& name ) const
{
    for( int slot = 0; slot < 2; ++slot )
        for( size_t i = 0; i < m_contexts[slot].requiredHacks.size(); i++ )
            if( strcasecmp( m_contexts[slot].requiredHacks[i].c_str(), name.c_str() ) == 0 )
                return true;
    return false;
}

// Bridge for Scrooby (libs/scrooby), which cannot include this header:
// true when the active mod requires the NoMainMenuCameraAnimations
// hack, i.e. the frontend camera animation must not advance.
extern "C" int ModLoader_NoMainMenuCameraAnimations( void )
{
    return ModLoaderLua::GetInstance().IsHackRequired(
               "NoMainMenuCameraAnimations" ) ? 1 : 0;
}
