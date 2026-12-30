#ifndef MOD_MANAGER_HPP
#define MOD_MANAGER_HPP

#include <string>
#include <vector>
#include <strings.h>
#include <cstring>

struct ModEntry
{
    std::string name;          // e.g. "Some Law Enforcement", "AllCars", "None"
    std::string displayName;   // Title from Meta.ini or friendly name
    std::string description;   // Description from Meta.ini
    std::string version;       // Version from Meta.ini
    std::string fullPath;      // Disk path to directory or archive
    bool isArchive;            // true if .lmlm or .zip
    bool isActive;             // true if currently active
};

typedef void (*ModPersistenceCallback)( const char* modName, const char* modName2 );
typedef void (*ModLogCallback)( const char* category, const char* message );
typedef void (*ModProgressCallback)( float progress, const char* currentFile, void* userData );

class ModManager
{
public:
    static ModManager& GetInstance();

    void SetPersistenceCallback( ModPersistenceCallback cb ) { m_persistenceCallback = cb; }
    void SetModsEnabled( bool enabled ) { m_modsEnabled = enabled; }
    void SetLogCallback( ModLogCallback cb ) { m_logCallback = cb; }
    void NotifyLog( const char* category, const char* fmt, ... );

    // Scan mods directory (/storage/emulated/0/Simpsons Hit and Run/mods/)
    // Discovers subdirectories, .lmlm files, and .zip files.
    void ScanAvailableMods();
    void RescanMods() { ScanAvailableMods(); }

    const std::vector<ModEntry>& GetAvailableMods() const { return m_mods; }
    int GetModCount() const { return (int)m_mods.size(); }
    const ModEntry* GetMod( int index ) const { if ( index >= 0 && index < (int)m_mods.size() ) return &m_mods[index]; return NULL; }
    // Two active mods with load order: slot 0 is the base mod
    // (config active_mod), slot 1 is the overlay (active_mod_2) and
    // wins every file/redirection/handler conflict. Either slot may
    // be empty; slot 1 alone is promoted to slot 0 on activation.
    int GetActiveModIndex() const { return m_activeModIndex[0]; }
    int GetActiveModIndex( int slot ) const { return ( slot >= 0 && slot < 2 ) ? m_activeModIndex[slot] : 0; }
    const char* GetActiveModName() const { return m_activeModName[0]; }
    const char* GetActiveModName( int slot ) const { return ( slot >= 0 && slot < 2 ) ? m_activeModName[slot] : ""; }
    const char* GetEffectiveActiveModDir() const { return m_effectiveModDir[0]; }
    const char* GetEffectiveActiveModDir( int slot ) const { return ( slot >= 0 && slot < 2 ) ? m_effectiveModDir[slot] : ""; }
    bool HasActiveMod() const { return HasActiveMod( 0 ) || HasActiveMod( 1 ); }
    bool HasActiveMod( int slot ) const { return slot >= 0 && slot < 2 && m_activeModIndex[slot] > 0 && m_activeModName[slot][0] != '\0' && strcasecmp(m_activeModName[slot], "None") != 0; }
    int GetModSlot( int index ) const { if( index > 0 && index == m_activeModIndex[1] ) return 1; if( index > 0 && index == m_activeModIndex[0] ) return 0; return -1; }
    const char* GetLastError() const { return m_lastError; }

    // Activates a mod by name (e.g. "Some Law Enforcement", or "" / "None" for Vanilla).
    // Deactivates any previous mod.
    // If it is an archive (.lmlm or .zip), extracts to .mod_cache/<name> if needed.
    // Persists to config.ini immediately and reinitializes Lucas Mod Loader Lua.
    // Backward compatible: sets the base mod, keeps the overlay
    // unless the base becomes Vanilla/duplicate (then overlay is
    // promoted/cleared so slots never hold the same mod twice).
    bool SetActiveMod( const char* modName, ModProgressCallback pfnProgress = NULL, void* userData = NULL );
    bool SetActiveMod( int index, ModProgressCallback pfnProgress = NULL, void* userData = NULL ) { if ( index >= 0 && index < (int)m_mods.size() ) return SetActiveMod( m_mods[index].name.c_str(), pfnProgress, userData ); return false; }
    bool SetActiveMods( const char* modName, const char* modName2, ModProgressCallback pfnProgress = NULL, void* userData = NULL );
    // Menu toggle: None clears both; selecting an active mod removes
    // it (base removal promotes overlay); selecting a new mod fills
    // base, then overlay, then replaces overlay.
    bool ToggleMod( int index, ModProgressCallback pfnProgress = NULL, void* userData = NULL );

    // Cycle to previous / next mod (-1 or +1)
    void CycleMod( int direction );

    // Called on boot to initialize mods from AndroidConfigurationManager
    void InitializeOnBoot( const char* baseModsDir, const char* activeModFromConfig, const char* activeMod2FromConfig = NULL );

    // Helper to get active mod display string for Options menu line
    // e.g. "Mods: [Some Law Enforcement]" or "Mods: [None]"
    void GetOptionsDisplayString( char* outBuf, size_t outSize ) const;

private:
    ModManager();
    ~ModManager();

    void ParseMetaIniInfo( const std::string& folderOrArchive, ModEntry& entry );

    bool ResolveModDir( int matchIdx, char* outDir, size_t outSize, ModProgressCallback pfnProgress, void* userData );
    // Lucas encrypted mods declare EncryptionSupport and keep every
    // real file inside Data1/Data2. They must be rejected before a
    // slot is committed or persisted; otherwise the encrypted name
    // survives in config and is retried on every boot.
    bool IsEncryptedModDir( const char* modDir, const char* modName ) const;
    void ShowEncryptedModsRejected( const char* firstName, const char* secondName );
    int FindModIndex( const char* modName ) const;
    static bool IsVanillaName( const char* modName );

    std::vector<ModEntry> m_mods;
    int m_activeModIndex[2];
    char m_activeModName[2][256];
    char m_effectiveModDir[2][1024];
    char m_baseModsDir[512];
    char m_lastError[512];
    bool m_scanned;
    bool m_bootInitialized;
    bool m_modsEnabled;
    ModPersistenceCallback m_persistenceCallback;
    ModLogCallback m_logCallback;
};

#endif // MOD_MANAGER_HPP
