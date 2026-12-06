# RevPad build instructions

Build RevPad with the solution's default output paths. For a Windows x64 Release build, the executable must be `bin\Release64\bin\RevPad.exe`. Always use that location and never redirect the build to another directory to work around a file lock.

If a running RevPad instance prevents the linker from replacing the executable, ask the user to close RevPad. Wait for the user to confirm it is closed, then retry the build at the default path.

## macOS GitHub access for Codex

On the RevPad Mac, double-click `~/Desktop/Start RevPad Codex.command` and select the session to resume. The launcher loads the saved GitHub CLI credential for `mandala-dev` into `GH_TOKEN`, verifies the account, and runs `codex resume --no-daemon --yolo` in the RevPad checkout. This uses one terminal. The `--yolo` flag disables Codex approval prompts and sandboxing for that session.

To check access from the resumed session, run `gh api user --jq .login` and `gh api repos/mandala-dev/RevPad --jq .permissions`. The verified session returned `mandala-dev` with both `push` and `admin` set to `true`.

## Git preparation

When the user says `prep git`, `git prepare`, or makes an equivalent request, create a Windows batch file named `update-git.bat` in the repository root. Before preparing the script, review the full repository status, including staged changes, unstaged changes, and all non-ignored untracked files. Unless the user specifies a narrower scope, include every addition, modification, and deletion, including changes made by the user. Stage them from the repository root with `git add -A -- .`, commit them with a message describing the full change set, and push to `origin/main`. Follow any branch, remote, commit message, or scope the user specifies. The script should stop if a Git command fails. Run the prepared batch file immediately as part of the same request unless the user explicitly asks for preparation only. Report the result.

## Release retention

For every new release, increment the minor version by one from the latest RevPad release (v1.1 to v1.2, v1.9 to v1.10). Use that version consistently for the tag, application, installers, update manifest, and release notes.

Record user-facing changes in the Unreleased section of CHANGELOG.md. When preparing a release, rename that section to the exact tag (for example, `## v1.2`), add a fresh Unreleased section above it, and keep earlier entries. On the GitHub release page, wrap the tagged changeset in a Markdown-compatible `<details>` block with `<summary>Changeset</summary>`. Omit the `open` attribute so the changeset starts collapsed. Leave blank lines around the Markdown inside the block and keep draft coordination information outside it. For releases bundling Cppcheck, credit the Cppcheck team in that section and link the exact upstream source revision and the RevPad build script at the release tag.

For each RevPad release, publish and verify the replacement and its assets on mandala-dev/RevPad before removing older published RevPad releases. Preserve Git tags. When preparing Git with a release, include this workflow in update-git.bat.

## Coordinated Windows, Linux, and macOS releases

The following phrases are release commands. Linux or Windows can coordinate the bump and publication. GitHub Actions packages Windows from the release tag. Linux and Mac can run their parts in parallel once the shared draft exists. Use GitHub state on `mandala-dev/RevPad` for the handoff so each session can work from its short command alone.

### Linux or Windows — `start a release bump coordination`

1. Fetch main and tags and check the latest published release and existing drafts. Resume a started bump on retry. For a new bump, choose the next minor version using the retention rules above. Make sure the intended changes for all three ports are merged into main.
2. Update the app versions, installers, update manifest, and tagged changelog section together. Check the release workflow and packaging scripts for stale hardcoded tags, filenames, or version checks. Commit and push the release preparation to main before tagging. Push one tag at that exact commit. Preserve existing tags on retries.
3. Use a single tag-triggered coordinator job to create the GitHub draft with the tagged changelog notes. In its body add a temporary section headed `Release coordination` with the full tagged commit SHA and the exact expected asset filenames by platform and architecture. This marks the started bump. On retry, reuse the tag and draft, including after a partial upload. Report the draft URL as soon as the other ports can start.
4. Monitor the tag-triggered Windows release job through verification and upload. It builds from the tag using `create-release.bat --package-only` at the default solution output paths. Test the Windows packages, verify their versions, and attach the expected installers and portable ZIPs to the draft. A successful CI job on the exact tag can fulfill this step. Leave the draft open for the other ports.

### Linux or Mac — `do the Linux part of a started release bump` or `do the Mac part of a started release bump`

1. If the user literally says `do the Linux/Mac part of a started release bump`, use the current machine's platform. Find the draft with the `Release coordination` section, fetch its tag, and verify that the tag resolves to the recorded commit. If there is no such draft or more than one candidate, report that rather than guessing a tag. Build in a clean checkout of that commit, preserving any local development work.
2. **Linux:** Build the Release editor and run the Linux regression tests. Package with `tools/BuildLinuxBundle.sh`, extract the archive, check the app version, and exercise the packaged review engine with its bundled Cppcheck. Upload the agreed versioned Linux archive.
3. **Mac:** Build and test the Apple Silicon app on the Mac. Verify the bundled runtime and app version. Use release signing and notarization credentials on the Mac and report their verification status. If only ad hoc signing is available, obtain approval for that distribution status before uploading. Package the verified app in the agreed format (currently a ZIP containing `RevPad.app`).
4. Upload only this platform's expected files to the existing draft, for example with `gh release upload "$tag" "$asset" -R mandala-dev/RevPad`. Reuse a verified identical asset on retry. Record the platform result where the coordinator can retrieve it: use a CI run for the tagged SHA, or post a comment on the tagged commit for a local build. Include filenames, SHA-256 digests, test results, and Mac signing status where applicable. Windows follows the same reporting convention. Leave publication to the finalize command.

### Linux or Windows — `finalize the started release bump`

Resolve the same draft and tagged SHA. Compare its asset list with the expected filenames and verify the downloads, versions, digests, platform test results, and Mac distribution signing status against the CI runs or commit comments. If anything is missing or fails verification, keep the draft open and report the specific outstanding item so that port can retry.

Once all ports pass, dispatch publish-release.yml on main with the tag, full verified commit SHA, and a checksums input in sha256sum format covering every asset. This is the single manual publication job: set the release body to the tagged changelog section, removing the temporary coordination section, and publish the draft as latest. Verify the public release and its downloadable assets before applying the retention rules above. Report the public release URL. If publication already succeeded on a previous attempt, verify that release and resume any remaining verification or retention work.
