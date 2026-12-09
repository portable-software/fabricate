#include "vm.h"

#include <stdarg.h>
#include <ctype.h>

// REM: Exc args MUST at least have $0, and $0 and $1 MUST be strings

static inline void FreeObj(VMObj*);
static inline void LinkCoWObj(VM*, VMObjID, VMObjID target);
static inline void LinkCoWObjEx(VM*, VMObjID, VMObjID target);
static inline bool UnCoWObj(VM*, VMObj*);
static inline void UnlinkCoWObj(VM*, VMObj*);
//static inline bool InvalObjCoWRefs(VM*, VMObj*);
static inline bool InvalObjCoWRefsWRange(VM*, VMObj*, size_t start, size_t end);

static const char* typeNames[VMOBJ__LAST + 1] = {
	"null",
	"string",
	"array",
	"stream",
	"cow"
};

typedef struct {
	uint_fast8_t isInval : 1;
	uint_fast8_t isSub : 1;
	uint_fast8_t isAdd : 1;
} IdxNumFlags;
typedef struct {
	uint_fast8_t isEmpty : 1;
	uint_fast8_t isRange : 1;
} IdxFlags;
typedef struct {
	IdxFlags flags;
	size_t start;
	size_t end;
} ParsedIdx;
static inline IdxNumFlags ParseIdx_GetNum(const char** strPtr, size_t* numOut) {
	IdxNumFlags flags;
	const char* str = *strPtr;
	char c = *str;
	if (c != '+') {
		if (c != '-') {
			flags = (IdxNumFlags){0};
			if (isdigit(c)) {
				isDig:;
				size_t num = c - '0';
				c = *++str;
				while (isdigit(c)) {
					size_t newNum = num * 10 + (c - '0');
					if (newNum > num) {
						num = newNum;
						c = *++str;
					} else {
						num = -1;
						do {c = *++str;} while (isdigit(c));
						break;
					}
				}
				*strPtr = str;
				*numOut = num;
			}
			return flags;
		} else {
			flags = (IdxNumFlags){.isSub = 1};
		}
	} else {
		flags = (IdxNumFlags){.isAdd = 1};
	}
	c = *++str;
	if (isdigit(c)) goto isDig;
	return (IdxNumFlags){.isInval = 1};
}
static bool ParseIdx(const char* str, size_t max, ParsedIdx* idxOut) {
	char c = *str;
	while (isspace(c)) {c = *++str;}
	if (c == '\0') {
		idxOut->flags = (IdxFlags){.isEmpty = 1};
		return true;
	}
	idxOut->flags = (IdxFlags){0};
	size_t start = 0;
	if (c != '.') {
		IdxNumFlags numFlags = ParseIdx_GetNum(&str, &start);
		if (numFlags.isInval || numFlags.isAdd) return false;
		c = *str;
		while (isspace(c)) {c = *++str;}
		if (c == '\0') {
			if (!numFlags.isSub) {
				if (start > max) start = -1;
			} else {
				if (!start) return false;
				--start;
				start = (start < max) ? max - start : (size_t)-1;
			}
			idxOut->start = start;
			return true;
		}
		if (!numFlags.isSub) {
			if (start > max) start = max;
		} else {
			if (!start) return false;
			--start;
			start = (start < max) ? max - start : 0;
		}
		idxOut->start = start;
		if (c != '.') return false;
	} else {
		idxOut->start = 0;
	}
	c = *++str;
	if (c != '.') return false;
	do {c = *++str;} while (isspace(c));
	size_t end = -1;
	IdxNumFlags numFlags = ParseIdx_GetNum(&str, &end);
	if (numFlags.isInval) return false;
	idxOut->flags.isRange = 1;
	if (!numFlags.isSub) {
		if (numFlags.isAdd) {
			size_t newEnd = end + start;
			end = (newEnd >= end) ? newEnd : (size_t)-1;
		}
		if (end > max) end = max;
	} else {
		if (!end) return false;
		--end;
		end = (end < max) ? max - end : 0;
	}
	idxOut->end = end;
	c = *str;
	while (isspace(c)) {c = *++str;}
	return (c == '\0');
}

#define SetErrStrLit(E, S) SetErrConstStr((E), ("" S), sizeof(S) - 1)

