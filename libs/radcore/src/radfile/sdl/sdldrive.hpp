//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================


//=============================================================================
//
// File:        sdldrive.hpp
//
// Subsystem:	Radical Drive System
//
// Description:	This file contains all definitions and classes relevant to
//              a SDL physical drive.
//
// Revisions:	
//
//=============================================================================

#ifndef	SDLDRIVE_HPP
#define SDLDRIVE_HPP

//=============================================================================
// Include Files
//=============================================================================
#include <SDL.h>
#include "../common/drive.hpp"
#include "../common/drivethread.hpp"

//=============================================================================
// Defines
//=============================================================================

//
// Disk read alignment values.
//
#define SDL_DEFAULT_SECTOR_SIZE  512

//=============================================================================
// Public Functions
//=============================================================================

//
// Every physical drive type must provide a drive factory.
//
void radSdlDriveFactory( radDrive** ppDrive, const char* driveSpec, radMemoryAllocator alloc );

void radSdlDriveSetModsConfig( bool enabled, const char* modsDir, const char* activeMod, bool safeFrontend = false, const char* activeMod2 = NULL );
void radSdlDriveSetActiveMods( bool enabled, const char* modsDir, const char* activeMod, const char* activeMod2 );

#if defined(RAD_ANDROID)
bool radSdlDriveGetRedirectedPath( const char* rawFileName, char* outRedirected, size_t outSize );
bool radSdlDriveIsOccluded( const char* rawFileName );
bool radSdlDriveFindModFile( const char* rawFileName, char* outPath, size_t outSize );
bool radSdlDriveFindModFileForSlot( int slot, const char* rawFileName, char* outPath, size_t outSize );
#else
inline bool radSdlDriveGetRedirectedPath( const char*, char*, size_t ) { return false; }
inline bool radSdlDriveIsOccluded( const char* ) { return false; }
inline bool radSdlDriveFindModFile( const char*, char*, size_t ) { return false; }
inline bool radSdlDriveFindModFileForSlot( int, const char*, char*, size_t ) { return false; }
#endif

/*
//
// Constructs a cached version of the SDL drive
//
void radSdlCacheDriveFactory( radDrive** ppDrive,
                                radDrive* pOriginalDrive,
                                radFileSystem* pFileSystem,
                                const char* driveSpec,
                                radMemoryAllocator alloc );
*/

//=============================================================================
// Class Declarations
//=============================================================================

//
// This is an SDL Drive. It implements the appropriate radDrive members. 
//
class radSdlDrive : public radDrive
{
public:

    //
    // Constructor / destructor.
    //
    radSdlDrive( const char* pdrivespec, radMemoryAllocator alloc );
    virtual ~radSdlDrive( void );

    void Lock( void );
    void Unlock( void );

    unsigned int GetCapabilities( void );

    const char* GetDriveName( void );
 
    CompletionStatus Initialize( void );

//    CompletionStatus OpenCacheFile( const char* fileName, radFileOpenFlags flags, bool writeAccess, bool fileAlreadyLoaded,
//                                              unsigned int* pBaseOffset, void* pHandle, unsigned int* pSize );

    CompletionStatus OpenFile( const char*        fileName, 
                               radFileOpenFlags   flags, 
                               bool               writeAccess, 
                               radFileHandle*     pHandle, 
                               unsigned int*      pSize );

    CompletionStatus CloseFile( radFileHandle handle, const char* fileName );

    CompletionStatus ReadFile( radFileHandle      handle,
                               const char*        fileName,
                               IRadFile::BufferedReadState buffState,
                               unsigned int       position, 
                               void*              pData, 
                               unsigned int       bytesToRead, 
                               unsigned int*      bytesRead, 
                               radMemorySpace     pDataSpace );

    CompletionStatus WriteFile( radFileHandle     handle,
                                const char*       fileName,
                                IRadFile::BufferedReadState buffState,
                                unsigned int      position, 
                                const void*       pData, 
                                unsigned int      bytesToWrite, 
                                unsigned int*     bytesWritten, 
                                unsigned int*     size, 
                                radMemorySpace    pDataSpace );

#if SDL_MAJOR_VERSION > 2
    CompletionStatus FindFirst( const char*                 searchSpec, 
                                IRadDrive::DirectoryInfo*   pDirectoryInfo, 
                                radFileDirHandle*           pHandle,
                                bool                        firstSearch );

    CompletionStatus FindNext( radFileDirHandle* pHandle, IRadDrive::DirectoryInfo* pDirectoryInfo );

    CompletionStatus FindClose( radFileDirHandle* pHandle );

    CompletionStatus CreateDir( const char* pName );

    CompletionStatus DestroyDir( const char* pName );   

    CompletionStatus DestroyFile( const char* filename );
#endif

private:
    void SetMediaInfo( void );
    void BuildFileSpec( const char* fileName, char* fullName, unsigned int size );
#if SDL_MAJOR_VERSION > 2
    radFileError TranslateDirInfo( IRadDrive::DirectoryInfo*   pDirectoryInfo,
                                   const SDL_PathInfo*         pPathInfo,
                                   const radFileDirHandle*     pHandle );
#endif

    unsigned int    m_Capabilities;
    unsigned int    m_OpenFiles;
    char            m_DriveName[ radFileDrivenameMax + 1 ];
    char            m_DrivePath[ radFileFilenameMax + 1 ];

    //
    // Mutex for critical sections
    //
    IRadThreadMutex*    m_pMutex;
};

#endif // SDLDRIVE_HPP

