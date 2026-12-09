#!/usr/bin/env python3
"""Guardrail laws for every workflow in .github/workflows (ADR-0013). Usage: check_workflow.py <repo-root>

CI-001  ci.yml: ci-ok runs always() and needs every other job, so no job can fail without blocking merges.
CI-002  every `run:` step calls tools/ci/lane.sh (or installs a pinned pip tool), so CI == local.
CI-003  every job is time-boxed: <= 10 minutes in workflows that gate pushes/PRs (the PR budget),
        <= 30 minutes in scheduled workflows (nightly), <= 360 in workflows only a person can start
        (workflow_dispatch alone: the long fuzz runs of KEEL-019).
CI-004  only first-party actions pinned to a major version; workflow token read-only; job-level write
        access only for Pages deployment (pages: write, id-token: write), and issues: write only in
        workflows no push or pull request can start (filing fuzz crashes, KEEL-019).
CI-005  every matrix leg defines every matrix field it uses, and names a real CMake preset.
Exit 77 (ctest "skipped") if PyYAML is missing locally; CI (KEEL_CI=1) treats that as failure.
"""
import json, os, re, sys

root = sys.argv[1]
try:
    import yaml
except ImportError:
    print("PyYAML not installed: pip install pyyaml")
    sys.exit(1 if os.environ.get("KEEL_CI") else 77)

ACTIONS = r"actions/(checkout|setup-python|cache|upload-artifact|upload-pages-artifact|deploy-pages)@v\d+"
JOB_PERMISSIONS = {"contents": "read", "pages": "write", "id-token": "write"}
lanes = set(re.findall(r"^lane_(\w+)\(\)", open(os.path.join(root, "tools/ci/lane.sh")).read(), re.M))
presets = {p["name"] for p in json.load(open(os.path.join(root, "CMakePresets.json")))["configurePresets"]}
wf_dir = os.path.join(root, ".github/workflows")
errs, summary = [], []

for name in sorted(os.listdir(wf_dir)):
    if not name.endswith((".yml", ".yaml")):
        continue
    wf = yaml.safe_load(open(os.path.join(wf_dir, name)))
    jobs = wf["jobs"]
    triggers = set(wf.get(True) or wf.get("on") or {})  # PyYAML reads the key `on:` as True
    gates = bool(triggers & {"push", "pull_request"})
    budget = 10 if gates else (360 if triggers == {"workflow_dispatch"} else 30)
    allowed = dict(JOB_PERMISSIONS, **({} if gates else {"issues": "write"}))
    summary.append(f"{name}: {len(jobs)} jobs")
    if wf.get("permissions") != {"contents": "read"}:
        errs.append(f"CI-004: {name}: workflow permissions must be {{contents: read}}")
    for job_name, job in jobs.items():
        where = f"{name}: job {job_name}"
        if job.get("timeout-minutes", 999) > budget:
            errs.append(f"CI-003: {where} lacks timeout-minutes <= {budget}")
        for key, value in (job.get("permissions") or {}).items():
            if allowed.get(key) != value:
                errs.append(f"CI-004: {where} asks for {key}: {value}")
        for step in job["steps"]:
            uses, run = step.get("uses"), step.get("run", "")
            if uses and not re.fullmatch(ACTIONS, uses):
                errs.append(f"CI-004: {where} uses {uses}")
            if run and not re.match(r"(tools/ci/lane\.sh \w+|python3 -m pip install --quiet [\w.=-]+(==[\w.]+)?)", run):
                errs.append(f"CI-002: {where} has logic outside lane.sh: {run!r}")
            for lane in re.findall(r"lane\.sh (\w+)", run):
                if lane not in lanes:
                    errs.append(f"CI-002: {where} calls unknown lane {lane!r}")
        legs = job.get("strategy", {}).get("matrix", {}).get("include", [])
        used = set(re.findall(r"matrix\.(\w+)", json.dumps(job)))
        for leg in legs:
            if used - set(leg):
                errs.append(f"CI-005: {name}: matrix leg {leg.get('name')} lacks {sorted(used - set(leg))}")
            if "preset" in leg and leg["preset"] not in presets:
                errs.append(f"CI-005: {name}: matrix leg {leg.get('name')} uses unknown preset {leg['preset']}")
    if name == "ci.yml":
        gate = jobs.get("ci-ok", {})
        if gate.get("if") != "always()":
            errs.append("CI-001: ci-ok must have `if: always()`")
        missing = set(jobs) - {"ci-ok"} - set(gate.get("needs", []))
        if missing:
            errs.append(f"CI-001: ci-ok does not need {sorted(missing)}, so their failures would not block merges")

print("\n".join(errs) or "workflows OK: " + ", ".join(summary))
sys.exit(1 if errs else 0)
