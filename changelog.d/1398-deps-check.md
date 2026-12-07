### Changed

- **xkms module dependencies moved to clear the nightly deps-check** (#1398).
  Three modules it reported BEHIND: `github.com/aws/aws-sdk-go-v2/service/internal/accept-encoding`
  v1.13.27, `github.com/mark3labs/mcp-go` v1.7.0 and `github.com/spiffe/go-spiffe/v2`
  v2.10.0. The aws-sdk-go-v2 set, reported recent (it would fail after 7 days):
  `github.com/aws/aws-sdk-go-v2` v1.49.0 and its `config` v1.33.26,
  `credentials` v1.21.7, `feature/ec2/imds` v1.20.12,
  `internal/configsources` v1.5.15, `internal/endpoints/v2` v2.8.15,
  `internal/v4a` v1.5.15, `service/glacier` v1.41.15,
  `service/internal/presigned-url` v1.14.15, `service/kms` v1.63.3,
  `service/signin` v1.14.3, `service/sso` v1.39.8, `service/ssooidc` v1.44.8
  and `service/sts` v1.54.0 modules, plus `github.com/aws/smithy-go` v1.28.13.
  A second pass moved the modules that would have gone stale by 12-11:
  the `go.opentelemetry.io/otel` set to v1.48.0, `golang.org/x/crypto` v0.60.0,
  `golang.org/x/exp`, `golang.org/x/telemetry` and the `google.golang.org/genproto`
  set to their December pseudo-versions, `software.sslmate.com/src/go-pkcs12` v0.8.0,
  `github.com/golang-jwt/jwt/v5` v5.4.0, `github.com/googleapis/gax-go/v2` v2.27.1,
  `github.com/jeremyhahn/trusted-firmware/sdk/go` v0.5.0-alpha, `github.com/miekg/dns`
  v1.1.74, `github.com/minio/minlz` v1.3.2 and `github.com/spf13/afero` v1.16.1.
  No new holds.
