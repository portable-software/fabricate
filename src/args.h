#ifndef FAB_ARGS_H
#define FAB_ARGS_H

#include <stddef.h>

typedef void OptNoCtxCB(void);
typedef void OptNoArgCB(void* ctx);
typedef void OptWithArgCB(void* ctx, char* arg);
typedef void OptArgListCB(void* ctx, int argc, char** argv);

typedef enum {
	OPT_EXIT,     // Exit after calling callback (noCtx)
	OPT_NOCTX,    // Option with no argument and callback with no context (noCtx)
	OPT_NOARG,    // Option with no argument (noArg)
	OPT_OPTARG,   // Option with an optional argument (withArg; arg may be NULL)
	OPT_REQARG    // Option with a required argument (withArg)
} OptionType;
typedef struct {
	OptionType type;
	char shortChar;
	char* longName;
	size_t longNameLen;
	const char* desc;
	const char* argDesc;
	union {
		OptNoCtxCB* noCtx;
		OptNoArgCB* noArg;
		OptWithArgCB* withArg;
		OptArgListCB* argList;
	} callback;
	void* ctx;
} Option;

void ParseArgs(int argc, char** argv, const Option* fallback, const Option*, size_t optCt);
#define ParseArgsEz(C, V, O) ParseArgs((C) - 1, (V) + 1, O, (O) + 1, sizeof(O) / sizeof(Option) - 1)

void PrintOpts(const Option*, size_t optCt);
#define PrintOptsEz(O) PrintOpts((O) + 1, sizeof(O) / sizeof(Option) - 1)

OptNoArgCB ParseArgCB_SetBool;
OptNoArgCB ParseArgCB_ClearBool;

// Fallback
#define DECLOPT_F(CB, CTX) { \
	.type = -1, \
	.callback.argList = (CB), .ctx = (CTX) \
}

// Exit (OPT_EXIT)
#define DECLOPT_E(S, L, D, CB) { \
	.type = OPT_EXIT, \
	.shortChar = (S), .longName = ("" L), .longNameLen = sizeof(L) - 1, \
	.desc = (D), \
	.callback.noCtx = (CB) \
}

// 0 arguments, no context (OPT_NOCTX)
#define DECLOPT_N(S, L, D, CB) { \
	.type = OPT_NOCTX, \
	.shortChar = (S), .longName = ("" L), .longNameLen = sizeof(L) - 1, \
	.desc = (D), \
	.callback.noCtx = (CB) \
}
// 0 arguments (OPT_NOARG)
#define DECLOPT_0(S, L, D, CB, CTX) { \
	.type = OPT_NOARG, \
	.shortChar = (S), .longName = ("" L), .longNameLen = sizeof(L) - 1, \
	.desc = (D), \
	.callback.noArg = (CB), .ctx = (CTX) \
}
// Optional argument (OPT_OPTARG)
#define DECLOPT_O(S, L, AD, D, CB, CTX) { \
	.type = OPT_OPTARG, \
	.shortChar = (S), .longName = ("" L), .longNameLen = sizeof(L) - 1, \
	.desc = (D), .argDesc = (AD), \
	.callback.withArg = (CB), .ctx = (CTX) \
}
// 1 argument (OPT_REQARG)
#define DECLOPT_1(S, L, AD, D, CB, CTX) { \
	.type = OPT_REQARG, \
	.shortChar = (S), .longName = ("" L), .longNameLen = sizeof(L) - 1, \
	.desc = (D), .argDesc = (AD), \
	.callback.withArg = (CB), .ctx = (CTX) \
}

// Set bool
#define DECLOPT_S(S, L, D, B) { \
	.type = OPT_NOARG, \
	.shortChar = (S), .longName = ("" L), .longNameLen = sizeof(L) - 1, \
	.desc = (D), \
	.callback.noArg = ParseArgCB_SetBool, .ctx = &(B) \
}
// Clear bool
#define DECLOPT_C(S, L, D, B) { \
	.type = OPT_NOARG, \
	.shortChar = (S), .longName = ("" L), .longNameLen = sizeof(L) - 1, \
	.desc = (D), \
	.callback.noArg = ParseArgCB_ClearBool, .ctx = &(B) \
}

#endif