// FIXME: Check Dup()s and refcounting
// TODO: Reorganize for cache and branch prediction
bool ExecVM(VM* vm, CharBuf* err) {
	vm->err = err;

	VMScope* scope;
	const VMProg* data;
	const VMOp* op;

	VMObjID excObjIds[3];

	VMObjID objId;
	size_t objLen;
	size_t stackTop;

	while (1) {
		scope = &VLB_LAST(vm->scopes);
		data = vm->prog.data;
		op = &data->inst[vm->prog.pc++];
		switch ((VMOpCode)op->code) {
			case VMOP_HALT: {
				return true;
			}
			case VMOP_SCOPE: {
				if (vm->scopes.len >= (((size_t)1) << 20)) goto errRecLim; // TODO: Make configurable
				if (VMPushScope(
					vm,
					op->flags,
					&data->scopeParams[op->opnds.scope.params]
				)) break;
				goto fatal;
			}
			case VMOP_END: {
				if (VMPopScope(vm)) break;
				goto fatal;
			}
			case VMOP_UNWIND: {
				size_t count = op->opnds.unwind.count;
				for (size_t i = 0; i < count; ++i) {
					if (!VMPopScope(vm)) goto fatal;
				}
			} break;
			case VMOP_F2A: {
				size_t frame = VLB_LAST(vm->frames);
				size_t frameLen = vm->stack.len - frame;
				scope->flags &= ~VMSCOPE_FRAME;
				scope->flags |= VMSCOPE_ARGS;
				--vm->frames.len;
				VLB_ADD(vm->oldArgs, vm->args, 2, 1, goto fatal;);
				vm->args = (VMArgs){.argv = frame, .argc = frameLen};
			} break;
			case VMOP_JMP: {
				vm->prog.pc = data->lblTbl[op->opnds.jmp.labelId];
			} break;
			case VMOP_JNZ: {
				if (vm->outFlags.isTruthy) vm->prog.pc = data->lblTbl[op->opnds.jnz.labelId];
			} break;
			case VMOP_JZ: {
				if (!vm->outFlags.isTruthy) vm->prog.pc = data->lblTbl[op->opnds.jz.labelId];
			} break;
			case VMOP_CAT: {
				VMObjID objId = VLB_POP(vm->stack);
				if (VMCatObj(
					vm, VMCATOBJ_XFER | op->flags,
					vm->stack.data[vm->stack.len - 2], objId
				)) break;
				goto fatal;
			}
			case VMOP_PUSH: {
				push_null:
				objId = VMNewObj(vm, VMOBJ_NULL);
				push:
				if (objId == VMOBJID_INVAL) goto fatal;
				push_noCheck:
				VLB_ADD(vm->stack, objId, 2, 1, goto fatal;);
			} break;
			case VMOP_STR: {
				// FIXME: Check if VMOBJSTRSTOR_DUP can be turned into VMOBJSTRSTOR_STATIC
				objId = VMNewObj(vm, VMOBJ_STR, VMOBJSTRSTOR_DUP, data->strTbl + op->opnds.str.dataOff, op->opnds.str.dataLen);
				goto push;
			}
			case VMOP_VAR: {
				objId = VMGetVar(vm, data->strTbl + op->opnds.var.nameOff, op->opnds.var.nameCrc);
				if (objId == VMOBJID_INVAL) goto push_null;
				objId = VMDupObj(vm, objId);
				goto push;
			}
			case VMOP_ARGC: {
				char ctStr[21]; // A 64-bit unsigned decimal is 20 chars
				int len = sprintf(ctStr, "%zu", vm->args.argc);
				if (len < 0) goto fatal;
				objId = VMNewObj(vm, VMOBJ_STR, VMOBJSTRSTOR_DUP, ctStr, (size_t)len);
				goto push;
			}
			case VMOP_ARGV: {
				size_t i = op->opnds.argv.index;
				size_t argv = vm->args.argv;
				if (i < vm->args.argc) {
					objId = VMDupObj(vm, vm->stack.data[argv + i]);
					goto push_noCheck;
				}
				goto push_null;
			}
			case VMOP_ARGS: {
				size_t argc = vm->args.argc;
				size_t argv = vm->args.argv;
				objId = VMNewObj(vm, VMOBJ_ARR, argc);
				if (objId == VMOBJID_INVAL) goto fatal;
				VMObj* arr = &vm->objs.data[objId].obj;
				for (size_t i = 1; i < argc; ++i) {
					VMObjID dupObjId = VMDupObj(vm, vm->stack.data[argv + i]);
					if (dupObjId == VMOBJID_INVAL) goto fatal;
					arr->data.arr.elems.data[i] = dupObjId;
				}
				goto push_noCheck;
			}
			case VMOP_ARR: {
				size_t frame = VLB_LAST(vm->frames);
				size_t frameLen = vm->stack.len - frame;
				objId = VMNewObj(vm, VMOBJ_ARR, frameLen);
				if (objId == VMOBJID_INVAL) goto fatal;
				VMObj* arr = &vm->objs.data[objId].obj;
				for (size_t i = 0; i < frameLen; ++i) {
					arr->data.arr.elems.data[i] = vm->stack.data[frame + i];
				}
				scope->flags &= ~VMSCOPE_FRAME;
				vm->stack.len = frame + 1;
				vm->stack.data[frame] = objId;
				if (VMPopScope(vm)) goto push_noCheck;
				goto fatal;
			}
			case VMOP_COLL: {
				// TODO
			} break;
			case VMOP_EXPAND: {
				stackTop = vm->stack.len - 1;
				objId = vm->stack.data[stackTop];
				VMObj arr;
				VMViewObj(vm, 0, objId, &arr);
				if (arr.type != VMOBJ_ARR) break;
				if (!arr.data.arr.elems.len) break;
				VLB_EXPANDBY(vm->stack, arr.data.arr.elems.len - 1, 2, 1, goto fatal;);
				for (size_t i = 0; i < arr.data.arr.elems.len; ++i) {
					VMObjID dupObjId = VMDupObj(vm, arr.data.arr.elems.data[i]);
					if (dupObjId == VMOBJID_INVAL) goto fatal;
					vm->stack.data[stackTop + i] = dupObjId;
				}
				VMDelObj(vm, objId);
			} break;
			case VMOP_INDEX: {
				// TODO?: Allow indexing streams
				// TODO?: Add ability to reverse
				VMObjID strObjId = VLB_POP(vm->stack);
				VMObj strObj;
				if (!VMViewObj(vm, VMVIEWOBJ_CSTR, strObjId, &strObj)) goto fatal;
				const char* str = strObj.data.str.text.data;
				stackTop = vm->stack.len - 1;
				objId = vm->stack.data[stackTop];
				VMObj obj;
				VMViewObj(vm, 0, objId, &obj); // No check here because it can only fail if VMVIEWOBJ_CSTR is used
				VMObjID newObjId;
				ParsedIdx idx;
				if (obj.type == VMOBJ_ARR) {
					objLen = obj.data.str.text.len;
				} else if (obj.type == VMOBJ_STR) {
					objLen = obj.data.arr.elems.len;
				} else {
					while (isspace(*str)) {++str;}
					if (*str == '\0') goto len;
					VMDelObj(vm, strObjId);
					excObjIds[2] = objId;
					goto excNotIdxbl;
				}
				--objLen;
				if (!ParseIdx(str, objLen, &idx)) {
					VMDelObj(vm, objId);
					excObjIds[2] = strObjId;
					goto excBadIdx;
				}
				if (idx.flags.isEmpty) {
					++objLen;
					goto len_putObjLenAndDelObj;
				}
				if (objLen) {
					if (!idx.flags.isRange) {
						if (idx.start == (size_t)-1) goto index_mkNull;
						if (obj.type == VMOBJ_ARR) {
							newObjId = VMDupObj(vm, obj.data.arr.elems.data[idx.start]);
						} else {
							newObjId = VMNewObj(
								vm, VMOBJ_STR,
								VMOBJSTRSTOR_DUP, obj.data.str.text.data + idx.start, (size_t)1
							);
						}
					} else {
						if (idx.end > idx.start) {
							register size_t tmp = idx.start;
							idx.start = idx.end;
							idx.end = tmp;
						}
						newObjId = VMNewObj(vm, VMOBJ_COW, objId, idx.start, idx.end);
					}
				} else {
					if (!idx.flags.isRange) {
						index_mkNull:
						newObjId = VMNewObj(vm, VMOBJ_NULL);
					} else if (obj.type == VMOBJ_ARR) {
						newObjId = VMNewObj(vm, VMOBJ_ARR, (size_t)0);
					} else {
						newObjId = VMNewObj(vm, VMOBJ_STR, -1);
					}
				}
				if (newObjId == VMOBJID_INVAL) goto fatal;
				vm->stack.data[stackTop] = newObjId;
				VMDelObj(vm, objId);
				VMDelObj(vm, strObjId);
			} break;
			case VMOP_LEN: {
				stackTop = vm->stack.len - 1;
				objId = vm->stack.data[stackTop];
				len:
				VMObj obj;
				VMViewObj(vm, 0, objId, &obj);
				char lenStr[21];
				switch (obj.type) {
					case VMOBJ_STR:
						objLen = obj.data.str.text.len;
						break;
					case VMOBJ_ARR:
						objLen = obj.data.arr.elems.len;
						break;
					default:
						VMDelObj(vm, objId);
						objId = VMNewObj(vm, VMOBJ_NULL);
						goto len_put;
				}
				len_putObjLenAndDelObj:
				int len = sprintf(lenStr, "%zu", objLen);
				if (len < 0) goto fatal;
				VMDelObj(vm, objId);
				objId = VMNewObj(vm, VMOBJ_STR, VMOBJSTRSTOR_DUP, lenStr, (size_t)len);
				len_put:
				if (objId == VMOBJID_INVAL) goto fatal;
				vm->stack.data[stackTop] = objId;
			} break;
			case VMOP_SETVAR: {
				objId = VMSetVar(
					vm, VMSETVAR_XFER | op->flags,
					data->strTbl + op->opnds.setVar.nameOff, op->opnds.setVar.nameCrc,
					VLB_POP(vm->stack)
				);
				if (objId == VMOBJID_INVAL) goto fatal;
				vm->outFlags.isTruthy = VMIsObjTruthy(vm, objId);
			} break;
			case VMOP_SETELEM: {
				// TODO?: Allow writing to streams
				// TODO?: Add ability to set ranges
				// TODO?: Allow setting chars in strings
				objId = VMGetVar(vm, data->strTbl + op->opnds.setElem.nameOff, op->opnds.setElem.nameCrc);
				size_t frame = VLB_LAST(vm->frames);
				size_t frameEnd = vm->stack.len - 1;
				size_t depth = frame;
				VMObjID strObjId;
				ParsedIdx idx;
				size_t max;
				while (1) {
					VMObj obj;
					VMViewObj(vm, 0, objId, &obj);
					if (obj.type == VMOBJ_ARR) {
						max = obj.data.arr.elems.len;
					} else {
						excObjIds[2] = objId;
						goto setElem_errNotIdxbl;
					}
					strObjId = vm->stack.data[depth];
					VMObj strObj;
					if (!VMViewObj(vm, VMVIEWOBJ_CSTR, strObjId, &strObj)) goto fatal;
					const char* str = strObj.data.str.text.data;
					--max;
					if (!ParseIdx(str, max, &idx) || idx.flags.isEmpty || idx.flags.isRange) goto setElem_errBadIdx;
					if (depth == frameEnd) break;
					++depth;
					if (max && idx.start != (size_t)-1) {
						objId = obj.data.arr.elems.data[idx.start];
					} else {
						goto setElem_errNotIdxbl_null;
					}
				}
				if (!VMPopScope(vm)) goto fatal;
				if (max && idx.start != (size_t)-1) {
					VMObj* obj = &vm->objs.data[objId].obj;
					VMDelObj(vm, obj->data.arr.elems.data[idx.start]);
					obj->data.arr.elems.data[idx.start] = VLB_POP(vm->stack);
					InvalObjCoWRefsWRange(vm, obj, idx.start, idx.start);
					break;
				}

				setElem_errNotIdxbl_null:
				excObjIds[2] = VMNewObj(vm, VMOBJ_NULL);
				setElem_errNotIdxbl:
				if (!VMPopScope(vm)) goto fatal;
				VMDelObj(vm, VLB_POP(vm->stack));
				goto excNotIdxbl;

				setElem_errBadIdx:
				if (!VMPopScope(vm)) goto fatal;
				VMDelObj(vm, VLB_POP(vm->stack));
				excObjIds[2] = strObjId;
				goto excBadIdx;
			}
			case VMOP_CALL: {
				size_t frame = VLB_LAST(vm->frames);
				size_t frameLen = vm->stack.len - frame;
				VMCallFlags flags = 0;
				if (!(scope->flags & VMSCOPE_OUTPUT)) flags |= VMCALL_SILENT;
				objId = VMOBJID_INVAL;
				VMCallRet retCode = op->opnds.call.ptr(
					vm, flags,
					frameLen, vm->stack.data + frame,
					op->opnds.call.ctx, &objId
				);
				switch (retCode & VMCALLRET_STATUSMASK) {
					case VMCALLRET_OK:
						vm->outFlags.isTruthy = VMIsObjTruthy(vm, objId);
						break;
					case VMCALLRET_TRUTHY:
						vm->outFlags.isTruthy = 1;
						break;
					case VMCALLRET_FALSY:
						vm->outFlags.isTruthy = 0;
						break;
					case VMCALLRET_RAISE: goto reEnter;
					case VMCALLRET_FATAL: goto fatal;
				}
				vm->outFlags.anyTruthy |= vm->outFlags.isTruthy;
				if (!(retCode & VMCALLRET_KEEPSCOPE) && !VMPopScope(vm)) goto fatal;
				if (!(flags & VMCALL_SILENT)) goto push_noCheck;
				if (objId != VMOBJID_INVAL) VMDelObj(vm, objId);
			} break;
			case VMOP_SETSRC: {
				vm->srcId = op->opnds.setSrc.srcId;
			} break;
		}
		reEnter:;
	}

	fatal:
	CBAddStrLit(err, ERR_INT);
	return false;

	errRecLim:
	CBAddStrLit(err, "Recursion limit reached");
	return false;

	excBadIdx:
	if (VMRaise(
		vm,
		VMNewObjFromStrLit(vm, "BADIDX"),
		VMNewObjFromStrLit(vm, "Malformed index or range"),
		0, NULL
	)) goto reEnter;
	goto fatal;

	excNotIdxbl:
	if ((excObjIds[0] = VMNewObjFromDupStrLit(vm, "Object of type ")) == VMOBJID_INVAL) goto fatal;
	{
		const char* const str = typeNames[VMGetRealObjType(vm, objId)];
		const size_t len = strlen(str);
		if (!VMCatStrToObj(vm, 0, excObjIds[0], VMOBJSTRSTOR_STATIC, str, len)) goto fatal;
	}
	if (!VMCatStrLitToObj(vm, 0, excObjIds[0], " is not indexable")) goto fatal;
	if (VMRaise(
		vm,
		VMNewObjFromStrLit(vm, "NOTIDXBL"),
		excObjIds[0],
		0, NULL
	)) goto reEnter;
	goto fatal;
}

