# Install Ravi

Ravi does not currently publish prebuilt packages. The v0.1.0-alpha.1 release workflow prepares a relocatable Linux x86_64 archive, an amd64 Debian package, and `SHA256SUMS`. Until those artifacts are published, build the runtime and packages locally with the [release instructions](build.md#release-runtime-packages).

The Debian package's runtime dependencies are generated from the release ELF files and target Ubuntu 24.04-compatible package names and versions. No system service is installed or started. Native Afsun text streaming requires the separate Afsun application and manual physical authorization; see [Afsun output](afsun.md).

Ravi does not provide Windows, macOS, Android, or ARM packages. It also does not publish conda, Homebrew, MacPorts, Nix, Winget, or Docker packages.
