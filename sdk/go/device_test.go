// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"context"
	"testing"

	"github.com/stretchr/testify/require"
)

// writeCountLink counts the writes that reach it, calls onWrite at each, and
// never answers.
type writeCountLink struct {
	writes  int
	onWrite func()
}

func (l *writeCountLink) Read([]byte) (int, error) { return 0, nil }

func (l *writeCountLink) Write(b []byte) (int, error) {
	l.writes++
	if l.onWrite != nil {
		l.onWrite()
	}
	return len(b), nil
}

// A context done before the call sends nothing: a command the caller has
// already given up on must not reach the device, whose state it could change.
func TestDoSendsNothingOnACancelledContext(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	link := &writeCountLink{}
	d := New(link, WithBootWait(0))
	seq := d.seq

	_, err := d.Do(ctx, CmdPing, nil)
	require.ErrorIs(t, err, context.Canceled)
	require.Zero(t, link.writes, "a command was sent")
	require.Equal(t, seq, d.seq, "a sequence number was used")
}

// A context cancelled once the command is on the wire ends the wait for its
// reply.
func TestDoStopsWaitingWhenTheContextIsCancelled(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	link := &writeCountLink{onWrite: cancel}

	_, err := New(link, WithBootWait(0)).Do(ctx, CmdPing, nil)
	require.ErrorIs(t, err, context.Canceled)
	require.Equal(t, 1, link.writes)
}
