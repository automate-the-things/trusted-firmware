# The example application as v0.5.2-alpha published it

`app.mk` and `example.c` are `test/app/example` at the tag named in
`RELEASE`, byte for byte. `make app-sdk-check` builds this copy on the current
tree, from outside it, and runs it on tfwsim, as it does the current example:
an application written against the last release must still build.

- **Never edit these files to make a build pass.** A failure here means the
  application interface broke for applications written for that release:
  restore the interface, or make the break a decision of the release that
  ships it.
- **Renewing at a release.** When a release is tagged, replace this directory
  with `test/app/release-<tag>/`: copy `test/app/example/app.mk` and
  `example.c` at the new tag (`git show <tag>:test/app/example/app.mk`, and
  the same for `example.c`), write the tag on the one line of `RELEASE`, and
  rename the heading above. `app-sdk-check` builds every `test/app/release-*/`
  directory that has a `RELEASE` file, so the old one is removed, not kept.
