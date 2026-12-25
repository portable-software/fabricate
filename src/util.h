#ifndef FAB_UTIL_H
#define FAB_UTIL_H

#define STR__EVAL(X) #X
#define STR(X) STR__EVAL(X)

#define TOPTR(X) ((void*)(uintptr_t)(X))
#define FROMPTR(X) ((uintptr_t)(void*)(X))

#endif
