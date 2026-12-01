"""Generate the offline Qt change log from a fetched master revision, without importing Tk."""

import argparse
import ast
from html import escape
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parent.parent


def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args]).decode("utf-8")


def extract_history(source):
    assignments = [
        node for node in ast.walk(ast.parse(source))
        if isinstance(node, ast.Assign)
        and any(isinstance(target, ast.Name) and target.id == "CHANGELOG_DATA" for target in node.targets)
    ]
    if len(assignments) != 1:
        raise ValueError("Expected exactly one CHANGELOG_DATA assignment in the master player")
    history = ast.literal_eval(assignments[0].value)
    if not isinstance(history, (tuple, list)) or not history:
        raise ValueError("Master change log is empty or invalid")
    for entry in history:
        if not isinstance(entry, dict) or any(not isinstance(entry.get(key), str) or not entry[key] for key in ("version", "title", "benchmark")):
            raise ValueError("Master change log has invalid release metadata")
        if not isinstance(entry.get("changes"), (tuple, list)) or not entry["changes"] or any(not isinstance(item, str) or not item for item in entry["changes"]):
            raise ValueError("Master change log has invalid release notes")
    return history


def render_page(commit, date, histories):
    parts = [
        '<!DOCTYPE html><html><head><meta charset="utf-8"><title>7ZLAF Studio - Full change log</title></head><body>',
        '<h1>7ZLAF Studio - Full change log</h1>',
        f'<p>Master build source: {escape(commit)}<br>Commit date: {escape(date)}</p>',
        '<p>Release notes and benchmarks reproduced from master. These describe the production player, not features connected in the experimental Qt preview.</p>',
    ]
    for platform, history in histories:
        parts.append(f'<h2>{escape(platform)}</h2>')
        for entry in history:
            parts.append(f'<h3>{escape(entry["version"])} - {escape(entry["title"])}</h3>')
            parts.append(f'<p><b>Benchmark:</b> {escape(entry["benchmark"])}</p><ul>')
            parts.extend(f'<li>{escape(item)}</li>' for item in entry["changes"])
            parts.append('</ul>')
    parts.append('</body></html>')
    return '\n'.join(parts) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ref", default="origin/master", help="Fetched master revision to snapshot (default: origin/master)")
    args = parser.parse_args()
    commit = git("rev-parse", "--verify", f"{args.ref}^{{commit}}").strip()
    date = git("show", "-s", "--format=%cI", commit).strip()
    windows = extract_history(git("show", f"{commit}:windows/src/7zlaf_player.py"))
    linux = extract_history(git("show", f"{commit}:linux/7ZLAF_Studio_Portable/7zlaf_player.py"))
    histories = [("Windows and Linux release history", windows)] if windows == linux else [("Windows release history", windows), ("Linux release history", linux)]
    output = Path(__file__).with_name("full-changelog.html")
    with output.open("w", encoding="utf-8", newline="\n") as page:
        page.write(render_page(commit, date, histories))
    print(f"Updated {output.name} from master {commit}: {len(windows)} Windows / {len(linux)} Linux releases")


if __name__ == "__main__":
    main()