VM* NewVM(VM* fallback, void* ctx, const VMProg* prog) {
	VM* vm = malloc(sizeof(*vm));
	if (!vm) goto fatal;

	vm->prog = (VMProgState){.data = prog};
	vm->outFlags = (VMOutFlags){0};
	vm->args = (VMArgs){0};

	VLB_INIT(vm->objs, 32, goto fatal2;);
	vm->objs.firstFree = -1;
	VLB_INIT(vm->stack, 32, goto fatal3;);
	VLB_INIT(vm->scopes, 32, goto fatal4;);
	VLB_INIT(vm->frames, 16, goto fatal5;);
	VLB_INIT(vm->oldOutFlags, 8, goto fatal6;);
	VLB_INIT(vm->oldProgs, 4, goto fatal7;);
	VLB_INIT(vm->oldArgs, 4, goto fatal8;);
	VLB_INIT(vm->oldSrcIds, 4, goto fatal9;);
	VLB_INIT(vm->vars, 16, goto fatal10;);
	vm->vars.firstFree = -1;
	vm->fallback = fallback;
	vm->ctx = ctx;

	vm->scopes.len = 1;
	VMScope* scope = &vm->scopes.data[0];
	scope->flags = VMSCOPE_PROG | VMSCOPE_VARS | VMSCOPE_ENDVARS | VMSCOPE_SRCLOC | VMSCOPE_DISOUT;

	vm->localVars.len = 1;
	VLB_ZINIT(vm->localVars.data[0]);
	vm->localVars.data[0].firstFree = -1;

	return vm;

	fatal10:
	VLB_FREE(vm->oldSrcIds);
	fatal9:
	VLB_FREE(vm->oldArgs);
	fatal8:
	VLB_FREE(vm->oldProgs);
	fatal7:
	VLB_FREE(vm->oldOutFlags);
	fatal6:
	VLB_FREE(vm->frames);
	fatal5:
	VLB_FREE(vm->scopes);
	fatal4:
	VLB_FREE(vm->stack);
	fatal3:
	VLB_FREE(vm->objs);
	fatal2:
	free(vm);
	fatal:
	return NULL;
}
void DelVM(VM* vm) {
	(void)vm;
	// TODO
}

