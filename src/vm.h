#ifndef FAB_VM_H
#define FAB_VM_H

// TODO: Figure out scopes and how they will work with return, break, and continue

#include "string.h"
#include "threading.h"
#include "stream.h"
#include "error.h"

#include <stdint.h>
#include <stdbool.h>

#define VMLIST(T, N) {\
	IVLB(union {\
		T N;\
		size_t nextFree;\
	});\
	size_t firstFree;\
}
#define VMLIST_ADD(VLB__b, VLB__n, VLB__d, VLB__en, VLB__ed, ...) do {\
    VLB__EXP((VLB__b), (VLB__en), (VLB__ed), (VLB__b).data[(VLB__b).len++].VLB__n = (VLB__d), __VA_ARGS__);\
} while (0)
#define VMLIST_NEXTPTR(VLB__b, VLB__n, VLB__o, VLB__en, VLB__ed, ...) do {\
    VLB__EXP((VLB__b), (VLB__en), (VLB__ed), (VLB__o) = &(VLB__b).data[(VLB__b).len++].VLB__n, __VA_ARGS__);\
} while (0)

typedef struct VM VM;

typedef struct VMProg VMProg;

typedef size_t VMObjID;
typedef size_t VMLblID;
#define VMOBJID_INVAL ((VMObjID)-1)
#define VMLBLID_INVAL ((VMLblID)-1)

typedef struct {
	const VMProg* data;
	size_t pc;
} VMProgState;

typedef enum {
	VMOBJ_NULL,
	VMOBJ_STR,
	VMOBJ_ARR,
	VMOBJ_STREAM,
	VMOBJ_COW,
	VMOBJ__LAST = VMOBJ_COW
} VMObjType;
typedef struct {
	VMObjID objId;
	uint_fast8_t free : 1;
} VMObjCowSlot;
typedef struct VMObj VMObj;
struct VMObj {
	VMObjType type;
	union {
		struct {
			CharBuf text;
			uint_fast8_t ro : 1; // Is read-only
		} str;
		struct {
			struct VLB(VMObjID) elems;
			VMObjID freeRet;
			size_t freeRetIndex;
		} arr;
		IOStream* stream;
		struct {
			VMObjID objId;
			size_t start;
			size_t end;
			VMObjID nextCowId;
			VMObjID prevCowId;
		} cow;
	} data;
	size_t refCount;
	VMObjID firstCowId;
};

typedef struct {
	VMObjID objId;
	char* name;
	uint32_t nameCrc;
} VMVar;
typedef struct VMLIST(VMVar, var) VMVarList;

typedef uint_fast8_t VMCallFlags;
enum {
	VMCALL_SILENT = 1U << 0, // Output will be discarded, use isRetTruthy instead
};
typedef unsigned VMCallRet;
enum {
	VMCALLRET_OK,
	VMCALLRET_TRUTHY,
	VMCALLRET_FALSY,
	VMCALLRET_RAISE,
	VMCALLRET_FATAL,
	VMCALLRET_STATUSMASK = 0xFFU,
	VMCALLRET_KEEPSCOPE = 1U << 8
};
typedef VMCallRet (*VMCall)(VM*, VMCallFlags, size_t argc, VMObjID* argv, void* ctx, VMObjID* ret);

typedef struct {
	size_t nameOff;
	unsigned line;    // 0 for unknown
	unsigned col;     // 0 for end of line
	unsigned endLine; // 0 for none
	unsigned endCol;  // 0 for end of line
} VMSrcLoc;

typedef struct {
	uint_fast8_t isTruthy : 1;
	uint_fast8_t anyTruthy : 1;
} VMOutFlags;

typedef struct {
	size_t argc;
	size_t argv;
} VMArgs;

