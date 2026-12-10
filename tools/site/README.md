# tools/site

Static site generator for the docs, manual and devlog.

```sh
pip install markdown
python3 tools/site/build.py            # writes site/
```

- Source of truth is the markdown in the repo. Never edit `site/` by hand.
- `site/` is build output and is not committed (`.gitignore`). A committed copy goes stale with the next doc change, and nothing reads it: the Pages workflow builds its own.
- Mermaid diagrams render in the browser (loaded from the jsDelivr CDN). Offline, diagrams show as readable source.
- `style.css` and `app.js` are copied into `site/assets/`. `app.js` provides theme toggle, Keel syntax highlighting, search (`/` to focus), copy buttons and TOC tracking.
- `check_links.py site/` fails on any internal link or `#anchor` that does not resolve. The CI `site` lane runs the build and then the check (`tools/ci/lane.sh site`).
- On pushes to `main`, `.github/workflows/pages.yml` publishes `site/` to GitHub Pages. Enable it once: repository Settings → Pages → Source: *GitHub Actions*.
