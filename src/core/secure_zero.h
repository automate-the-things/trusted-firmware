/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The one non-elidable wipe, used everywhere a consumed CDI copy is cleared.
 *
 * A plain `memset` on a local buffer whose only remaining use is going out of
 * scope is a DEAD STORE, and an optimizer is free to remove it -- confirmed on
 * this codebase's own `-Os` build. The secret would then survive on the stack
 * for as long as nothing overwrites that memory, defeating the "drain it even
 * with no use for it" rule every CDI-copy site in this tree follows.
 * `tfw_secure_zero` writes through a `volatile`-qualified pointer, which the C
 * standard treats as an observable side effect the compiler must not remove,
 * regardless of whether anything reads the memory afterward.
 *
 * The rule: code that clears a CDI copy calls this one definition, and does
 * not write a volatile loop of its own.
 */
#ifndef TFW_CORE_SECURE_ZERO_H
#define TFW_CORE_SECURE_ZERO_H

#include <stddef.h>

void tfw_secure_zero(void *p, size_t n);

#endif /* TFW_CORE_SECURE_ZERO_H */
