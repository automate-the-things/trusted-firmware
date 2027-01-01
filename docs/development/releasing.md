# Releasing

> **Status: NORMATIVE** · Scope: `make release-alpha`, `scripts/release_alpha.py` · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

```sh
make release-alpha DRY_RUN=1   # print the tags it would cut; cuts and pushes nothing
make release-alpha             # cut the next alpha and push it to dev
```

The release kinds, their gates and who cuts them are the handbook's
(`software/conventions/release-versioning.md` §1a to §3). This page says only
how this repository carries them out.

## Alpha: `make release-alpha`

An internal alpha is cut by the project agent whenever CI is green on `main`.
`make release-alpha` runs `scripts/release_alpha.py`, which:

1. refuses unless HEAD is on `main`, the working tree is clean (an untracked
   file counts), and, after fetching `dev`'s `main` and tags, HEAD equals
   `dev/main`;
2. takes the newest `vX.Y.Z-alpha` tag and increments PATCH only; a MINOR is
   still a hand-cut tag (§2);
3. refuses unless the new version sorts, in semver precedence, above every tag
   of its series: `v…` for the parent module and `sdk/go/v…` for the SDK, so an
   existing `-rc.N` or release of that PATCH, or an SDK tag ahead of the parent,
   stops it (§3);
4. cuts the annotated tags `vX.Y.Z-alpha` and `sdk/go/vX.Y.Z-alpha` on HEAD,
   signed with git's configured key (`git tag --sign`; no key path is named);
5. pushes both to `dev` in one atomic push, never forced and never to `github`;
   if the cut or the push fails, the tags this run cut are deleted, so the next
   run cuts the same version; a tag that no longer points at this run's tag
   object, such as a competing run's, is kept;
6. prints the post-tag step. Run next:
   `consumer-check github.com/jeremyhahn/trusted-firmware/sdk/go sdk/go/vX.Y.Z-alpha`.

No tag of any series (`v…`, `sdk/go/v…`, `xkms/v…`) is cut from a commit that states two
licences: `LICENSE`, the headers of the project's files and the project's own entries in
`scripts/sbom-components.json` name the same identifier. From the merge of #2062 until #2061 is
on `main` they do not, so no tag is cut in that time. **Planned** (#2061): `make release-alpha`
runs `make licence-check` before it cuts a tag and refuses the commit when it fails; for a tag
cut by hand, run it first.

The parent and `sdk/go` move in lockstep: `vX.Y.Z-alpha` and
`sdk/go/vX.Y.Z-alpha` carry the same version. The `xkms/` module keeps its own `xkms/v…` series
and is tagged by hand. `VERSION` is not read or written: the handbook keeps it
and the tag as two sources of truth (§2).

At a release, record its store-row image for the
[update from the previous release](../public-surface-stability/engineering.md#the-update-from-the-previous-release):
run `make boot-release-image RELEASE=<tag>` on the release's tree and commit the
file when it differs from the newest recorded one.

`DRY_RUN=1` runs every check, including the fetch, and prints the tags and the
post-tag step without cutting or pushing anything.

`scripts/test_release_alpha.py` (`make scripts-test`, part of `make ci`) runs
the script against a scratch repository whose `dev` is a bare repository beside
it, so no network is touched: a tag series, a dirty tree, a branch that is not
`main`, a non-monotonic series, a HEAD behind `dev/main`, no alpha to
increment, a refused push, a failed second signature, a competing run, and a
real cut, signed by a stand-in signer configured in the scratch repository
alone.

## Publication

Publishing to GitHub is a human step (handbook `version-control.md` §5a);
what must hold before it is [releasability.md](releasability.md).
