#include "fs.h"
#include "string.h"
#include "util.h"

#ifndef _WIN32
	#include <dirent.h>
	#include <unistd.h>
	#include <sys/types.h>
	#include <sys/stat.h>
#else
	#include <windows.h>
	#ifndef IO_REPARSE_TAG_LX_BLK
		#define IO_REPARSE_TAG_LX_BLK (0x80000026U)
	#endif
	#ifndef IO_REPARSE_TAG_LX_CHR
		#define IO_REPARSE_TAG_LX_CHR (0x80000025U)
	#endif
	#ifndef IO_REPARSE_TAG_LX_FIFO
		#define IO_REPARSE_TAG_LX_FIFO (0x80000024U)
	#endif
	#ifndef IO_REPARSE_TAG_LX_SYMLINK
		#define IO_REPARSE_TAG_LX_SYMLINK (0xA000001DU)
	#endif
	#ifndef IO_REPARSE_TAG_AF_UNIX
		#define IO_REPARSE_TAG_AF_UNIX (0x80000023U)
	#endif
#endif

#include <stdio.h>

struct LsState {
	//struct VLB(char) path;
	LsEntry current;
	#ifndef _WIN32
		DIR* dir;
		int dirFd;
	#else
		HANDLE file;
		WIN32_FIND_DATA find;
		bool first;
	#endif
};