bool VMPushScope(VM* vm, VMScopeFlags flags, const VMScopeParams* params) {
	VMScope* prevScope = &VLB_LAST(vm->scopes);
	VMScope* scope;
	VLB_NEXTPTR(vm->scopes, scope, 2, 1, return false;);

	if (!(flags & VMSCOPE_SETOUT)) flags |= prevScope->flags & VMSCOPE_OUTPUT;

	scope->flags = flags;

	if (flags & VMSCOPE_PROG) {
		VLB_ADD(vm->oldProgs, vm->prog, 2, 1, return false;);
		vm->prog = params->prog;
	}
	if (flags & VMSCOPE_FRAME) {
		VLB_ADD(vm->frames, vm->stack.len, 2, 1, return false;);
	}
	if (flags & VMSCOPE_VARS) {
		VMVarList* localVars;
		VLB_NEXTPTR(vm->localVars, localVars, 2, 1, return false;);
		VLB_ZINIT(*localVars);
		localVars->firstFree = -1;
	}
	if (flags & VMSCOPE_OUTFLAGS) {
		VLB_ADD(vm->oldOutFlags, vm->outFlags, 2, 1, return false;);
		vm->outFlags = (VMOutFlags){0};
	}
	if (flags & VMSCOPE_SRCLOC) {
		VLB_ADD(vm->oldSrcIds, vm->srcId, 2, 1, return false;);
	}

	if (flags & VMSCOPE_CTX) {
		scope->ctx = params->ctx;
	}
	if (flags & VMSCOPE_EXC) {
		scope->excLblId = params->excLblId;
	}

	return true;
}
bool VMPopScope(VM* vm) {
	VMScope* scope = &VLB_POP(vm->scopes);
	VMScopeFlags flags = scope->flags;

	if (flags & VMSCOPE_PROG) {
		vm->prog = VLB_POP(vm->oldProgs);
	}
	if (flags & VMSCOPE_FRAME) {
		size_t len = vm->stack.len;
		for (size_t i = VLB_POP(vm->frames); i < len; ++i) {
			VMDelObj(vm, vm->stack.data[i]);
		}
	}
	if (flags & VMSCOPE_VARS) {
		VMVarList* localVars = &VLB_POP(vm->localVars);
		size_t len = localVars->len - 1;
		for (size_t i = 0; i < len; ++i) {
			VMVar* var = &localVars->data[i].var;
			if (!var->name) continue;
			VMDelObj(vm, var->objId);
			free(var->name);
		}
	}
	if (flags & VMSCOPE_OUTFLAGS) {
		VMOutFlags outFlags = VLB_POP(vm->oldOutFlags);
		vm->outFlags.isTruthy |= outFlags.anyTruthy;
		vm->outFlags.anyTruthy |= vm->outFlags.isTruthy;
	}
	if (flags & VMSCOPE_SRCLOC) {
		vm->srcId = VLB_POP(vm->oldSrcIds);
	}

	return true;
}

bool VMPush(VM* vm, VMPushFlags flags, VMObjID objId) {
	if (!(flags & VMPUSH_XFER)) ++vm->objs.data[objId].obj.refCount;
	VLB_ADD(vm->stack, objId, 2, 1, return false;);
	return true;
}
bool VMPushMulti(VM* vm, VMPushFlags flags, size_t ct, const VMObjID* objIds) {
	if (!(flags & VMPUSH_XFER)) {
		for (size_t i = 0; i < ct; ++i) {
			++vm->objs.data[objIds[i]].obj.refCount;
		}
	}
	size_t base = vm->stack.len;
	VLB_EXPANDBY(vm->stack, ct, 2, 1, return false;);
	memcpy(vm->stack.data + base, objIds, ct * sizeof(*objIds));
	return true;
}
VMObjID VMPop(VM* vm) {
	return VLB_POP(vm->stack);
}

