/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tfw-ta-check's entry point, in the guest: exit 0 when every case passed.
 */

#include "check.h"

int main(void)
{
    int ta = tfw_ta_check(stdout);
    int vault = tfw_vault_check(stdout);
    return ta == 0 && vault == 0 ? 0 : 1;
}
