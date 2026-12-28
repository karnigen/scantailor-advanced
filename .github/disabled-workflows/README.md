# Temporarily disabled GitHub build workflows

These workflows are kept here for later reuse, but GitHub Actions only discovers workflow files under `.github/workflows`. While builds are local-only, keep these files outside that directory.

The `lint.yml` workflow remains active because it checks formatting and does not build the application. Re-enable only the supported Linux workflows after local-only development ends; do not restore macOS, Windows, or Flatpak workflows until those targets are supported.
