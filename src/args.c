#include "args.h"
#include "error.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>

void ParseArgs(int argc, char** argv, const Option* fallback, const Option* opts, size_t optCt) {
	int argIdx = 0;
	const Option* opt;
	char shortChar = '\0';
	while (argIdx < argc) {
		char* arg = argv[argIdx];
		if (arg[0] != '-' || arg[1] == '\0') {
			// non-option
			int oldArgIdx = argIdx++;
			for (; argIdx < argc; ++argIdx) {
				char* curArg = argv[argIdx];
				if (curArg[0] == '-' && curArg[1] != '\0') break;
			}
			fallback->callback.argList(fallback->ctx, argIdx - oldArgIdx, argv + oldArgIdx);
			continue;
		}
		// option
		++arg;
		if (*arg == '-') {
			// long
			++arg;
			if (*arg == '\0') {
				// --
				++argIdx;
				if (argIdx == argc) return;
				fallback->callback.argList(fallback->ctx, argc - argIdx, argv + argIdx);
				return;
			}
			for (size_t i = 0; i < optCt; ++i) {
				opt = &opts[i];
				if (opt->longName[0] == '\0' || strncmp(opt->longName, arg, opt->longNameLen)) continue;
				arg += opt->longNameLen;
				switch (opt->type) {
					case OPT_EXIT:
						if (*arg == '=') goto errNotReqArg;
						if (*arg != '\0') continue;
						opt->callback.noCtx();
						exit(0);
						break;
					case OPT_NOCTX:
						if (*arg == '=') goto errNotReqArg;
						if (*arg != '\0') continue;
						opt->callback.noCtx();
						break;
					case OPT_NOARG:
						if (*arg == '=') goto errNotReqArg;
						if (*arg != '\0') continue;
						opt->callback.noArg(opt->ctx);
						break;
					case OPT_OPTARG:
						if (*arg == '=') {
							++arg;
						} else {
							if (*arg != '\0') continue;
							if (argIdx + 1 == argc) {
								arg = NULL;
							} else {
								arg = argv[++argIdx];
								if (arg[0] == '-' && arg[1] != '\0')  {
									--argIdx;
									arg = NULL;
								}
							}
						}
						opt->callback.withArg(opt->ctx, arg);
						break;
					case OPT_REQARG:
						if (*arg == '=') {
							++arg;
						} else {
							if (*arg != '\0') continue;
							if (++argIdx == argc) goto errReqArg;
							arg = argv[argIdx];
						}
						opt->callback.withArg(opt->ctx, arg);
						break;
				}
				goto next;
			}
			goto errBadLongOpt;
		} else {
			// short
			char* shortArg = arg;
			shortChar = *shortArg;
			do {
				for (size_t i = 0; i < optCt; ++i) {
					opt = &opts[i];
					if (shortChar != opt->shortChar) continue;
					switch (opt->type) {
						case OPT_EXIT:
							opt->callback.noCtx();
							exit(0);
							break;
						case OPT_NOCTX:
							opt->callback.noCtx();
							break;
						case OPT_NOARG:
							opt->callback.noArg(opt->ctx);
							break;
						case OPT_OPTARG:
							if (argIdx + 1 == argc) {
								arg = NULL;
							} else {
								arg = argv[++argIdx];
								if (arg[0] == '-' && arg[1] != '\0')  {
									--argIdx;
									arg = NULL;
								}
							}
							opt->callback.withArg(opt->ctx, arg);
							break;
						case OPT_REQARG:
							if (++argIdx == argc) goto errReqArg;
							opt->callback.withArg(opt->ctx, argv[argIdx]);
							break;
					}
					goto nextShort;
				}
				goto errBadShortOpt;
				nextShort:;
			} while ((shortChar = *++shortArg) != '\0');
		}
		next:
		++argIdx;
	}
	return;

	errReqArg:
	if (shortChar != '\0') {
		Error(1, 0, "Option -%c requires a value", opt->shortChar);
	} else {
		Error(1, 0, "Option --%s requires a value", opt->longName);
	}

	errNotReqArg:
	if (shortChar != '\0') {
		Error(1, 0, "Option -%c does not support a value", opt->shortChar);
	} else {
		Error(1, 0, "Option --%s does not support a value", opt->longName);
	}

	errBadShortOpt:
	Error(1, 0, "Unrecognized option: -%c", shortChar);
	errBadLongOpt:
	Error(1, 0, "Unrecognized option: %s", argv[argIdx]);

	return;
}

void PrintOpts(const Option* opts, size_t optCt) {
	for (size_t i = 0; i < optCt; ++i) {
		const Option* opt = &opts[i];
		fputs("  ", stdout);
		if (opt->shortChar != '\0') {
			putchar('-');
			putchar(opt->shortChar);
			putchar((*opt->longName) ? ',' : ' ');
			putchar(' ');
		} else {
			fputs("    ", stdout);
		}
		size_t len = 0;
		if (*opt->longName) {
			fputs("--", stdout);
			fputs(opt->longName, stdout);
			len += opt->longNameLen + 2;
		}
		if (opt->type == OPT_REQARG) {
			putchar('=');
			fputs(opt->argDesc, stdout);
			len += strlen(opt->argDesc) + 1;
		} else if (opt->type == OPT_OPTARG) {
			fputs("[=", stdout);
			fputs(opt->argDesc, stdout);
			putchar(']');
			len += strlen(opt->argDesc) + 3;
		}
		if (len <= 23) {
			len = 25 - len;
			while (len--) putchar(' ');
		} else {
			fputs("\n                               ", stdout);
		}
		fputs(opt->desc, stdout);
		putchar('\n');
	}
}

void ParseArgCB_SetBool(void* ctx) {
	*(bool*)ctx = true;
}
void ParseArgCB_ClearBool(void* ctx) {
	*(bool*)ctx = false;
}
