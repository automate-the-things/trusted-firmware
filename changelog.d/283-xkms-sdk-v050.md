### Changed

- **The xkms adapter builds against `sdk/go` v0.5.0-alpha** (#283). The tag
  carries the SDK's version-2 claims-set reading, so `xkms/` verifies the
  version-2 alias certificate the element simulator now mints. Only the
  `sdk/go` requirement and mcp-go (v1.7.0) move; go-xkms stays at
  v0.65.0-alpha and the pruned module graph is otherwise unchanged.