typedef uint_fast16_t VMScopeFlags;
enum {
	VMSCOPE_PROG     = 1U << 0,  // Push new program
	VMSCOPE_FRAME    = 1U << 1,  // Start a new frame
	VMSCOPE_VARS     = 1U << 2,  // Create a new local var scope
	VMSCOPE_ENDVARS  = 1U << 3,  // When travelling upwards searching for local vars, end search at this scope
	VMSCOPE_CTX      = 1U << 4,  // Push a context void* (used for 'for' loops)
	VMSCOPE_EXC      = 1U << 5,  // Set exception handler
	VMSCOPE_OUTFLAGS = 1U << 6,  // Create new out flags
	VMSCOPE_SETOUT   = 1U << 7,  // Change the output state
	VMSCOPE_OUTPUT   = 1U << 8,  // Commands should push output to the stack
	VMSCOPE_ARGS     = 1U << 9,  // Pop args when popping scope (F2A was used)
	VMSCOPE_SRCLOC   = 1U << 10, // Push source location
	VMSCOPE_ENOUT  = VMSCOPE_SETOUT | VMSCOPE_OUTPUT, // Enable output (do not use with RETURN)
	VMSCOPE_DISOUT = VMSCOPE_SETOUT,                  // Disable output
};
typedef struct {
	VMScopeFlags flags;
	void* ctx;
	VMLblID excLblId;
} VMScope;
typedef struct {
	VMProgState prog;
	void* ctx;
	VMLblID excLblId;
} VMScopeParams;

typedef enum { // TODO: Reorder for cache reasons
	VMOP_HALT,    // Exit VM
	VMOP_SCOPE,   // Push a new scope
	VMOP_END,     // Pop the current scope
	VMOP_UNWIND,  // Pop multiple scopes
	VMOP_F2A,     // Frame to args
	VMOP_JMP,     // Jump
	VMOP_JNZ,     // Jump if last command output was true
	VMOP_JZ,      // Jump if last command output was false
	VMOP_CAT,     // Concat the top elem on the stack to the elem under it
	VMOP_PUSH,    // Create a new NULL object on the stack
	VMOP_STR,     // Push a string
	VMOP_VAR,     // Push a variable
	VMOP_ARGC,    // Push the argument count
	VMOP_ARGV,    // Push an argument
	VMOP_ARGS,    // Push all arguments as an array
	VMOP_ARR,     // Create an array from elements in the current frame
	VMOP_COLL,    // Collapse the top object
	VMOP_EXPAND,  // Expand an array
	VMOP_INDEX,   // Use the top stack elem (must be str) to index the elem under it
	VMOP_LEN,     // Get the length of the current object
	VMOP_SETVAR,  // Set a variable
	VMOP_SETELEM, // Set an array element in a variable using elems in the current frame as indices
	VMOP_CALL,    // Call an external function
	VMOP_SETSRC,  // Set source location ID
} VMOpCode;
typedef struct {
	uint_fast32_t code : 8;
	uint_fast32_t : 8;
	uint_fast32_t flags : 16; // For SCOPE, VMScopeFlags; for CAT, VMCatObjFlags; for SETVAR and SETELEM, VMSetVarFlags
	union {
		struct {
			size_t params;
		} scope;
		struct {
			size_t count;
		} unwind;
		struct {
			VMLblID labelId;
		} jmp, jnz, jz;
		struct {
			size_t dataOff; // String table offset
			size_t dataLen;
		} str;
		struct {
			size_t nameOff;
			uint32_t nameCrc;
		} var;
		struct {
			size_t index;
		} argv;
		struct {
			size_t nameOff;
			uint32_t nameCrc;
		} setVar, setElem;
		struct {
			VMCall ptr;
			void* ctx;
		} call;
		struct {
			size_t srcId;
		} setSrc;
	} opnds;
} VMOp;
typedef struct VLB(VMOp) VMOpBuf;
struct VMProg {
	const VMOp* inst;
	const VMLblID* lblTbl;
	const char* strTbl;
	const VMScopeParams* scopeParams;
	const VMSrcLoc* srcTbl;
};

typedef enum {
	VMOBJSTRSTOR_STATIC, // String is read-only but always available, CoW
	VMOBJSTRSTOR_XFER,   // Transfer ownership of string
	VMOBJSTRSTOR_DUP     // String will not always be available, dup immediately
} VMObjStrStorType;

typedef uint_fast8_t VMCatObjFlags;
enum {
	VMCATOBJ_ARRCAT = (1U << 0), // Do array concat (if paired with DIRECT, always promote to array)
	VMCATOBJ_DIRECT = (1U << 1), // If dest is NULL, set dest to src, or if dest is non-NULL, promote it to an array and
	                             //   append the src obj as an elem
	VMCATOBJ_XFER   = (1U << 2)  // Transfer ownership of src object
};

