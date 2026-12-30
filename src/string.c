#include "string.h"

#include <string.h>
#include <stdlib.h>
#include <ctype.h>

char* DupStr(const char* str) {
	size_t len = strlen(str) + 1;
	char* buf = malloc(len);
	if (buf) return memcpy(buf, str, len);
	return NULL;
}

/*
	*  - Match 0 or more chars
	?  - Match 1 char
	[] - Match 1 given char; example: [!]a-cd-]
	<  - Disable case insensitivity
	>  - Enable case insensitivity
*/
// TODO: Check mem mgmt
bool MatchWildcard(const CharBuf* wc, const CharBuf* str, bool iCase) {
	if (!wc->len) return !str->len;
	size_t wcIdx = 0, strIdx = 0;
	size_t backWcIdx = -1, backStrIdx = -1;
	while (1) {
		char wcc = wc->data[wcIdx++];
		switch (wcc) {
			case '*':
				if (wcIdx == wc->len) return true;
				backWcIdx = wcIdx;
				backStrIdx = strIdx;
				break;
			case '?':
				if (strIdx == str->len) return false;
				++strIdx;
				break;
			case '[': {
				if (strIdx == str->len) return false;
				if (wcIdx == wc->len) return false;
				char c = str->data[strIdx++];
				bool inverted;
				if (wc->data[wcIdx] == '!') {
					if (++wcIdx == wc->len) return true;
					inverted = true;
				} else {
					inverted = false;
				}
				if (iCase) c = tolower(c);
				char a = wc->data[wcIdx++];
				while (1) {
					if (iCase) a = tolower(a);
					if (wc->len - wcIdx >= 2 && wc->data[wcIdx] == '-' && wc->data[wcIdx + 1] != ']') {
						char b = wc->data[wcIdx + 1];
						if (iCase) b = tolower(b);
						wcIdx += 2;
						bool match = (a <= b) ? (c >= a && c <= b) : (c >= b && c <= a);
						if (match != inverted) break;
					} else {
						if ((c == a) != inverted) break;
					}
					if (wcIdx == wc->len || (a = wc->data[wcIdx++]) == ']') goto backtrack;
				}
				while (1) {
					if (wcIdx == wc->len) goto ret;
					if ((wc->data[wcIdx]) == ']') break;
					++wcIdx;
				}
			} break;
			case '<': iCase = false; break;
			case '>': iCase = true; break;
			default:
				if (strIdx == str->len) return false;
				char c = str->data[strIdx++];
				if (iCase) {
					c = tolower(c);
					wcc = tolower(wcc);
				}
				if (c == wcc) break;
				backtrack:
				if (strIdx == str->len || backWcIdx == (size_t)-1) return false;
				wcIdx = backWcIdx;
				strIdx = ++backStrIdx;
				break;
		}
		if (wcIdx == wc->len) break;
	}
	ret:
	return (strIdx == str->len);
}
size_t FindWildcardStart(const CharBuf* str) {
	if (!str->len) return -1;
	size_t i = 0;
	do {
		switch (str->data[i]) {
			case '*':
			case '?':
			case '[':
			case '<':
			case '>':
				return i;
			default:
				break;
		}
	} while (++i != str->len);
	return -1;
}
