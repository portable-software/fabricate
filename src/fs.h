#ifndef FAB_FS_H
#define FAB_FS_H

#include "vlb.h"

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifndef _WIN32
	#include <unistd.h>
	#include <dirent.h>
	#define PATHSEP '/'
	#define PATHSEPSTR "/"
	#define IsPathSep(C) ((C) == '/')
	#define ChDir(D) (!chdir(D))
#else
	#include <windows.h>
	#include <direct.h>
	#define PATHSEP '\\'
	#define PATHSEPSTR "\\"
	static inline bool IsPathSep(char c) {
		return (c == '/' || c == '\\');
	}
	// Using _chdir instead of SetCurrentDirectory because errno
	#define ChDir(D) (!_chdir(D))
#endif

typedef enum {
	LS_EXCLDIRS = (1U << 0), // Exclude directories
	LS_WCICASE  = (1U << 1), // Case insensitive wildcard
} LsFlags;

typedef uint_fast8_t FileType;
enum {
	FILETYPE_DIR,             // Directory
	FILETYPE_FILE,            // Regular file
	FILETYPE_BLOCK,           // Block device
	FILETYPE_CHAR,            // Character device
	FILETYPE_FIFO,            // Named pipe (FIFO)
	FILETYPE_SOCKET,          // UNIX domain socket
	FILETYPE_UNKNOWN = 0x0FU, // Unknown

	FILETYPE_ISLINK    = (1U << 4), // Is symbolic link
	FILETYPE_ISSPECIAL = (1U << 5), // Is not a regular file
	FILETYPE_ISHIDDEN  = (1U << 6), // Is hidden

	FILETYPEMASK_TYPE  = 0x0FU,
	FILETYPEMASK_FLAGS = 0xF0U
};

typedef struct {
	char* name;    // Must always be first field
	FileType type;
} LsEntry;

typedef struct LsState LsState;

FileType ProbeFileType(const char* name); // Windows already has GetFileType
bool ProbeFileInfo(const char* name, LsEntry*);

bool BeginLs(LsState*, const char* path);
const LsEntry* ReadLs(LsState*);
void EndLs(LsState*);

LsEntry* Ls(LsFlags, const char* path, const char* wildcard, size_t* count);
void FreeLs(LsEntry*);

bool MkDir(const char* path);

bool Rm(const char* path);
bool RmDir(const char* path);

#endif
