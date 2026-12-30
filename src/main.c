#include "error.h"
#include "fs.h"
#include "vm.h"
#include "string.h"
#include "version.h"
#include "util.h"
#include "args.h"
#include "vlb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <limits.h>

typedef enum {
	ITEM_AUTO,     // target VAR=expr
	ITEM_WAIT,     // -w
	ITEM_AUTOTGT,  // -t target
	ITEM_PHONYTGT, // -P name
	ITEM_FILETGT,  // -F path
	ITEM_SET,      // VAR=string VAR{}='a b c' 'VAR{,}=a,b,c' 'VAR{\,}=a\,1,b\,2'
	ITEM_EVAL      // VAR$='($A 1, $B 2)' -e 'VAR = ($A 1, $B 2)'
} ItemType;
typedef struct {
	ItemType type;
	const char* arg;
} Item;

static struct {
	const char* filePath;
	const char* dirPath;
	uint_fast8_t question; // 0 = No question, 1 = Question all, 2 = Question targets
	uint_fast8_t force; // 0 = Do not force, 1 = Force targets, 2 = Force targets and deps
	bool keepGoing;
	unsigned jobs;
	struct VLB(Item) items;
} opt = {0};

static void ShowHelp(void);
static void ShowVersion(void);

static void OptQuestion(void*);
static void OptForce(void*);
static void OptFile(void*, char*);
static void OptDir(void*, char*);
static void OptJobs(void*, char*);
static void OptNoJobs(void);
static void OptItem(void*, char*);
static void OptItemNoArg(void*);
static void OptItemList(void*, int, char**);

static void UseFirstFabFile(void);

static Option options[] = {
	DECLOPT_F(OptItemList, TOPTR(ITEM_AUTO)),
	DECLOPT_E('\0', "help", "Show help", ShowHelp),
	DECLOPT_E('\0', "version", "Show version", ShowVersion),
	DECLOPT_1('d', "dir", "DIR", "Change to the specified directory", OptDir, NULL),
	DECLOPT_1('e', "eval", "STRING", "Evaluate STRING as statements", OptItem, TOPTR(ITEM_EVAL)),
	DECLOPT_1('f', "file", "FILE", "Specify the build file", OptFile, NULL),
	DECLOPT_0('F', "force", "Consider targets to be outdated", OptForce, TOPTR(1)),
	DECLOPT_0('\0', "force-all", "Consider everything to be outdated", OptForce, TOPTR(2)),
	DECLOPT_O('j', "jobs", "N", "Enable jobs and optionally set the count", OptJobs, NULL),
	DECLOPT_N('J', "", "Disable jobs (equivalent to -j 1)", OptNoJobs),
	DECLOPT_S('k', "keep-going", "Keep going if a recipe fails", opt.keepGoing),
	DECLOPT_1('P', "phony-target", "NAME", "Specify a phony target", OptItem, TOPTR(ITEM_PHONYTGT)),
	DECLOPT_0('q', "question", "Run no recipe; exit status says if up to date", OptQuestion, TOPTR(1)),
	DECLOPT_0('Q', "question-targets", "Same as -q but only for the specified targets", OptQuestion, TOPTR(2)),
	DECLOPT_1('s', "set", "EXPR", "Set a variable before executing the build file", OptItem, TOPTR(ITEM_SET)),
	DECLOPT_1('t', "target", "NAME", "Specify a target", OptItem, TOPTR(ITEM_AUTOTGT)),
	DECLOPT_1('T', "file-target", "FILE", "Specify a file target", OptItem, TOPTR(ITEM_FILETGT)),
	DECLOPT_0('w', "wait", "Wait for the subsequent targets to complete", OptItemNoArg, TOPTR(ITEM_WAIT))
};

#ifndef NDEBUG
static void DbgDispLs(LsEntry*, size_t);
static void DbgDispOpts(void);
#endif

int main(int argc, char** argv) {
	if (argc < 1) return 2;
	argv0 = argv[0];
	ParseArgsEz(argc, argv, options);
	#ifndef NDEBUG
	if (0) DbgDispOpts();
	#endif
	if (opt.dirPath && !ChDir(opt.dirPath)) {
		Error(1, errno, "Failed to change directory");
	}
	if (!opt.filePath) UseFirstFabFile();
	// TODO
	return 0;
}

