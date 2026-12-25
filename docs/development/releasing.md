# Releasing

> **Status: NORMATIVE** · Scope: `.github/workflows/release-on-push.yml`, `.github/workflows/release-gates.yml`, `scripts/release-publish.sh`, `make release-assets`, `make release-alpha` · Last verified: 2026-12-25
> Conflicts with this document are defects. Fix them here first.

Every push to `main` whose CI run is green becomes a GitHub pre-release with its
own version. Nobody cuts it: `release-on-push.yml` starts when that CI run ends.

```sh
make release-assets VERSION=0.0.1-alpha   # the files of a release, in build/release-assets
```

The release kinds and who cuts them are the handbook's
(`software/conventions/release-versioning.md`). This page says only how this
repository carries them out.

## How a release is made

The gates come first and the tag last.

| Job | What it does |
|---|---|
| `plan` | finishes an interrupted release, if there is one; then takes the commit and the version it will get |
| `gates` | runs every [release gate](#the-release-gates) on that commit |
| `build` | runs `make release-assets` in the toolchain image the gates built |
| `publish` | makes a draft release that holds every file, pushes the tags, then publishes the draft |

The version is the highest `v*` tag with its PATCH one higher, or the one in
`VERSION` when that is above it. The workflow does not write `VERSION`; raising
it is how a MINOR starts. The tags are `vX.Y.Z-alpha` and
`sdk/go/vX.Y.Z-alpha`, annotated, on the same commit, pushed together and never
moved.

One release runs at a time. When several commits turn green while it runs, the
newest one waits and is released next; that release contains the others, which
get no version of their own.

## What a release holds

`make release-assets` writes these files and nothing else into `RELEASE_DIR`:

- for each board in `FIRMWARE_BOARDS` at each of its tiers, the default image as
  `<board>-<tier>.hex` and `.bin`, and its provenance manifest `.json`, whose
  `fwhash_sha256` is the measurement a device attests;
- `tfwctl` and `tfwprov` for Linux (amd64, arm64), macOS (arm64) and Windows
  (amd64), with the version in the file name;
- `LICENSE` and `SHA256SUMS`, which lists every other file.

A provisioning image, an image built with a switch that changes it, and a file
the target does not expect are refused. The files are not signed, and the
release holds no SBOM and no container image. The ESP32 images and the OP-TEE
trusted applications are gated but are not among the files.

## The release gates

`release-gates.yml` runs these on the commit to be released. Each does the work
of the CI, nightly or scan job it comes from, without the conditions under which
that job may skip.

| Gate | What it holds |
|---|---|
| `toolchain` | the toolchain image builds from its pins |
| `image` | `make lint`, releasability with the private patterns, and `make build` |
| `unit` | the Go race tests and the six shards of the unit tests |
| `lint` | the analyzers and `make vuln` |
| `lint-gates` | `make lint-gates`, where a makefile defines that target; none does |
| `cortex-m` | the Cortex-M builds and tests |
| `tfm-secure` | the TF-M secure image |
| `esp32-build` | the ESP32 images |
| `esp32-qemu-test` | the ESP32 images under QEMU, nine legs |
| `optee-stack`, `optee` | the OP-TEE stack, and the trusted applications on it, five legs |
| `integration-image`, `integration` | the integration image, and the five shards of the integration tests |
| `template-harness` | the CI template's harness job |
| `signatures` | every commit since the version tag before is signed by an allowed signer |
| `gitleaks` | no secret in those commits |
| `fips` | the FIPS run of the nightly workflow |
| `scans` | `make deps-check`, gosec, `go mod verify`, `make vuln`, and trivy on the integration image |
| `trivy` | no CRITICAL or HIGH finding in the tree outside `test/` and `examples/` |

A job that is skipped would count as passed, so no gate carries an `if`.
`scripts/test_release_gates.py` (`make scripts-test`) holds the file to the jobs
it comes from: it fails when a gate or a leg is missing, when a gate can be
skipped or reads another commit, when a gate calls a make target that is not
defined, and when a gate leaves out a command its source runs without a written
reason. A change to a gated job in `ci.yml`,
`nightly.yml` or `scans.yml` is made in `release-gates.yml` too.

## When a release fails

- **A gate or the build fails:** there is no tag and no release, and the version
  is not used. The next green commit gets the same one.
- **The run stops before the tags are pushed:** the same. A draft it left behind
  is replaced.
- **The run stops after the tags are pushed:** the draft was complete and its
  gates had passed. The next run publishes it before it plans its own release;
  no gate runs again for it.
- **Somebody deleted that draft:** the next run gates and builds the tagged
  commit again, under its own tag.
- **Tags that do not agree with each other or with the release:** the run fails
  and changes nothing. A person looks.

A failed or cut-off run opens one issue through `failure-issue.yml`; the next
published release closes it.

## Tags a person makes

The version tags made before the first release have no GitHub release, and get
none; the notes of the first release say so. A tag this workflow did not make
only counts as the highest version.

The `xkms/` module keeps its own `xkms/v…` series and is tagged by hand.

At a release, record its store-row image for the
[update from the previous release](../public-surface-stability/engineering.md#the-update-from-the-previous-release):
run `make boot-release-image RELEASE=<tag>` on the release's tree and commit the
file when it differs from the newest recorded one.

## `make release-alpha`

Do not run it for `vX.Y.Z-alpha` or `sdk/go/vX.Y.Z-alpha` in this repository:
`release-on-push.yml` makes both, and a tag cut by hand uses a version that then
has no release. It applies only to a copy of the repository whose forge does not
run that workflow.

```sh
make release-alpha DRY_RUN=1   # print the tags it would cut; cuts and pushes nothing
make release-alpha             # cut the next alpha and push it to dev
```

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

`DRY_RUN=1` runs every check, including the fetch, and prints the tags and the
post-tag step without cutting or pushing anything.

`scripts/test_release_alpha.py` (`make scripts-test`) runs the script against a
scratch repository whose `dev` is a bare repository beside it, so no network is
touched.

## Publication

A release is as visible as the repository that holds it. Making the repository
public is a human step (handbook `version-control.md` §5a); what must hold
before it is [releasability.md](releasability.md).
