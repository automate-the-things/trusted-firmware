### Fixed

- **The esp32 toolchain image's ESP-IDF Python venv takes certifi, cryptography and urllib3 past their fixed CVEs** (#1581): the devcontainer Dockerfile's `esp32-build` stage upgrades them in `$IDF_PYTHON_ENV_PATH` to `certifi>=2026.10.18`, `cryptography>=50.0.0` and `urllib3>=2.8.0`, so the image passes the trivy gate again.
