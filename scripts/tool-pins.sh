# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Every pinned tool, in one file.

# --- base: the image every stage starts from -------------------------------
# Debian, not alpine (devops.md §9a): avr-gcc, avr-libc and simavr come as
# Debian packages with a known provenance, a shorter trust chain than a
# community AVR image. Pinned by the digest of the
# multi-architecture index; the tag is recorded beside it for a reader.
BASE_IMAGE=debian:trixie-slim
BASE_DIGEST=sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979

# --- the esp32 image's base --------------------------------------------------
# The Ubuntu release the ESP-IDF image is built on: the IDF Python environment
# copied out of that image is made with this release's python3, so the tag moves
# only with ESP_IDF_VERSION. Pinned by the digest of the multi-architecture
# index, as BASE_DIGEST is.
ESP_BASE_IMAGE=ubuntu:24.04
ESP_BASE_DIGEST=sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09

# Go, for sdk/go, xkms/ and test/integration/esp32. At least 1.27.1 because
# xkms/ requires go-xkms, whose go.mod says `go 1.27.1`; 1.27.3 because
# crypto/x509 before it is GO-2026-6809, which govulncheck finds in xkms/;
# 1.27.4 because net/http before it is GO-2026-6859; 1.27.5 because
# encoding/json before it is GO-2026-7038, which govulncheck finds in sdk/go.
# GOTOOLCHAIN=local in the image means it never fetches a newer one, so this
# pin is the Go every CI stage runs: the image job builds the toolchain image
# from build/docker/devcontainer/Dockerfile at the PR's commit.
GO_VERSION=1.27.5
GO_SHA256=174b28eaedab04ef98bf14ee72d24122d14f66fcde618c76028b61d9f88fff91
HELD_GO="GO_VERSION, GO_SHA256 and GO_IMAGE name one Go and move together in one commit; CI builds its toolchain image from these pins at the PR's commit, so a bump is tested by the PR that makes it"

# --- the AVR toolchain: Debian trixie's packages -----------------------------
# Installed from docker/packages.txt by apt-get at image build time, unpinned,
# so the version is what Debian trixie's archive ships on the build day (the
# Dockerfile's DEBIAN_REFRESH rebuilds that layer); the base digest does not
# choose it. deps-check reads the installed
# version with dpkg-query and compares it with the upstream release.
HELD_AVR_GCC="Debian trixie's gcc-avr: the toolchain comes from Debian packages for their provenance (docker/packages.txt), and a compiler change moves every size budget and the reproducible-build hash"
HELD_AVR_LIBC="Debian trixie's avr-libc, for the reason HELD_AVR_GCC gives"
HELD_SIMAVR="Debian trixie's simavr, for the reason HELD_AVR_GCC gives"

# --- ESP-IDF: the devcontainer's `esp32` stage, FROM espressif/idf -----------
# Kept in step with ESP_IDF_VERSION in mk/arch/esp32.mk and the pin table in
# docs/multi-arch/adr-esp-idf-integration.md. The ADR states why the toolchain
# is pinned; HELD_ESP_IDF states why it is this version.
ESP_IDF_VERSION=v5.5.5
HELD_ESP_IDF="6.x is a major-version port of the ESP32-P4 work (#48, the #16 ADR) that is not done yet; the bump lands with that port, see #48"

# --- the Go image the analysis tools are built in --------------------------
# The devcontainer's `tools` and `modules` stages, as in the fleet template
# (go-quicraft 0cf97cd): the tools are static (CGO_ENABLED=0) and copied into
# the Debian toolchain stage. GO_VERSION above and this tag must name the same
# Go. Pinned by index digest.
GO_IMAGE=golang:1.27.5-alpine3.24@sha256:73ccbb50bd7aee45389a12248d61e76f144a841429551fd6208201b535b09868

# --- CI tools (devops.md §8) -------------------------------------------------
# The fleet template's pins (ci-template v1.18, go-quicraft 0cf97cd), built
# into the toolchain image; nothing is installed on a host. The Go-built tools
# need no digest: the Go checksum database verifies the module they come from.
#
# The golangci-lint version. Every literal pin in .github/workflows/ci.yml must
# match it, and each of these.
GOLANGCI_VERSION=v2.14.0
HELD_GOLANGCI="the fleet template's pin (ci-template v1.20 checks v2.14.0 outside the CUSTOMIZE blocks); the next one comes from the Company Agent's versions.conf (devops.md §9)"
# The workflow linter, for .github/workflows.
ACTIONLINT_VERSION=v1.7.12
GOSEC_VERSION=v2.31.0
# gosec is built against this x/tools: an x/tools older than v0.52.0 cannot read
# the export data (version 5) Go 1.27 writes, so every import fails to type-check.
# gosec v2.31.0's go.mod names v0.54.0 itself; the pin keeps the floor explicit.
XTOOLS_VERSION=v0.54.0
# gosec v2.31.0's go.mod names x/net v0.65.0 itself. The pin keeps the build off
# v0.63.0 and older, which the image's trivy gate flags
# (CVE-2026-97044 and -97047, fixed in v0.64.0). cyclonedx-gomod is built
# against it too: v1.12.0's go.mod names x/net v0.56.0, and x/crypto and x/text
# versions the gate flags as well, which x/net v0.65.0 raises with it.
XNET_VERSION=v0.65.0
GOVULNCHECK_VERSION=v1.8.0
HELD_GOVULNCHECK="the fleet template's pin (ci-template v1.18); the next one comes from the Company Agent's versions.conf (devops.md §9)"

# trivy: a release archive, checked against these digests (upstream's
# trivy_<version>_checksums.txt) before it is unpacked.
TRIVY_VERSION=v0.77.0
TRIVY_SHA256_LINUX_AMD64=c9504e6ff8184b91e8e7266c84ad8538f76347f1e5488e07cb083855883cd9a6
TRIVY_SHA256_LINUX_ARM64=fd74c0251b136a68532f1cdbe38c3a52c2da1b4f11b0b81f643babfbc36ca595

# gh, the GitHub CLI: a release archive, checked against these digests
# (upstream's gh_<version>_checksums.txt) before it is unpacked.
GH_VERSION=v2.108.0
GH_SHA256_LINUX_AMD64=09e70fd99387e52be0194131aafbac111d3404970ccc0a936f77654bba5f691e
GH_SHA256_LINUX_ARM64=46bb1b078dc84ce817b6a14dc1eeb3e1d7c7e6c16f61a84b73ed8a2f4466df02

# cyclonedx-gomod writes the SBOM of a Go module. Go-built, so it needs no
# digest; built against XNET_VERSION.
CYCLONEDX_GOMOD_VERSION=v1.12.0

# cyclonedx-cli, the command cyclonedx, validates an SBOM: a release asset that
# is one executable file, not an archive, checked against these digests.
CYCLONEDX_CLI_VERSION=v0.33.1
CYCLONEDX_CLI_SHA256_LINUX_AMD64=bfc8b2538da86fe239bc53658bbb63c1c8c510a293c1e6891aa5bea5d3c58746
CYCLONEDX_CLI_SHA256_LINUX_ARM64=b2e9fdf9665ef49868a2ec012171c6e785dcd69745bc5869e53e4f4bfb096a5f