static inline size_t FindVar(const VMVarList* varList, const char* name, uint32_t nameCrc) {
	register size_t len = varList->len;
	for (size_t i = 0; i < len; ++i) {
		VMVar* var = &varList->data[i].var;
		if (!var->name) continue;
		if (var->nameCrc == nameCrc && !strcmp(var->name, name)) return i;
	}
	return -1;
}
static inline size_t FindVarAndList(VM* vm, const char* name, uint32_t nameCrc, VMVarList** varListOut) {
	VMVarList* varList;
	size_t varId;
	{
		size_t varListIdx = vm->localVars.len;
		size_t scopeIdx = vm->scopes.len;
		while (1) {
			VMScopeFlags scopeFlags = vm->scopes.data[--scopeIdx].flags;
			if (!(scopeFlags & VMSCOPE_VARS)) continue;
			varList = &vm->localVars.data[--varListIdx];
			varId = FindVar(varList, name, nameCrc);
			if (varId != (size_t)-1) goto ret;
			if (!scopeIdx /*|| !varListIdx*/ || scopeFlags & VMSCOPE_ENDVARS) break;
		}
	}
	varList = &vm->vars; // FIXME: Handle fallbacks
	varId = FindVar(varList, name, nameCrc);
	if (varId == (size_t)-1) return -1;
	ret:
	*varListOut = varList;
	return varId;
}
VMObjID VMSetVar(VM* vm, VMSetVarFlags flags, const char* name, uint32_t nameCrc, VMObjID objId) {
	VMVarList* varList;
	size_t varId = FindVarAndList(vm, name, nameCrc, &varList);
	VMVar* var;
	VMObjID catObjId;
	if (varId != (size_t)-1) {
		var = &varList->data[varId].var;
		if (flags & VMSETVAR_COND && VMGetRealObjType(vm, var->objId) != VMOBJ_NULL) {
			if (flags & VMSETVAR_XFER) VMDelObj(vm, objId);
			return var->objId;
		}
		if (!(flags & VMSETVAR_APPEND)) {
			VMDelObj(vm, var->objId);
			finishSet:
			if (!(flags & VMSETVAR_XFER)) ++vm->objs.data[objId].obj.refCount;
			var->objId = objId;
			return objId;
		}
		catObjId = var->objId;
		finishAppend:
		if (!VMCatObj(vm, (!(flags & VMSETVAR_XFER)) ? 0 : VMCATOBJ_XFER, catObjId, objId)) return VMOBJID_INVAL;
		return catObjId;
	}
	varList = (!(flags & VMSETVAR_LOCAL)) ? &vm->vars : &VLB_LAST(vm->localVars);
	if (varList->firstFree != (size_t)-1) {
		varId = varList->firstFree;
		var = &varList->data[varId].var;
		varList->firstFree = varList->data[varId].nextFree;
	} else {
		varId = varList->len;
		VMLIST_NEXTPTR(*varList, var, var, 2, 1, return VMOBJID_INVAL;);
	}
	char* dupName = DupStr(name);
	if (!dupName) return VMOBJID_INVAL;
	var->name = dupName;
	var->nameCrc = nameCrc;
	if (!(flags & VMSETVAR_APPEND)) goto finishSet;
	catObjId = VMNewObj(vm, VMOBJ_NULL);
	if (catObjId != VMOBJID_INVAL) goto finishAppend;
	return VMOBJID_INVAL;
}
void VMDelVar(VM* vm, const char* name, uint32_t nameCrc) {
	VMVarList* varList;
	size_t varId = FindVarAndList(vm, name, nameCrc, &varList);
	if (varId == (size_t)-1) return;
	VMVar* var = &varList->data[varId].var;
	VMDelObj(vm, var->objId);
	free(var->name);
	var->name = NULL;
	varList->data[varId].nextFree = varList->firstFree;
	varList->firstFree = varId;
}
VMObjID VMGetVar(const VM* vm, const char* name, uint32_t nameCrc) {
	const VMVarList* varList;
	size_t varId = FindVarAndList((VM*)vm, name, nameCrc, (VMVarList**)&varList);
	if (varId == (size_t)-1) return VMOBJID_INVAL;
	return varList->data[varId].var.objId;
}

