"""Validate portable docs, samples, test registrations and the public protocol. Standard library only."""
from pathlib import Path
import ast
import json
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
failures = []


def read(path):
    return (ROOT / path).read_text(encoding="utf-8-sig")


def require(condition, message):
    if not condition:
        failures.append(message)


def files(folder, pattern):
    return [p.relative_to(ROOT) for p in (ROOT / folder).rglob(pattern) if "__pycache__" not in p.parts]


pages = [p.relative_to(ROOT) for p in ROOT.glob("*.md")]
for folder in ("Docs", ".skill", "DreamSource", ".github", "ThirdParty"):
    pages += files(folder, "*.md")
for path in pages:
    source = read(path)
    require(source.count("```") % 2 == 0, f"unmatched code fence in {path}")
    require(not re.search(r"(?<![a-zA-Z])(?:X|E|C):[/\\][\w-]", source), f"local path in {path}")
    for url in re.findall(r"\]\(([^)\n]+)\)", source):
        if "://" in url or url.startswith("#"):
            continue
        target = (ROOT / path.parent / url.split("#")[0]).resolve()
        require(target.is_relative_to(ROOT) and target.exists(), f"{path} -> {url}")
    for block in re.findall(r"```json\s*\n(.*?)\n```", source, re.S):
        try:
            json.loads(block)
        except ValueError as error:
            failures.append(f"{path} JSON example: {error}")

for folder in ("Scripts", "Tools"):
    for path in files(folder, "*.py"):
        ast.parse(read(path), filename=str(path))
    for path in files(folder, "*"):
        if path.suffix in (".py", ".ps1", ".cmd"):
            source = read(path)
            require(not re.search(r"(?<![a-zA-Z])(?:X|E|C):[/\\][\w-]", source), f"local path in {path}")

for action in ("create", "diagnose", "verify", "optimize"):
    key = "dream-compute-" + action
    skill = read(Path(".skill") / key / "SKILL.md")
    require(skill.startswith("---\nname: " + key + "\ndescription: "), f"skill front matter {key}")

manifest = json.loads(read("Resources/DreamMCP.json"))
require(manifest["extensions"] == [".dcomp"], "extension mismatch")
verbs = {row["name"] for row in manifest["actions"]}
require(verbs == set("check compile info lookup dump diagnostics reset step inspect preview compare profile".split()), "actions changed")
impl = read("Source/DreamComputeShaderEditor/Private/MCP/DreamComputeMCPActions.cpp")
for row in manifest["actions"]:
    require('TEXT("' + row["name"] + '")' in impl, "no handler " + row["name"])
    require(row["needs"] == ("engine" if row["name"] in ("info", "check", "dump", "lookup", "diagnostics") else "render"),
            "RHI requirement mismatch " + row["name"])
    require(row["args"].get("additionalProperties") is False, "unexpected argument accepted")
for doc in manifest["reference"]:
    require((ROOT / doc["path"]).is_file(), "missing MCP reference " + doc["path"])

# A user who copies the opening program should get exactly the tested example.
example = re.search(r"```text\n(.*?)\n```", read("Docs/language/index.md"), re.S).group(1)
hello = read("DreamSource/Compute/Basics/Hello.dcomp").split("\n", 1)[1]
require(example.strip() == hello.strip(), "language guide Hello drifted from the shipped GPU test")
tests = []
for unit in files("Source", "*.cpp"):
    tests += re.findall(r'IMPLEMENT_\w*AUTOMATION_TEST\(\s*\w+\s*,\s*"(DreamComputeShader\.[^"]+)"', read(unit))
require(len(tests) >= 52 and len(tests) == len(set(tests)), "missing or duplicate automation registration")
codes = json.loads(read("Docs/diagnostics/codes.json"))
require(len(codes) == len({i["code"] for i in codes}) >= 23, "diagnostic numbers missing or duplicated")
if failures:
    print("\n".join(failures), file=sys.stderr)
    raise SystemExit(1)
print(f"RESULT public files OK: {len(pages)} pages, {len(tests)} automation tests, {len(codes)} codes, {len(verbs)} actions")
