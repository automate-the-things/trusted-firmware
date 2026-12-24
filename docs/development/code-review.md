# Code review

> **Status: NORMATIVE** · Scope: `.github/workflows/code-review.yml` (code-review-template v5.21.0) · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

The workflow is the fleet template, carried verbatim except for the values its
header marks CUSTOMIZE. Its header is the full contract. Earlier versions are in
`.github/workflows/CHANGELOG-code-review.md`.

Codex, on the `codex` runner, reviews a pull request that changes code. The
workflow, not the model, turns Codex's findings into a review pinned to the head
commit and posted as the reviewer: `codex` on Gitea, the login in the
repository variable `CODEX_REVIEWER` on GitHub. While Codex is unavailable,
`code-review-claude.yml` is the fallback.

## Trigger

The workflow runs on `pull_request_target` (`opened`, `reopened`,
`synchronize`, `labeled`, `unlabeled`, `ready_for_review`) and on
`merge_group`. Its definition always comes from the base branch, never the PR
head, so a PR that edits `code-review.yml` is reviewed by the base branch's
version.

- On GitHub no label or branch name is required. A head is reviewed once, when
  its CI Gate is green and has been for `REVIEW_STABLE_SECONDS` (120).
- On Gitea a PR is reviewed when it carries `code-review` and `task:ready`.
- Only code is sent to a model. A file matching `NON_CODE_PATHS` never is. A
  head with no code file is approved by the workflow once its CI Gate is green;
  a mixed head is reviewed on its code.
- On `merge_group` only the `queue` job runs.

## Route

`route-labels` reads the `agent:`, `model:` and `effort:` labels. With none,
the route is Codex, `gpt-6.2-sol`, `medium` effort. A route error fails the
review; nothing falls back to the default. Adding an `agent:`, `model:` or
`effort:` label re-reviews the same head.

Codex runs only a model in `CODEX_MODELS`, within the repository's daily token
budget `REVIEW_CODEX_DAILY_TOKENS`, and not after a usage-limit refusal that
day. Otherwise the round is Claude's, with a notice. With the budget unset,
every round is Claude's.

## Jobs

| Job | Check name | `needs` | What it does |
| --- | --- | --- | --- |
| `supersede` | Cancel superseded runs | none | cancels older runs of the same PR (GitHub) |
| `runner` | Codex runner probe | none | probes the `codex` runner and sets the route (GitHub) |
| `scope` | Review scope (InfoSec guard) | `runner` | InfoSec's guard; a change it clears takes no round |
| `review` | Code Review (codex), or Codex review | `scope`, `runner` | the Codex review |
| `review-opencode` | Code Review (opencode) | `scope`, `runner` | the opencode review, beside the Codex job, which never waits for it |
| `gate` | Code Review (codex), or Code Review (not requested) | `scope`, `review`, `runner` | passes only on an approval of the head, or a change that needs no review; 10-minute timeout |
| `review-status` | Codex review status | `review` | reports the review's outcome (GitHub) |
| `queue` | Code Review (codex) on `merge_group` | none | the required name in the merge queue |
| `norunner` | Code Review (claude route) | `runner`, `scope` | the Claude route (GitHub) |

With the repository variable `REVIEW_GATE=status`, the gate also posts the
commit status `Code Review`.

## Credentials

There is no `secrets.*` in the workflow.

- The runner mounts the reviewer's token read-only, root 0400, at
  `/run/reviewer/token`. curl reads it from a mode-0600 header file, never a
  command line. A missing token fails the job: there is no fallback
  credential.
- The runner mounts the Codex login at `/root/.codex`, root-only. Codex runs as
  uid 1000 with a copy whose refresh token is blanked. An `always()` step
  shreds the copy, and the posting step refuses a body that carries the access
  token, id token or account id.

Codex runs with `-s danger-full-access`: its own sandbox cannot create a user
namespace in the job container, so the throwaway container, with no Docker
socket, is the boundary.

## Verdict

Codex's final message is a summary and a list of findings, each with a
priority `P0`-`P3`, a location and a reason. The workflow maps it:

| Findings | Result |
| --- | --- |
| any in the blocking set (`vars.REVIEW_BLOCKING`; unset: `P0 P1`) | `REQUEST_CHANGES`, listing the findings |
| none in the blocking set | `APPROVED`, listing any others |
| changed files left unread | one more Codex pass on them; still unread, the error comment |
| anything else | one issue comment marked `<!-- codex-review:error head=<sha> -->`, no review, and the job fails |

## Fail-closed rules

- **The required check is the gate.** A skipped job is a green status, so the
  gate decides: it fails unless the head has an approval or the change needs no
  review.
- **A pipeline error is a comment, never an approval.** It names the cause.
- **The workflow only produces the review.** It merges nothing.