static inline VMObjID NextObjSlot(VM* vm) {
	VMObjID objId;
	if (vm->objs.firstFree != (size_t)-1) {
		objId = vm->objs.firstFree;
		vm->objs.firstFree = vm->objs.data[objId].nextFree;
	} else {
		objId = vm->objs.len;
		VLB__EXP(vm->objs, 2, 1, ++vm->objs.len, return VMOBJID_INVAL;);
	}
	return objId;
}
VMObjID VMNewObj(VM* vm, VMObjType type, ...) {
	VMObjID objId = NextObjSlot(vm);
	if (objId == VMOBJID_INVAL) return VMOBJID_INVAL;
	VMObj* obj = &vm->objs.data[objId].obj;
	va_list va;
	obj->type = type;
	obj->refCount = 1;
	obj->firstCowId = VMOBJID_INVAL;
	if (type == VMOBJ_NULL) return objId;
	va_start(va, type);
	switch (type) {
		#ifndef NDEBUG /* silence a warning */
		case VMOBJ_NULL:
		#endif
		case VMOBJ_STR: {
			int strStor = va_arg(va, int);
			if (strStor >= 0) {
				char* str = va_arg(va, char*);
				size_t len = va_arg(va, size_t);
				switch ((VMObjStrStorType)strStor) {
					case VMOBJSTRSTOR_STATIC: {
						obj->data.str.text.data = str;
						obj->data.str.text.len = len;
						obj->data.str.ro = 1;
					} break;
					case VMOBJSTRSTOR_XFER: {
						obj->data.str.text.data = str;
						obj->data.str.text.len = len;
						obj->data.str.text.size = obj->data.str.text.len;
						obj->data.str.ro = 0;
					} break;
					case VMOBJSTRSTOR_DUP: {
						VLB_ZINIT(obj->data.str.text);
						VLB_EXPANDTO(obj->data.str.text, len, 2, 1, return VMOBJID_INVAL;);
						memcpy(obj->data.str.text.data, str, len);
						obj->data.str.ro = 0;
					} break;
				}
			} else {
				VLB_ZINIT(obj->data.str.text);
				obj->data.str.ro = 0;
			}
		} break;
		case VMOBJ_ARR: {
			VLB_ZINIT(obj->data.arr.elems);
			size_t len = va_arg(va, size_t);
			if (!len) break;
			VLB_EXPANDTO(obj->data.arr.elems, len, 2, 1, return VMOBJID_INVAL;);
		} break;
		case VMOBJ_STREAM: {
			obj->data.stream = va_arg(va, IOStream*);
		} break;
		case VMOBJ_COW: {
			VMObjID tgtObjId = va_arg(va, VMObjID);
			obj->data.cow.start = va_arg(va, size_t);
			obj->data.cow.end = va_arg(va, size_t);
			LinkCoWObjEx(vm, objId, tgtObjId);
		} break;
	}
	va_end(va);
	return objId;
}
VMObjID VMDupObj(VM* vm, VMObjID tgtObjId) {
	VMObjID objId = NextObjSlot(vm);
	if (objId == VMOBJID_INVAL) return VMOBJID_INVAL;
	VMObj* obj = &vm->objs.data[objId].obj;
	VMObj* tgtObj = &vm->objs.data[tgtObjId].obj;
	obj->refCount = 1;
	obj->firstCowId = VMOBJID_INVAL;
	register size_t max;
	switch (tgtObj->type) {
		case VMOBJ_NULL:
			mkNull:
			obj->type = VMOBJ_NULL;
			return objId;
		case VMOBJ_STR:
			max = tgtObj->data.str.text.len;
			if (!max) goto mkNull;
			--max;
			obj->data.cow.start = 0;
			obj->data.cow.end = max;
			break;
		case VMOBJ_ARR:
			max = tgtObj->data.arr.elems.len;
			if (!max) goto mkNull;
			--max;
			obj->data.cow.start = 0;
			obj->data.cow.end = max;
			break;
		case VMOBJ_STREAM:
			break;
		case VMOBJ_COW:
			tgtObjId = tgtObj->data.cow.objId;
			obj->data.cow.start = tgtObj->data.cow.start;
			obj->data.cow.end = tgtObj->data.cow.end;
			break;
	}
	obj->type = VMOBJ_COW;
	LinkCoWObj(vm, objId, tgtObjId);
	return objId;
}
static inline void FreeObj(VMObj* obj) {
	switch (obj->type) {
		case VMOBJ_STR:
			if (!obj->data.str.ro) free(obj->data.str.text.data);
			break;
		case VMOBJ_ARR:
			VLB_FREE(obj->data.arr.elems);
			break;
		case VMOBJ_STREAM:
			//IODelStream(obj->data.stream);
			break;
		case VMOBJ_NULL:
		case VMOBJ_COW:
			break;
	}
}
static inline void UnlinkObj(VM* vm, VMObjID objId) {
	VMObj* obj = &vm->objs.data[objId].obj;
	FreeObj(obj);
	vm->objs.data[objId].nextFree = vm->objs.firstFree;
	vm->objs.firstFree = objId;
}
void VMIncObjRef(VM* vm, VMObjID objId) {
	++vm->objs.data[objId].obj.refCount;
}
void VMDecObjRef(VM* vm, VMObjID objId) {
	again:;
	VMObj* obj = &vm->objs.data[objId].obj;
	--obj->refCount;
	if (obj->refCount == 1 && obj->firstCowId != VMOBJID_INVAL) {
		// TODO: Attempt transfer from tgt to cow
		return;
	}
	if (obj->refCount) return;
	switch (obj->type) {
		case VMOBJ_ARR: {
			size_t resume = 0;
			obj->data.arr.freeRet = VMOBJID_INVAL;
			arr_again:
			size_t arrLen = obj->data.arr.elems.len;
			for (size_t i = resume; i < arrLen; ++i) {
				VMObjID elemId = obj->data.arr.elems.data[i];
				VMObj* elem = &vm->objs.data[elemId].obj;
				if (elem->type != VMOBJ_ARR) {
					VMDelObj(vm, elemId);
				} else if (!--elem->refCount) {
					elem->data.arr.freeRet = objId;
					elem->data.arr.freeRetIndex = i;
					objId = elemId;
					obj = elem;
					goto arr_again;
				}
			}
			if (obj->data.arr.freeRet == VMOBJID_INVAL) break;
			objId = obj->data.arr.freeRet;
			resume = obj->data.arr.freeRetIndex;
			obj = &vm->objs.data[objId].obj;
			goto arr_again;
		}
		case VMOBJ_COW:
			objId = obj->data.cow.objId;
			UnlinkCoWObj(vm, obj);
			UnlinkObj(vm, objId);
			goto again;
		case VMOBJ_NULL:
		case VMOBJ_STR:
		case VMOBJ_STREAM:
			break;
	}
	UnlinkObj(vm, objId);
}

bool VMCatObj(VM* vm, VMCatObjFlags flags, VMObjID dstObjId, VMObjID srcObjId) {
	// TODO
	return false;
}
bool VMCatStrToObj(VM* vm, VMCatObjFlags flags, VMObjID objId, VMObjStrStorType strStor, const char* str, size_t len) {
	// TODO
	return false;
}

bool VMViewObj(VM* vm, VMViewObjFlags flags, VMObjID origObjId, VMObj* out) {
	size_t off = 0, len = (size_t)-1;
	VMObjID objId = origObjId;
	again:
	VMObj* obj = &vm->objs.data[objId].obj;
	switch (obj->type) {
		case VMOBJ_NULL:
			break;
		case VMOBJ_STR:
			if (flags & VMVIEWOBJ_CSTR) goto cstr;
			if (len > obj->data.str.text.len) len = obj->data.str.text.len;
			out->data.str.text.data = obj->data.str.text.data + off;
			out->data.str.text.len = len;
			break;
		case VMOBJ_ARR:
			if (len > obj->data.arr.elems.len) len = obj->data.arr.elems.len;
			out->data.arr.elems.data = obj->data.arr.elems.data + off;
			out->data.arr.elems.len = len;
			break;
		case VMOBJ_STREAM:
			out->data.stream = obj->data.stream;
			break;
		case VMOBJ_COW:
			off = obj->data.cow.start;
			len = obj->data.cow.end - off + 1;
			objId = obj->data.cow.objId;
			goto again;
	}
	out->type = obj->type;
	return true;

	cstr:
	if (objId == origObjId) {
		cstr_term:
		if (!CBNullTerm(&obj->data.str.text)) return false;
		out->data.str.text.data = obj->data.str.text.data;
		out->data.str.text.len = obj->data.str.text.len;
		return true;
	}
	obj = &vm->objs.data[origObjId].obj;
	if (UnCoWObj(vm, obj)) goto cstr_term;
	return false;
}

