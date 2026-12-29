// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

// syncDir does nothing: Windows flushes only a handle opened for writing, and
// os.Open opens a directory for reading, so a sync would report a record that
// is written as an error.
func syncDir(string) error { return nil }
