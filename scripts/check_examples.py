#!/usr/bin/env python3
"""Keep a document's examples true: check_examples.py [--update] <document.md> <examples.cpp> <examples binary>

In the document, a code block right after <!-- example: FILE#NAME --> must be the region of
FILE (relative to the document) between "// [example: NAME]" and "// [end]", dedented. A text
block right after <!-- output: FILE#NAME --> must be what the examples binary prints after its
"== NAME ==" line, up to the next such line. The binary runs in an empty directory, with
TZ=UTC. Every region of the examples file must be shown in the document.

With --update, the document's blocks are rewritten from the examples instead of checked.
"""
import os
import re
import subprocess
import sys
import tempfile
import textwrap

MARK = re.compile(r"<!-- (example|output): ([^#]+)#([\w-]+) -->\n```\w*\n(.*?)```", re.S)
REGION = re.compile(r"^[ \t]*// \[example: ([\w-]+)\]\n(.*?)^[ \t]*// \[end\]", re.S | re.M)


def main():
    update = sys.argv[1] == "--update"
    document, source, binary = sys.argv[2:5] if update else sys.argv[1:4]
    text = open(document, encoding="utf-8").read()
    regions = {name: textwrap.dedent(body) for name, body in REGION.findall(open(source, encoding="utf-8").read())}

    with tempfile.TemporaryDirectory() as tmp:
        run = subprocess.run([os.path.abspath(binary)], cwd=tmp, env=dict(os.environ, TZ="UTC"),
                             capture_output=True, text=True)
    if run.returncode != 0:
        print(f"FAIL {binary} exited {run.returncode}\n{run.stdout}{run.stderr}")
        return 1
    outputs, current = {}, None
    for line in run.stdout.splitlines(keepends=True):
        header = re.fullmatch(r"== ([\w-]+) ==\n", line)
        if header:
            current = header.group(1)
            outputs[current] = ""
        elif current:
            outputs[current] += line

    if update:
        def replace(match):
            kind, file, name, block = match.groups()
            if os.path.basename(file) != os.path.basename(source):
                return match.group(0)
            new = regions.get(name) if kind == "example" else outputs.get(name)
            if new is None:
                return match.group(0)
            start, end = match.span(4)
            return match.group(0)[:start - match.start()] + new + match.group(0)[end - match.start():]
        open(document, "w", encoding="utf-8").write(MARK.sub(replace, text))
        text = open(document, encoding="utf-8").read()

    failures, shown = 0, set()
    for kind, file, name, block in MARK.findall(text):
        if os.path.basename(file) != os.path.basename(source):
            continue
        expected = regions.get(name) if kind == "example" else outputs.get(name)
        if expected is None:
            print(f"FAIL {document}: {kind} {file}#{name} does not exist")
            failures += 1
        elif block != expected:
            print(f"FAIL {document}: {kind} {file}#{name} differs\n--- document\n{block}--- {kind}\n{expected}")
            failures += 1
        if kind == "example":
            shown.add(name)
    for name in sorted(set(regions) - shown):
        print(f"FAIL {document}: example {name} of {source} is not shown")
        failures += 1
    print(f"{document}: {len(regions)} examples checked; {failures} problems")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