VMObjType VMGetRealObjType(const VM* vm, VMObjID objId) {
	VMObj* obj = &vm->objs.data[objId].obj;
	if (obj->type != VMOBJ_COW) return obj->type;
	return vm->objs.data[obj->data.cow.objId].obj.type;
}
bool VMIsObjTruthy(VM* vm, VMObjID objId) {
	VMObj obj;
	VMViewObj(vm, 0, objId, &obj);
	switch (obj.type) {
		default:           return false;
		case VMOBJ_STR:    return !!obj.data.str.text.len;
		case VMOBJ_ARR:    return !!obj.data.arr.elems.len;
		case VMOBJ_STREAM: return true;
	}
}
VMObjID VMCollapseObj(VM* vm, VMObjID objId) {
	VMObjType type = VMGetRealObjType(vm, objId);
	if (type == VMOBJ_STR) return VMDupObj(vm, objId);
	VMObjID strObjId = VMNewObj(vm, VMOBJ_STR, -1);
	if (type != VMOBJ_ARR) {
		if (VMCatObj(vm, 0, strObjId, objId)) return strObjId;
		return VMOBJID_INVAL;
	}

	VMObj* obj = &vm->objs.data[objId].obj;
	size_t resume = 0;
	obj->data.arr.freeRet = VMOBJID_INVAL;
	again:
	size_t arrLen = obj->data.arr.elems.len;
	for (size_t i = resume; i < arrLen; ++i) {
		VMObjID elemId = obj->data.arr.elems.data[i];
		VMObj* elem = &vm->objs.data[elemId].obj;
		if (elem->type != VMOBJ_ARR) {
			if (!VMCatObj(vm, 0, strObjId, elemId)) return false;
		} else {
			elem->data.arr.freeRet = objId;
			elem->data.arr.freeRetIndex = i;
			objId = elemId;
			obj = elem;
			goto again;
		}
	}
	if (obj->data.arr.freeRet == VMOBJID_INVAL) return true;
	objId = obj->data.arr.freeRet;
	resume = obj->data.arr.freeRetIndex;
	obj = &vm->objs.data[objId].obj;
	goto again;
}

static inline void LinkCoWObj(VM* vm, VMObjID objId, VMObjID tgtObjId) {
	VMObj* obj = &vm->objs.data[objId].obj;
	VMObj* tgtObj = &vm->objs.data[tgtObjId].obj;
	obj->data.cow.objId = tgtObjId;
	VMObjID nextObjId = tgtObj->firstCowId;
	obj->data.cow.nextCowId = nextObjId;
	obj->data.cow.prevCowId = VMOBJID_INVAL;
	++tgtObj->refCount;
	tgtObj->firstCowId = objId;
	if (nextObjId == VMOBJID_INVAL) return;
	vm->objs.data[nextObjId].obj.data.cow.prevCowId = objId;
}
static inline void LinkCoWObjEx(VM* vm, VMObjID objId, VMObjID tgtObjId) {
	VMObj* obj = &vm->objs.data[objId].obj;
	VMObj* tgtObj = &vm->objs.data[tgtObjId].obj;
	if (tgtObj->type == VMOBJ_COW) {
		tgtObjId = tgtObj->data.cow.objId;
		tgtObj = &vm->objs.data[tgtObjId].obj;
		size_t start = tgtObj->data.cow.start;
		obj->data.cow.start += start;
		obj->data.cow.end += start;
	}
	obj->data.cow.objId = tgtObjId;
	VMObjID nextObjId = tgtObj->firstCowId;
	obj->data.cow.nextCowId = nextObjId;
	obj->data.cow.prevCowId = VMOBJID_INVAL;
	++tgtObj->refCount;
	tgtObj->firstCowId = objId;
	if (nextObjId == VMOBJID_INVAL) return;
	vm->objs.data[nextObjId].obj.data.cow.prevCowId = objId;
}
static inline bool CoWObjToObj(VM* vm, VMObj* obj) {
	VMObjID tgtObjId = obj->data.cow.objId;
	VMObj* tgtObj = &vm->objs.data[tgtObjId].obj;
	size_t off = obj->data.cow.start;
	size_t len = obj->data.cow.end - off + 1;
	obj->type = tgtObj->type;
	switch (tgtObj->type) {
		case VMOBJ_STR: {
			VLB_ZINIT(obj->data.str.text);
			VLB_EXPANDTO(obj->data.str.text, len, 2, 1, return false;);
			memcpy(obj->data.str.text.data, tgtObj->data.str.text.data + off, len);
			obj->data.str.ro = 0;
		} break;
		case VMOBJ_ARR: {
			VLB_ZINIT(obj->data.arr.elems);
			VLB_EXPANDTO(obj->data.arr.elems, len, 2, 1, return false;);
			for (size_t i = 0; i < len; ++i) {
				VMObjID dupObjId = VMDupObj(vm, tgtObj->data.arr.elems.data[off + i]);
				if (dupObjId == VMOBJID_INVAL) return false;
				obj->data.arr.elems.data[i] = dupObjId;
			}
		} break;
		default: return false;
	}
	VMDelObj(vm, tgtObjId);
	return true;
}
static inline void UnlinkCoWObj(VM* vm, VMObj* obj) {
	VMObjID nextCowId = obj->data.cow.nextCowId;
	VMObjID prevCowId = obj->data.cow.prevCowId;
	if (prevCowId != VMOBJID_INVAL) {
		vm->objs.data[prevCowId].obj.data.cow.nextCowId = nextCowId;
	} else {
		vm->objs.data[obj->data.cow.objId].obj.firstCowId = nextCowId;
	}
	if (nextCowId != VMOBJID_INVAL) {
		vm->objs.data[nextCowId].obj.data.cow.prevCowId = prevCowId;
	}
}
static inline bool UnCoWObj(VM* vm, VMObj* obj) {
	UnlinkCoWObj(vm, obj);
	return CoWObjToObj(vm, obj);
}
#if 0
static inline bool InvalObjCoWRefs(VM* vm, VMObj* obj) {
	VMObjID cowObjId = obj->firstCowId;
	obj->firstCowId = VMOBJID_INVAL;
	while (1) {
		if (cowObjId == VMOBJID_INVAL) return true;
		VMObj* cowObj = &vm->objs.data[cowObjId].obj;
		cowObjId = cowObj->data.cow.nextCowId;
		if (!CoWObjToObj(vm, cowObj)) return false;
	}
}
#endif
static inline bool InvalObjCoWRefsWRange(VM* vm, VMObj* obj, size_t start, size_t end) {
	VMObjID cowObjId = obj->firstCowId;
	while (1) {
		if (cowObjId == VMOBJID_INVAL) return true;
		VMObj* cowObj = &vm->objs.data[cowObjId].obj;
		cowObjId = cowObj->data.cow.nextCowId;
		size_t cowStart = cowObj->data.cow.start;
		size_t cowEnd = cowObj->data.cow.end;
		if (end >= cowStart && start <= cowEnd && !UnCoWObj(vm, cowObj)) return false;
	}
}

