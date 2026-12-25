#include "string.h"

#include <string.h>
#include <stdlib.h>

char* DupStr(const char* str) {
	size_t len = strlen(str) + 1;
	char* buf = malloc(len);
	if (buf) return memcpy(buf, str, len);
	return NULL;
}

/*
	--- TODO ---
	*  - Match 0 or more chars
	?  - Match 1 char
	[] - Match 1 given char; example: [!]a-cd]
	<  - Disable case insensitivity (enabled by default)
	>  - Enable case insensitivity
	|  - Split multiple wildcards
*/
bool MatchWildcard(const char* wc, const char* str) {
	// TODO
	return false;
}
