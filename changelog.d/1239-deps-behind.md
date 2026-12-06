### Changed

- **xkms module dependencies: deps-check's newer BEHIND findings cleared**
  (row #1239, scheduled deps-check). The eleven modules from scans run
  47062090510 were already bumped by #1045. This change bumps the three
  findings reported since then:
  `github.com/aws/aws-sdk-go-v2/service/internal/accept-encoding` v1.13.27,
  `github.com/mark3labs/mcp-go` v1.7.0 and `github.com/spiffe/go-spiffe/v2`
  v2.10.0. `github.com/aws/smithy-go` v1.28.11 moved with them. There are no
  new holds, and no held module moved.