static VMObjID SrcLocToObj(VM* vm, const VMProg* prog, size_t srcId) {
	VMObjID strObjId = VMNewObj(vm, VMOBJ_STR, -1);
	if (strObjId == VMOBJID_INVAL) return VMOBJID_INVAL;
	CharBuf* text = &vm->objs.data[strObjId].obj.data.str.text;
	const VMSrcLoc* loc = &prog->srcTbl[srcId];
	if (!CBAddStr(text, prog->strTbl + loc->nameOff)) return VMOBJID_INVAL;
	if (loc->line) {
		char tmpStr[11]; // FIXME?: Handle possible case of 64-bit unsigned
		if (!CBAddChar(text, ':')) return VMOBJID_INVAL;
		int len = sprintf(tmpStr, "%u", loc->line);
		if (len < 0) return VMOBJID_INVAL;
		CBAddPartStr(text, tmpStr, len);
		if (loc->col) {
			if (!CBAddChar(text, ':')) return VMOBJID_INVAL;
			len = sprintf(tmpStr, "%u", loc->col);
			if (len < 0) return VMOBJID_INVAL;
			CBAddPartStr(text, tmpStr, len);
		}
	}
	return strObjId;
}

static bool RaisePrintExc(VM* vm, VMObjID nameObjId, VMObjID descObjId, VMObjID srcInfoObjId, CharBuf* err) {
	VMObj obj, srcInfoObj;
	VMViewObj(vm, 0, srcInfoObjId, &srcInfoObj);
	VMViewObj(vm, 0, VLB_LAST(srcInfoObj.data.arr.elems), &obj);
	if (!CBAddStrLit(err, "Exception at ")) return false;
	if (!CBAddPartStr(err, obj.data.str.text.data, obj.data.str.text.len)) return false;
	VMViewObj(vm, 0, descObjId, &obj);
	if (obj.type == VMOBJ_STR) {
		if (!CBAddStrLit(err, ": ")) return false;
		if (!CBAddPartStr(err, obj.data.str.text.data, obj.data.str.text.len)) return false;
	}
	size_t srcInfoIdx = srcInfoObj.data.arr.elems.len;
	if (srcInfoIdx > 1) {
		--srcInfoIdx;
		while (1) {
			VMViewObj(vm, 0, srcInfoObj.data.arr.elems.data[srcInfoIdx], &obj);
			if (!CBAddStrLit(err, "\n  from")) return false;
			if (!CBAddPartStr(err, obj.data.str.text.data, obj.data.str.text.len)) return false;
			if (!srcInfoIdx) break;
			--srcInfoIdx;
		}
	}
	return true;
}
bool VMRaise(VM* vm, VMObjID nameObjId, VMObjID descObjId, size_t dataObjCt, const VMObjID* dataObjIds) {
	if (nameObjId == VMOBJID_INVAL) return false;
	if (descObjId == VMOBJID_INVAL && (descObjId = VMNewObj(vm, VMOBJ_NULL)) == VMOBJID_INVAL) return false;
	for (size_t i = 0; i < dataObjCt; ++i) {
		if (dataObjIds[i] == VMOBJID_INVAL) return false;
	}
	VMObjID srcInfoObjId;
	{
		size_t srcIdCt = vm->oldSrcIds.len;
		size_t progCt = vm->oldProgs.len;
		size_t srcIdIdx = 0;
		size_t progIdx = 0;
		const VMProg* prog;
		size_t srcId;
		if ((srcInfoObjId = VMNewObj(vm, VMOBJ_ARR, srcIdCt + 1)) == VMOBJID_INVAL) return false;
		VMObjID* srcInfoArr = vm->objs.data[srcInfoObjId].obj.data.arr.elems.data;
		for (size_t i = 0; i < vm->scopes.len; ++i) {
			VMScopeFlags scopeFlags = vm->scopes.data[i].flags;
			#ifndef NDEBUG
			if (!i) scopeFlags |= (VMSCOPE_PROG | VMSCOPE_SRCLOC); // Silence a warning
			#endif
			if (scopeFlags & VMSCOPE_PROG) {
				prog = (progIdx != progCt) ? vm->oldProgs.data[progIdx++].data : vm->prog.data;
			}
			if (scopeFlags & VMSCOPE_SRCLOC) {
				srcId = (srcIdIdx != srcIdCt) ? vm->oldSrcIds.data[srcIdIdx] : vm->srcId;
				VMObjID srcNameObjId = SrcLocToObj(vm, prog, srcId);
				if (srcNameObjId == VMOBJID_INVAL) return false;
				srcInfoArr[srcIdIdx++] = srcNameObjId;
			}
		}
	}
	VMObjID infoObjId = VMNewObj(vm, VMOBJ_ARR, 2);
	if (infoObjId == VMOBJID_INVAL) return false;
	VMObjID* infoArr = vm->objs.data[infoObjId].obj.data.arr.elems.data;
	infoArr[0] = descObjId;
	infoArr[1] = srcInfoObjId;
	while (1) {
		if (vm->scopes.len == 1) {
			if (RaisePrintExc(vm, nameObjId, descObjId, srcInfoObjId, vm->err)) break;
			return false;
		}
		VMScope* scope = &VLB_LAST(vm->scopes);
		if (scope->flags & VMSCOPE_EXC) {
			vm->prog.pc = vm->prog.data->lblTbl[scope->excLblId];
			break;
		}
		if (!VMPopScope(vm)) return false;
	}
	if (!VMPushScope(vm, VMSCOPE_FRAME, NULL)) return false;
	if (!VMPush(vm, VMPUSH_XFER, nameObjId) || !VMPush(vm, VMPUSH_XFER, infoObjId)) return false;
	if (VMPushMulti(vm, VMPUSH_XFER, dataObjCt, dataObjIds)) return true;
	return false;
}
