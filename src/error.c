#include "error.h"

#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>

const char* argv0;

void Error(int status, int errNum, const char* format, ...) {
	fflush(stdout);
	fputs(argv0, stderr);
	if (format) {
		fputs(": ", stderr);
		va_list ap;
		va_start(ap, format);
		vfprintf(stderr, format, ap);
		va_end(ap);
	}
	if (errNum) {
		fputs(": ", stderr);
		fputs(strerror(errNum), stderr);
	}
	fputc('\n', stderr);
	if (status) exit(status);
}
