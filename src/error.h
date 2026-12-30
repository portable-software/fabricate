#ifndef FAB_ERRORS_H
#define FAB_ERRORS_H

#include <errno.h>

#define ERR_INT "Internal error"
#define ERR_MEM "Memory error"

extern const char* argv0;

void Error(int status, int errNum, const char* format, ...);
#define IntErr() Error(2, 0, ERR_INT)

#endif
