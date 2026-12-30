#include "error.h"
#include "fs.h"
#include "string.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

const char* argv0;

static char* filename;

static int ParseOptions(int argc, char** argv) {
	for (int i = 1; i < argc; ++i) {
		if (argv[i][0] != '-') {
			
		} else {
			
		}
	}
	return 0;
}

static int UseFirstFabFile(void) {
	size_t count;
	#if 0
		puts("LS");
	#endif
	LsEntry* ls = Ls(LS_EXCLDIRS | LS_WCICASE, ".", "*.fab", &count);
	if (!count) {PUTERR_LIT(NOFAB); return 1;}
	if (count == (size_t)-1) {PUTERR_LIT(INT); return 2;}
	#if 0
		for (size_t i = 0; i < count; ++i) {
			LsEntry* ent = &ls[i];
			printf(
				"    [%c%c%c%c] %s\n",
				"DFBCPS??????????"[ent->type & FILETYPEMASK_TYPE],
				(ent->type & FILETYPE_ISLINK)    ? 'L' : '-',
				(ent->type & FILETYPE_ISSPECIAL) ? 'S' : '-',
				(ent->type & FILETYPE_ISHIDDEN)  ? 'H' : '-',
				ent->name
			);
		}
	#endif
	qsort(ls, count, sizeof(*ls), (void*)strcmp);
	filename = DupStr(ls[0].name);
	FreeLs(ls);
	return 0;
}

int main(int argc, char** argv) {
	argv0 = argv[0];
	int ret;
	if ((ret = ParseOptions(argc + 1, argv - 1))) return ret;
	if (!filename && (ret = UseFirstFabFile())) return ret;
	// TODO
	return 0;
}
