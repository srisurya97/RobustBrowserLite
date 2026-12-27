#ifndef RBL_WASM_H
#define RBL_WASM_H
#include <stdbool.h>
#include <stdint.h>
#include "quickjs.h"
/* puts host.wasm there; most: bytes the modules' memories may have together; too_late: has the script had its time */
bool wasm_start(JSContext *c, JSValueConst host, uint64_t most, bool (*too_late)(void));
#endif
