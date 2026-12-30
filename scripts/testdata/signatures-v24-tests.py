"""signatures-template v2.4: a title or body edit cancels no run.

The concurrency group is read from signatures.yml and evaluated for each event.

  G1  line 1 of signatures.yml names v2.4 or later.
  G2  an edit that did not change the base runs in a group of its own: not the
      group of a commit's run, and not that of another edit.
  G3  a base change, a new commit, an opened, a reopened and a ready pull
      request share Signatures-<number>; another pull request has another group.
  G4  a push to main keeps Signatures-<sha>, and is never cancelled.
  G5  the triggers are unchanged (`edited` included) and the job has no `if`,
      so the required check is never skipped.
  M1  mutation: v2.3's group fails G2.
  M2  mutation: a group that ignores the base change fails G3.

Run: python3 -I software/templates/github-actions/testdata/signatures-v24-tests.py
"""
import os
import pathlib
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ci_data  # noqa: E402

WF = pathlib.Path(ci_data.paths(__file__).ci).with_name("signatures.yml")
EDIT = "(github.event.action == 'edited' && !github.event.changes.base)"
failed = 0


def check(ok, msg):
    global failed
    print(("ok   " if ok else "FAIL ") + msg)
    if not ok:
        failed += 1


def lookup(ctx, path):
    """github.a.b.c in CTX; a missing property is null, as GitHub reads it."""
    for key in path.split(".")[1:]:
        ctx = ctx.get(key) if isinstance(ctx, dict) else None
    # An object is truthy on GitHub even when it is empty.
    return (ctx or True) if isinstance(ctx, dict) else ctx


def evaluate(value, ctx):
    """VALUE with each ${{ }} replaced by its result: ==, !=, !, &&, ||, format."""
    def one(m):
        out = []
        for lit, path, op in re.findall(r"('[^']*')|(github(?:\.\w+)+)|(&&|\|\||==|!=|!|[^\s\w']|\w+)", m.group(1)):
            if path:
                out.append(repr(lookup(ctx, path)))
            else:
                out.append(lit or {"&&": "and", "||": "or", "!": "not"}.get(op, op))
        got = eval(" ".join(out), {"__builtins__": {}, "format": lambda s, *a: s.format(*a)})
        return {True: "true", False: "false", None: ""}.get(got, str(got)) if not isinstance(got, int) or isinstance(got, bool) else str(got)
    return re.sub(r"\$\{\{ (.*?) \}\}", one, value)


def pr(action, number=7, run_id=100, sha="base", **event):
    return {"workflow": "Signatures", "event_name": "pull_request_target", "sha": sha, "run_id": run_id,
            "event": {"action": action, "pull_request": {"number": number}, **event}}


def push(sha, run_id):
    return {"workflow": "Signatures", "event_name": "push", "sha": sha, "run_id": run_id, "event": {}}


BODY = {"changes": {"body": {"from": "old"}}}
TITLE = {"changes": {"title": {"from": "old"}}}
BASE = {"changes": {"base": {"ref": {"from": "other"}, "sha": {"from": "0"}}}}


def edits_alone(group):
    """G2 for GROUP."""
    commit = evaluate(group, pr("synchronize", run_id=1))
    a = evaluate(group, pr("edited", run_id=2, **BODY))
    b = evaluate(group, pr("edited", run_id=3, **BODY))
    c = evaluate(group, pr("edited", run_id=4, **TITLE))
    return len({commit, a, b, c}) == 4


def rest_shared(group):
    """G3 for GROUP."""
    got = {evaluate(group, pr(a, run_id=i)) for i, a in enumerate(("synchronize", "opened", "reopened", "ready_for_review"))}
    got.add(evaluate(group, pr("edited", run_id=8, **BASE)))
    got.add(evaluate(group, pr("edited", run_id=9, changes={**BASE["changes"], **TITLE["changes"]})))
    return got == {"Signatures-7"} and evaluate(group, pr("synchronize", number=8)) == "Signatures-8"


def main():
    text = WF.read_text()
    m = re.match(r"# signatures-template: v(\d+)\.(\d+) ", text)
    check(m is not None and (int(m.group(1)), int(m.group(2))) >= (2, 4), "G1 signatures.yml line 1 names v2.4 or later")
    m = re.search(r"\nconcurrency:\n(?:  #.*\n)*  group: (.*)\n  cancel-in-progress: (.*)\n", text)
    check(m is not None, "G2 the concurrency block is read")
    if m is None:
        sys.exit(1)
    group, cancel = m.groups()
    check(edits_alone(group), "G2 a title or body edit shares no group with a commit's run or another edit")
    check(rest_shared(group), "G3 a base change, a new commit, opened, reopened and ready share Signatures-<number>")
    check(evaluate(cancel, pr("synchronize")) == "true", "G3 a pull request's newer run cancels the older in its group")
    check(evaluate(group, push("aaa", 5)) == "Signatures-aaa" and evaluate(group, push("bbb", 6)) == "Signatures-bbb",
          "G4 a push to main keeps a group for its commit")
    check(evaluate(cancel, push("aaa", 5)) == "false", "G4 a push to main cancels nothing")
    check("    types: [opened, synchronize, reopened, edited, ready_for_review]\n" in text, "G5 the pull request triggers are unchanged")
    check(re.search(r"^    if:", text, re.M) is None, "G5 the job has no `if`, so the check is never skipped")
    v23 = "${{ github.workflow }}-${{ github.event.pull_request.number || github.sha }}"
    check(not edits_alone(v23) and rest_shared(v23), "M1 v2.3's group fails G2")
    m2 = group.replace(EDIT, "github.event.action == 'edited'")
    check(m2 != group and not rest_shared(m2), "M2 a group that ignores the base change fails G3")
    print(f"\n{failed} failed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
