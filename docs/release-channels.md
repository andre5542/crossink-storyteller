# Release channels

Every push to `main` builds the firmware and publishes it as a Nightly, a GitHub pre-release such as `v2.1.0.72`. The last number goes up with each build. The release that GitHub marks as Latest is the stable one.

## On the reader

`Check for Updates` is in `Settings > System`. `Settings > System > Advanced` has `Online Updates`, which is on by default, and `Update Channel`. The Picco has no online updates.

| Channel | What the reader offers |
|---|---|
| `Stable`, the default | The release marked Latest |
| `Nightly (untested)` | The highest version of the 10 newest releases, also pre-releases |

The reader only offers a version that is higher than its own, and it compares the SHA-256 of the file. If you change back to Stable, the reader does not go back to an older version. It waits for a stable release that is higher.

## Make a Nightly stable

1. Test the Nightly on a reader.
2. In GitHub, open `Actions > Promote release > Run workflow`. Leave `tag` empty for the newest pre-release, or enter a tag.

This marks the release as Latest and names it `Storyteller <version>`. It does not build again, so the stable file is the one that you tested. You can also edit the release on GitHub and select "Set as the latest release".

To publish a new build directly as stable, run the `Storyteller firmware` workflow with `stable` selected.

GitHub keeps the five newest releases and the stable one, and deletes the others. So promote a good Nightly before five newer ones exist.