static void ShowHelp(void) {
	printf(
		"Usage: %s %s\n" "Options:\n",
		argv0, "[OPTIONS] {TARGET|ASSIGNMENT}..."
	);
	PrintOptsEz(options);
}
static void ShowVersion(void) {
	puts(
		"Fabricate " STR(VER_MAJOR) "." STR(VER_MINOR) "." STR(VER_PATCH) "\n"
		"Copyright (C) 2027 PQCraft and the Portable Software Collective\n"
		"Licensed under the GNU GPL version 3"
	);
}

static void OptQuestion(void* ctx) {
	opt.question = FROMPTR(ctx);
}
static void OptForce(void* ctx) {
	unsigned val = FROMPTR(ctx);
	if (val > opt.force) opt.force = val;
}
static void OptFile(void* ctx, char* path) {
	(void)ctx;
	if (opt.filePath) Error(1, 0, "Build file already specified");
	opt.filePath = path;
}
static void OptDir(void* ctx, char* path) {
	(void)ctx;
	if (opt.dirPath) Error(1, 0, "Directory already specified");
	opt.dirPath = path;
}
static void OptJobs(void* ctx, char* arg) {
	(void)ctx;
	char c;
	if (!arg || (c = *arg) == '\0') {
		opt.jobs = 0;
		return;
	}
	if (c < '0' || c > '9') goto errBadNum;
	opt.jobs = c - '0';
	while (1) {
		c = *++arg;
		if (c == '\0') break;
		if (c < '0' || c > '9') goto errBadNum;
		unsigned newNum = opt.jobs * 10 + (c - '0');
		opt.jobs = (newNum > opt.jobs) ? newNum : UINT_MAX;
	}
	return;
	errBadNum:
	Error(1, 0, "Invalid value for job count");
}
static void OptNoJobs(void) {
	opt.jobs = 1;
}

static void OptItem(void* ctx, char* arg) {
	Item* item;
	VLB_NEXTPTR(opt.items, item, 2, 1, IntErr(); return;);
	item->type = FROMPTR(ctx);
	item->arg = arg;
}
static void OptItemNoArg(void* ctx) {
	Item* item;
	VLB_NEXTPTR(opt.items, item, 2, 1, IntErr(); return;);
	item->type = FROMPTR(ctx);
}
static void OptItemList(void* ctx, int argc, char** argv) {
	size_t oldLen = opt.items.len;
	VLB_EXPANDBY(opt.items, argc, 2, 1, IntErr(); return;);
	Item* items = opt.items.data + oldLen;
	for (size_t i = 0; i < (size_t)argc; ++i) {
		items[i].type = FROMPTR(ctx);
		items[i].arg = argv[i];
	}
}

static void UseFirstFabFile(void) {
	size_t count;
	LsEntry* ls = Ls(LS_EXCLDIRS | LS_WCICASE, ".", "*.fab", &count);
	if (!count) {
		Error(0, 0, "No .fab file found");
		ShowHelp();
		exit(1);
	}
	if (count == (size_t)-1) IntErr();
	#ifndef NDEBUG
	if (0) DbgDispLs(ls, count);
	#endif
	qsort(ls, count, sizeof(*ls), (void*)strcmp);
	opt.filePath = DupStr(ls[0].name);
	FreeLs(ls);
}

#ifndef NDEBUG
static void DbgDispLs(LsEntry* ls, size_t count) {
	puts("LS");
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
}
static void DbgDispOpts(void) {
	printf(
		"OPTIONS\n"
		"    filePath:  %s\n"
		"    dirPath:   %s\n"
		"    question:  %u\n"
		"    force:     %u\n"
		"    keepGoing: %u\n"
		"    jobs:      %u\n"
		"    items:     {",
		opt.filePath,
		opt.dirPath,
		opt.question,
		opt.force,
		opt.keepGoing,
		opt.jobs
	);
	{
		for (size_t i = 0; i < opt.items.len; ++i) {
			if (i) fputs(", ", stdout);
			Item* item = &opt.items.data[i];
			const char* name = (const char*[]){
				"AUTO", "!WAIT", "AUTOTGT", "PHONYTGT", "FILETGT", "SET", "EVAL"
			}[item->type];
			bool dispArg;
			if (*name != '!') {
				dispArg = true;
			} else {
				dispArg = false;
				++name;
			}
			fputs(name, stdout);
			if (dispArg) {
				putchar('(');
				fputs(item->arg, stdout);
				putchar(')');
			}
		}
		fputs("}\n", stdout);
	}
}
#endif
