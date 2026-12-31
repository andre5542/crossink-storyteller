# CrossInk for Storyteller

> [!NOTE]
>
> This is my fork of [CrossInk](https://github.com/uxjulia/CrossInk), which is a
> fork of [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader).
> It is not affiliated with these projects, so do not report its problems there.

This fork is firmware for Xteink e-readers. It adds support for
[Storyteller](https://storyteller.sh/docs/welcome), a self-hosted server for
ebooks and audiobooks. Your reading position syncs with Storyteller's phone app,
its web reader, and the Kindle.

[ereader-setup](https://github.com/andre5542/ereader-setup) shows how the parts
fit together. The
[phone app and server](https://github.com/andre5542/storyteller) and the
[Kindle plugin](https://github.com/andre5542/storyteller-koreader-plugin) have
their own repositories.

<img src="../docs/images/storyteller/sync-question.png" height="400" alt="The sync question, with the place of the phone and the place of the reader" /> <img src="../docs/images/articles/list.png" height="400" alt="The Articles screen, with Sync, Download articles, and two articles" />

_The question when the phone and the reader are at different places, and
`Articles`, in the simulator with test books._

## What is different

- You can link the reader to your server with a code, so you do not have to type
  a password.
- `File Transfer > Storyteller` shows your library. You can search it and
  download books.
- `Articles` shows web articles that you saved with Readeck. It needs the
  [Readeck plugin](../docs/sd-plugins.md#example-articles-saved-in-readeck), and
  it is only in the Nightly builds for now.
- `Check for Updates` installs this fork's releases, not CrossInk's.

[Changes in detail](../docs/fork-changes.md) lists everything, with pictures.
[Storyteller](../docs/storyteller.md) explains the setup, and which server you
need.

## Install

I only test this fork on an Xteink X3. The
[releases](https://github.com/andre5542/crossink-storyteller/releases) have
firmware for the X3, X4, and X4 Classic.

[Installation](../docs/installation.md#installing-this-storyteller-fork) tells
you which file to use. Do not use Inky, CrossInk's web installer, because it
installs the original CrossInk, without Storyteller.

By default, you get the stable release. For the untested Nightly builds, change
`Update Channel` on the reader. See
[Release channels](../docs/release-channels.md).

To build the firmware, see
[Getting started](../docs/development/getting-started.md#this-storyteller-fork).

---

_This page is about the fork. [CrossInk's README](../README.md) describes the
original firmware, with its fonts, its reading statistics, and all the devices
that it supports._
