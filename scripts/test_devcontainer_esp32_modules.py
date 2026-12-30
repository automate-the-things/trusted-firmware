# SPDX-License-Identifier: AGPL-3.0-or-later
"""The esp32 image is built without the credentials of private Go modules.

CI hands the esp32 image to a run's jobs as an artifact, which anyone who can
read the run can download. So no stage the image is built from, followed
through FROM, COPY --from and a mount's from=, may mount the `gomodauth`
secret or read xkms/, whose modules are private; and the go.mod files those
stages copy may require an in-house module only where a replace takes it from
this tree. Run: python3 scripts/test_devcontainer_esp32_modules.py
"""

import os
import re
import subprocess
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# DEVCONTAINER_DOCKERFILE points the suite at a scratch copy, for a mutation
# run only.
DOCKERFILE = os.environ.get("DEVCONTAINER_DOCKERFILE") or os.path.join(
    ROOT, "build", "docker", "devcontainer", "Dockerfile")
IN_HOUSE = "github.com/jeremyhahn/"
MODULES = ("sdk/go/go.mod", "test/integration/esp32/go.mod")


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


def instructions(text):
    """(keyword, rest) of each instruction, lines joined, comments dropped."""
    lines = [line for line in text.splitlines() if not line.lstrip().startswith("#")]
    for line in re.sub(r"\\\n", " ", "\n".join(lines)).splitlines():
        word, _, rest = line.strip().partition(" ")
        if word:
            yield word.upper(), rest.strip()


def stages(text):
    """name -> {"from": [stage or image], "run": [text], "copy": [context path]}"""
    found, cur = {}, None
    for word, rest in instructions(text):
        if word == "FROM":
            words = [w for w in rest.split() if not w.startswith("--")]
            name = words[2] if len(words) > 2 else str(len(found))
            cur = found[name] = {"from": [words[0]], "run": [], "copy": []}
        elif cur is None:
            continue
        elif word == "RUN":
            cur["run"].append(rest)
            cur["from"] += re.findall(r"--mount=\S*\bfrom=([^,\s]+)", rest)
        elif word in ("COPY", "ADD"):
            source = re.search(r"--from=(\S+)", rest)
            if source:
                cur["from"].append(source.group(1))
            else:
                paths = [w for w in rest.split() if not w.startswith("--")]
                cur["copy"] += [os.path.normpath(p) for p in paths[:-1]]
    return found


def built_from(found, target):
    """The stages a build of `target` runs, itself included."""
    names, todo = [], [target]
    while todo:
        name = todo.pop()
        if name in found and name not in names:
            names.append(name)
            todo += found[name]["from"]
    return names


def go_mod(text):
    """The required modules, and the replacements by module."""
    required, replaced, block = [], {}, None
    for line in text.splitlines():
        words = line.split("//")[0].split()
        if not words:
            continue
        if block is None and len(words) == 2 and words[1] == "(":
            block = words[0]
            continue
        if words == [")"]:
            block = None
            continue
        verb, words = (block, words) if block else (words[0], words[1:])
        if verb == "require":
            required.append(words[0])
        elif verb == "replace":
            replaced[words[0]] = words[words.index("=>") + 1]
    return required, replaced


def problems(dockerfile, read_file):
    """What lets a private module into the esp32 image."""
    found, bad = stages(dockerfile), []
    for name in built_from(found, "esp32"):
        if any("gomodauth" in run for run in found[name]["run"]):
            bad.append(f"stage {name} mounts gomodauth")
        for path in found[name]["copy"]:
            if path == "." or path.split("/")[0] == "xkms":
                bad.append(f"stage {name} copies {path}")
            if os.path.basename(path) != "go.mod":
                continue
            required, replaced = go_mod(read_file(path))
            for module in required:
                if not module.startswith(IN_HOUSE):
                    continue
                to = replaced.get(module, "")
                inside = os.path.normpath(os.path.join(os.path.dirname(path), to))
                if not to.startswith(("./", "../")) or inside.startswith(".."):
                    bad.append(f"{path} requires {module}, which is not from this tree")
    return bad


class Esp32Modules(unittest.TestCase):
    def setUp(self):
        with open(DOCKERFILE, encoding="utf-8") as f:
            self.text = f.read()

    def copied(self):
        found = stages(self.text)
        return {p for name in built_from(found, "esp32") for p in found[name]["copy"]}

    def test_no_private_module_can_be_in_the_image(self):
        self.assertEqual(problems(self.text, read), [])

    def test_the_modules_the_jobs_build_from_are_in_the_image(self):
        self.assertEqual({p for p in self.copied() if p.endswith("go.mod")}, set(MODULES))

    def test_the_images_tag_covers_every_file_its_stages_read(self):
        got = subprocess.run(["make", "-s", "--no-print-directory", "--eval=esp32-inputs: ; @echo $(ESP32_INPUTS)",
                              "esp32-inputs"], cwd=ROOT, capture_output=True, text=True, timeout=120, check=True)
        self.assertLessEqual(self.copied() | {"build/docker/devcontainer/Dockerfile"}, set(got.stdout.split()))

    def test_a_private_module_in_either_go_mod_is_seen(self):
        for path in MODULES:
            for line in (f"require {IN_HOUSE}go-private v1.0.0",
                         f"require (\n\t{IN_HOUSE}go-private v1.0.0 // indirect\n)",
                         f"require {IN_HOUSE}go-private v1.0.0\nreplace {IN_HOUSE}go-private => {IN_HOUSE}other v1.0.0",
                         f"require {IN_HOUSE}go-private v1.0.0\nreplace {IN_HOUSE}go-private => {'../' * 9}other"):
                with self.subTest(go_mod=path, line=line):
                    def changed(p, path=path, line=line):
                        return read(p) + (f"\n{line}\n" if p == path else "")
                    self.assertEqual(problems(self.text, changed),
                                     [f"{path} requires {IN_HOUSE}go-private, which is not from this tree"])

    def test_every_way_into_the_image_is_followed(self):
        private = "FROM go AS modules\nCOPY xkms/go.mod ./\nRUN --mount=type=secret,id=gomodauth \\\n  true\n"
        want = ["stage modules mounts gomodauth", "stage modules copies xkms/go.mod"]
        for how in ("FROM modules AS esp32\n",
                    "FROM modules AS base\nFROM os AS esp32\nCOPY --chown=1:1 --from=base /a /b\n",
                    "FROM os AS esp32\nRUN --mount=type=bind,from=modules,target=/m cp /m/a /b\n"):
            with self.subTest(how=how):
                self.assertEqual(problems(private + how, lambda p: ""), want)
        self.assertEqual(problems(private + "FROM os AS esp32\n", lambda p: ""), [])


if __name__ == "__main__":
    unittest.main()
