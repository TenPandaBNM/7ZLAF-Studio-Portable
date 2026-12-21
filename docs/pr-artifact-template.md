# 7ZLAF pull request artifact template

Use this as the Markdown body for a GitHub pull request artifact on
TenPandaBNM/7ZLAF-Studio-Portable. One artifact per PR, named e.g.
`evidence` (or `ui-retest`, `cli-help` when a PR needs more than one).
Delete sections that do not apply rather than leaving them empty.

Publish once Benjamin has enabled "Pull Request Artifacts" in GitHub
Feature Preview (profile picture → Feature preview → Pull Request
Artifacts → Enable) and approved posting. Publishing again under the
same name updates that artifact rather than creating a second one.

With screenshots or video, use the GitHub CLI extension — reference each
file in the Markdown with ordinary image syntax, then pass it with
`--attach` so it is uploaded and the local path swapped for the uploaded
one:

```text
gh extension install github/gh-pr-artifact
gh pr-artifact publish https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/pull/{pr_number} \
  --name evidence --body-file report.md \
  --attach ./screenshots/before.png \
  --attach ./screenshots/after.png
```

That pins the artifact to the PR's current head commit; add
`--commit {full_commit_sha}` to pin it to a specific commit instead.

Or publish Markdown with the REST API:

PUT /repos/TenPandaBNM/7ZLAF-Studio-Portable/pulls/{pr_number}/artifacts/{name}

---

# Evidence — PR #{pr_number}: {title}

- **Commit:** `{short_sha}` ({commit_message})
- **Branch:** `{branch}` → `master`
- **Issues:** #{issue} {, #issue}
- **Version:** {x.y.z}
- **Prepared by:** PandaBot at Benjamin's request, {date}

## What changed

{Two or three sentences: the behaviour before, the behaviour now, and
where in the code it lives. Name files/modules, not just symptoms.}

## Why

{The issue or goal this serves, and what "done" looks like.}

## Evidence

### UI retest (issues #49, #51, #53, #55)

Window size × UI scale matrix. Mark each cell Pass / Clips / N/A and
attach a screenshot for any cell that is not a clean pass.

| Window | 100% | 150% | 200% |
| --- | --- | --- | --- |
| 860×620 |  |  |  |
| 1200×800 |  |  |  |

- Theme checked: dark / light
- Design sign-off (#49): {matches intended design? notes}
- Screenshots: {before/after image links}

### Tests and self-tests

| Check | Result | Notes |
| --- | --- | --- |
| {self-test name} | Pass/Fail | {what it covers} |
| CI | Pass/Fail | {link to run} |
| VirusTotal gate | Pass/Fail | {release PRs only} |

### Audio / ripping (when touched)

- Output route tested: {WASAPI Exclusive / ALSA direct / other}
- Sample rates / formats: {e.g. 44.1 kHz CD, .7ZLAF V6 encode}
- CTDB verification: {match / repaired / no match}
- Listening check: {who listened, on what hardware, result}
- Visualiser sync (#54): {ahead / in sync / behind, buffer size}

### Touch input (issue #52)

- Hardware: {device, OS}
- Result: {tap, scroll, drag, no double-fire}
- Checklist reference: {link}

### CLI (issue #44)

```text
$ 7zlaf-cli {command} --help
{paste actual output}
```

## Risks and regressions to watch

- {Anything this change could break, and how it was checked.}
- {Known limitations deliberately left for a follow-up issue.}

## Reviewer checklist

- [ ] Evidence matches the commit named above
- [ ] Screenshots/output are from this branch, not master
- [ ] Linked issues can close / stay open (say which)
- [ ] No version strings or README screenshots left stale (#5)
