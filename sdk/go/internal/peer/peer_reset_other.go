// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build !unix

package peer

import "os/exec"

// killHookGroup has no process group to set up here: the context's cancel
// kills the hook itself, and WaitDelay bounds the wait for its output.
func killHookGroup(*exec.Cmd) {}

func endHookGroup(*exec.Cmd) {}
