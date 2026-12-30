// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build !windows

package main

import (
	"errors"
	"os"
	"syscall"
)

// syncDir makes a rename in dir durable. A file system that cannot sync a
// directory says so with EINVAL or an unsupported operation, and there is
// nothing more to do on it.
func syncDir(dir string) error {
	d, err := os.Open(dir) // #nosec G304 -- the directory of the record the operator names
	if err != nil {
		return err
	}
	defer func() { _ = d.Close() }() // read-only: a Close error has lost no data
	err = syncFile(d)
	if errors.Is(err, syscall.EINVAL) || errors.Is(err, errors.ErrUnsupported) {
		return nil
	}
	return err
}
