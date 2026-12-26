# Code review

> **Status: NORMATIVE** · Scope: `.github/workflows/code-review.yml` · Last verified: 2026-12-24
> Conflicts with this document are defects. Fix them here first.

What a contributor sees on a pull request. The workflow is a shared template;
its header is the full contract.

## Which reviews run

- **Codex** reviews a pull request that changes code. The review is pinned to
  the head commit. While Codex is unavailable, Claude reviews instead.
- **opencode** reviews beside it. The required check never waits for it.

No label or branch name is needed. A head is reviewed once, after its CI Gate
has been green for two minutes, so fix a red CI first. A new push is a new
head and gets a new review.

Only code is sent to a reviewer. A head with no code file, such as a docs-only
change, is approved by the workflow once its CI Gate is green, unless the
security scope check holds it for a person. A mixed head is reviewed on its
code.

The workflow's definition comes from the base branch. A pull request that
edits `code-review.yml` is reviewed by the base branch's version.

## What a finding means

Each finding has a priority from `P0`, the most severe, to `P3`, a location
and a reason. By default `P0` and `P1` block; the repository variable
`REVIEW_BLOCKING` changes that set, and `P0` is always in it.

| Findings | Result |
| --- | --- |
| any that blocks | `REQUEST_CHANGES`, listing the findings |
| none that blocks | `APPROVED`, listing any others |
| changed files left unread | one more pass on them; still unread, the error comment below |
| anything else | a comment marked `<!-- codex-review:error head=<sha> -->`, no review, and the job fails |

An error comment names the cause. It is a failure of the pipeline, not a
finding about the change, and it is never an approval.

## What blocks a merge

- **The check `Code Review (codex)`.** It passes only when the head has an
  approval or the change needs no review. An approval of an earlier head does
  not count.
- **A `REQUEST_CHANGES` review.** Push a fix; the new head is reviewed.

The workflow only produces the review. It merges nothing. In the merge queue
the same check name is reported by the `queue` job, and no new review runs.