bool BeginLs(LsState* ls, const char* path) {
	#ifndef _WIN32
		if (path[0] == '\0') path = ".";
		if (!(ls->dir = opendir(path))) return false;
		if ((ls->dirFd = dirfd(ls->dir)) == -1) return false;
	#else
		if (path[0] == '\0') {
			if ((ls->file = FindFirstFile(".\\*", &ls->find)) == INVALID_HANDLE_VALUE) return false;
		} else {
			size_t len = strlen(path);
			char* tmp = malloc(len + 3);
			if (!tmp) return false;
			memcpy(tmp, path, len);
			tmp[len++] = '\\';
			tmp[len++] = '*';
			tmp[len] = 0;
			if ((ls->file = FindFirstFile(tmp, &ls->find)) == INVALID_HANDLE_VALUE) return false;
			free(tmp);
		}
		ls->first = 1;
	#endif
	return true;
}
static inline bool IsDotDir(char* str) {
	return (str[0] == '.' && (str[1] == '\0' || (str[1] == '.' && str[2] == '\0')));
}
const LsEntry* ReadLs(LsState* ls) {
	LsEntry info;
	again:;
	#ifndef _WIN32
		struct dirent* ent = readdir(ls->dir);
		if (!ent) return NULL;
		if (IsDotDir(ent->d_name)) goto again;
		info.name = ent->d_name;
		#ifndef DT_REG
			// TODO: Fallback using plain stat()
			info.type = FILETYPE_UNKNOWN;
		#else
			switch (ent->d_type) {
				case DT_BLK:  info.type = FILETYPE_BLOCK  | FILETYPE_ISSPECIAL; break;
				case DT_CHR:  info.type = FILETYPE_CHAR   | FILETYPE_ISSPECIAL; break;
				case DT_DIR:  info.type = FILETYPE_DIR;                         break;
				case DT_FIFO: info.type = FILETYPE_FIFO   | FILETYPE_ISSPECIAL; break;
				case DT_REG:  info.type = FILETYPE_FILE;                        break;
				case DT_SOCK: info.type = FILETYPE_SOCKET | FILETYPE_ISSPECIAL; break;
				case DT_LNK: {
					info.type = FILETYPE_ISLINK;
					goto doFStatAt;
				}
				default: {
					info.type = 0;
					doFStatAt:;
					struct stat statBuf;
					if (!fstatat(ls->dirFd, ent->d_name, &statBuf, 0)) {
						switch (statBuf.st_mode & S_IFMT) {
							case S_IFBLK:  info.type |= FILETYPE_BLOCK  | FILETYPE_ISSPECIAL; break;
							case S_IFCHR:  info.type |= FILETYPE_CHAR   | FILETYPE_ISSPECIAL; break;
							case S_IFDIR:  info.type |= FILETYPE_DIR;                         break;
							case S_IFIFO:  info.type |= FILETYPE_FIFO   | FILETYPE_ISSPECIAL; break;
							case S_IFREG:  info.type |= FILETYPE_FILE;                        break;
							case S_IFSOCK: info.type |= FILETYPE_SOCKET | FILETYPE_ISSPECIAL; break;
							default: goto isUnknown;
						}
					} else {
						isUnknown:
						info.type |= FILETYPE_UNKNOWN;
					}
				} break;
			}
			if (ent->d_name[0] == '.') info.type |= FILETYPE_ISHIDDEN;
		#endif
	#else
		if (!ls->first) {
			if (!FindNextFile(ls->file, &ls->find)) return NULL;
		} else {
			ls->first = false;
		}
		if (IsDotDir(ls->find.cFileName)) goto again;
		info.name = ls->find.cFileName;
		info.type = (!(ls->find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) ? FILETYPE_FILE : FILETYPE_DIR;
		if (ls->find.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
			switch (ls->find.dwReserved0) {
				case IO_REPARSE_TAG_SYMLINK:     info.type |= FILETYPE_ISLINK;                      break;
				case IO_REPARSE_TAG_LX_BLK:      info.type  = FILETYPE_BLOCK  | FILETYPE_ISSPECIAL; break;
				case IO_REPARSE_TAG_LX_CHR:      info.type  = FILETYPE_CHAR   | FILETYPE_ISSPECIAL; break;
				case IO_REPARSE_TAG_LX_FIFO:     info.type  = FILETYPE_FIFO   | FILETYPE_ISSPECIAL; break;
				case IO_REPARSE_TAG_LX_SYMLINK:  info.type |= FILETYPE_ISLINK;                      break;
				case IO_REPARSE_TAG_AF_UNIX:     info.type  = FILETYPE_SOCKET | FILETYPE_ISSPECIAL; break;
			}
		}
		if (ls->find.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) info.type |= FILETYPE_ISHIDDEN;
	#endif
	ls->current = info;
	return &ls->current;
}
void EndLs(LsState* ls) {
	#ifndef _WIN32
		closedir(ls->dir);
	#else
		FindClose(ls->file);
	#endif
}

LsEntry* Ls(LsFlags flags, const char* path, const char* wcStr, size_t* ctOut) {
	LsState ls;
	if (!BeginLs(&ls, path)) goto fatal;

	CharBuf names;
	VLB_ZINIT(names);
	struct VLB(LsEntry) files;
	if (!(files.data = malloc(sizeof(*files.data)))) goto fatal2;
	files.len = 1;
	files.size = 1;

	CharBuf wildcard;
	if (wcStr) {
		wildcard.data = (char*)wcStr;
		wildcard.len = strlen(wcStr);
	}

	while (1) {
		const LsEntry* file = ReadLs(&ls);
		if (!file) break;
		if ((flags & LS_EXCLDIRS) && (file->type & FILETYPEMASK_TYPE) == FILETYPE_DIR) continue;
		if (wcStr) {
			CharBuf fileName;
			fileName.data = file->name;
			fileName.len = strlen(file->name);
			if (!MatchWildcard(&wildcard, &fileName, !!(flags & LS_WCICASE))) continue;
		}

		LsEntry* nextPtr;
		VLB_NEXTPTR(files, nextPtr, 2, 1, goto fatal3;);
		nextPtr->name = TOPTR(names.len);
		nextPtr->type = file->type;
		CBAddStr(&names, file->name);
		CBAddChar(&names, '\0');
	}

	EndLs(&ls);

	VLB_SHRINK(names, VLB_OOM_NOP);
	VLB_SHRINK(files, VLB_OOM_NOP);
	files.data[0].name = names.data;
	for (size_t i = 1; i < files.len; ++i) {
		files.data[i].name = names.data + FROMPTR(files.data[i].name);
	}

	*ctOut = files.len - 1;
	return files.data + 1;

	fatal3:
	VLB_FREE(names);
	VLB_FREE(files);
	fatal2:
	EndLs(&ls);
	fatal:
	*ctOut = -1;
	return NULL;
}
void FreeLs(LsEntry* info) {
	--info;
	free(info->name);
	free(info);
}