typedef uint_fast8_t VMViewObjFlags;
enum {
	VMVIEWOBJ_CSTR = (1U << 0), // Ensure data.str.text.data is null-terminated
};

typedef uint_fast8_t VMSetVarFlags;
enum {
	VMSETVAR_LOCAL  = (1U << 0), // If creating, create as local
	VMSETVAR_APPEND = (1U << 1), // Append (+=)
	VMSETVAR_COND   = (1U << 1), // Conditional (?=)
	VMSETVAR_XFER   = (1U << 3)  // Transfer ownership of object
};

typedef uint_fast8_t VMPushFlags;
enum {
	VMPUSH_XFER = (1U << 0), // Transfer ownership of object
};

struct VM {
	VMProgState prog;
	VMOutFlags outFlags;
	VMArgs args;
	size_t srcId;
	struct VMLIST(VMObj, obj) objs;
	struct VLB(VMObjID) stack;
	struct VLB(VMScope) scopes;
	struct VLB(size_t) frames;
	struct VLB(VMOutFlags) oldOutFlags;
	struct VLB(VMProgState) oldProgs;
	struct VLB(VMArgs) oldArgs;
	struct VLB(size_t) oldSrcIds;
	struct VLB(VMVarList) localVars;
	VMVarList vars;
	CharBuf* err;
	const VM* fallback;                 // Read vars and funcs from here if not found in the current VM
	void* ctx;
};

// XXX: For funcs that operate on a VM, if a failure code is returned, the VM is left in undefined state and the only valid call is DelVM

VM* NewVM(VM* fallback, void* ctx, const VMProg*);
void DelVM(VM*);
bool ExecVM(VM*, CharBuf* err);

VMProg* NewVMProg(void);
void DelVMProg(VMProg*);

bool VMPushScope(VM*, VMScopeFlags, const VMScopeParams*);
bool VMPopScope(VM*);

VMObjID VMNewObj(VM*, VMObjType, ...);
#define VMNewObjFromStrLit(V, S) VMNewObj((V), VMOBJ_STR, VMOBJSTRSTOR_STATIC, ("" S), sizeof(S) - 1)
#define VMNewObjFromDupStrLit(V, S) VMNewObj((V), VMOBJ_STR, VMOBJSTRSTOR_DUP, ("" S), sizeof(S) - 1)
#define VMDelObj VMDecObjRef
void VMIncObjRef(VM*, VMObjID);
void VMDecObjRef(VM*, VMObjID);
bool VMCatObj(VM*, VMCatObjFlags, VMObjID dest, VMObjID src);
bool VMCatStrToObj(VM*, VMCatObjFlags, VMObjID, VMObjStrStorType, const char* str, size_t len);
#define VMCatStrLitToObj(V, F, I, S) VMCatStrToObj((V), (F), (I), VMOBJSTRSTOR_STATIC, ("" S), sizeof(S) - 1)
VMObjID VMDupObj(VM*, VMObjID);
bool VMViewObj(VM*, VMViewObjFlags, VMObjID, VMObj*);
VMObjType VMGetRealObjType(const VM*, VMObjID);
bool VMIsObjTruthy(VM*, VMObjID);
VMObjID VMCollapseObj(VM*, VMObjID);

VMObjID VMSetVar(VM*, VMSetVarFlags, const char* name, uint32_t nameCrc, VMObjID);
void VMDelVar(VM*, const char* name, uint32_t nameCrc);
VMObjID VMGetVar(const VM*, const char* name, uint32_t nameCrc);

bool VMPush(VM*, VMPushFlags, VMObjID);
bool VMPushMulti(VM*, VMPushFlags, size_t ct, const VMObjID*);
VMObjID VMPop(VM*);

bool VMRaise(VM*, VMObjID name, VMObjID desc, size_t dataCt, const VMObjID* dataIds);
#define VMEzRaiseLit(V, F, N, D, DATCT, DATIDS) VMPrepRaise( \
	(V), (F), \
	VMNewObjFromStrLit((V), N), \
	VMNewObjFromStrLit((V), D), \
	(DATCT), (DATIDS) \
)

#endif
