# Updating Blood

1. Compare the [latest release](https://github.com/anomalyco/blood/releases/latest)
   with `BLOOD_TAG` in [scripts/toolchain.sh](../scripts/toolchain.sh). Read
   the release notes for every intervening version, especially breaking changes
   and required bridge releases. Upgrade one bridge at a time.
2. In a clean checkout with its own toolchain, update the tag (without `v`),
   commit and SHA-256s in that file. Verify each release archive against its
   published digest, then hash the extracted executable separately. Cover
   macOS arm64, Linux x86_64 and arm64, and Windows x86_64.
3. Run `./scripts/install-toolchain.sh`. Under `.toolchain/<new>/share/`
   (Windows: `share/blood/`), read `migrations/UPGRADE.md` and `migrations/api-diff.txt`.
   Preview from the repository root, substituting the old and new versions:

   ```sh
   .toolchain/0.0.30/blood rewrite --from 0.0.29 --to 0.0.30
   ```

   Windows uses `bin/blood.exe`. Only add `--apply` after reviewing the diff;
   check manual changes against the guide. Keep compiler and std-store together.
4. Run `./scripts/test.sh` and the native build on each platform:
   `./scripts/build.sh` (macOS), `./scripts/build-linux.sh` (Linux),
   `./scripts/build-windows.sh` (Windows, Git Bash). Include
   `./scripts/test-win-host.sh` on Windows. Review warnings and the final
   diff before committing the pin and migration together.
