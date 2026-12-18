#!/usr/bin/env python3
"""Collect the exact third-party GPL/LGPL sources shipped in Amiberry's Apple builds.

Distributing Amiberry binaries that contain third-party GPL/LGPL code requires
offering the exact corresponding source (GPLv2 S3 / GPLv3 S6 / LGPL S4). This
tool builds the source archive that is published as an asset of every release
tag, next to the Apple binaries.

Two phases:

  scan      Run on the build machine, right after a macOS build. Inspects the
            dylibs dylibbundler copied into the .app bundle, maps each one back
            to the Homebrew formula (and exact keg version) it was poured from,
            and records the formula metadata. Cheap: no downloads.

  assemble  Run once per release. Takes one or more scan files, unions the
            components, downloads each formula's upstream source tarball
            (urls.stable.url, verifying the formula's sha256), the exact
            homebrew-core formula file for that version (which carries any
            patches Homebrew applied) and any external patch files, and packs
            everything with a manifest into
            amiberry-<tag>-third-party-sources.tar.xz.

Which components are archived is not hard-coded: anything whose Homebrew
licence string contains GPL or LGPL and whose dylibs are found in a bundle is
archived (libmpeg2, libmpg123, FFmpeg, x264, x265, LAME, libserialport, glib,
... whichever the runner's brew actually shipped). Builds that compile their
libraries from source and link them statically (MACOS_DEPS_FROM_SOURCE: the
Intel slice and the Mac App Store build) leave no dylib to find; CMake lists
their GPL/LGPL ones in build/third-party-from-source.json, which `scan
--from-source` records and `assemble` fetches at the pinned tag, commit or
checksummed tarball. Components already in the
Amiberry repository (external/mt32emu, external/floppybridge, ...) are listed
in the manifest but not duplicated: the tagged Amiberry source tree is their
corresponding source. Permissively licensed dependencies are listed for
transparency; no source offer is owed for them.

Usage:
  collect-third-party-sources.py scan \
      --app build/Amiberry.app --variant macos --arch arm64 \
      --from-source build/third-party-from-source.json \
      --out third-party-scan-arm64.json
  collect-third-party-sources.py assemble \
      --scan third-party-scan-x86_64.json --scan third-party-scan-arm64.json \
      --tag v8.5.0 --out amiberry-v8.5.0-third-party-sources.tar.xz

The Mac App Store (MACOS_APP_STORE=ON) and iOS builds are built outside this
repository's CI; run `scan` for those bundles locally and pass the scan files
to `assemble` so a single archive can cover every distributed variant.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
SOURCE_ROOT_DEFAULT = SCRIPT_DIR.parent.parent

# dylibs that dylibbundler copies into the bundle but that do not come from
# Homebrew. Their corresponding source is offered elsewhere.
IN_TREE_DYLIBS = {
    "libcapsimage.dylib": {
        "component": "capsimage",
        "source": "Amiberry repository, external/capsimage",
        "licence": "LicenseRef-KryoFlux-NC (non-commercial; excluded from Mac App Store builds)",
    },
    "libfloppybridge.dylib": {
        "component": "floppybridge",
        "source": "Amiberry repository, external/floppybridge",
        "licence": "MPL-2.0 OR GPL-2.0-or-later",
    },
    "libmt32emu.dylib": {
        "component": "mt32emu",
        "source": "Amiberry repository, external/mt32emu",
        "licence": "LGPL-2.1-or-later (statically linked)",
    },
}
EXTERNAL_PLUGINS = {
    "qemu-uae.dylib": {
        "component": "qemu-uae",
        "source": "https://github.com/BlitterStudio/amiberry-qemu-uae (own source offer)",
        "licence": "GPL-2.0-or-later",
    },
}
# Binaries the app bundles that are built from another BlitterStudio
# repository: their corresponding source is that repository at the release
# the binary names in its AmigaOS $VER string.
OWN_PROJECT_BINARIES = {
    "host-quit": {
        "repo": "BlitterStudio/host-tools",
        "binary": "whdboot/host-quit",
        "version_re": rb"\$VER: Host-Quit (\d+(?:\.\d+)+)",
    },
}

HOMEBREW_CORE = "Homebrew/homebrew-core"
CORE_RAW = "https://raw.githubusercontent.com/Homebrew/homebrew-core"
CORE_API = "https://api.github.com/repos/Homebrew/homebrew-core"


def die(msg: str) -> "NoReturn":  # type: ignore[valid-type]
    print(f"error: {msg}", file=sys.stderr)
    sys.exit(1)


def info(msg: str) -> None:
    print(f"==> {msg}")


def run(cmd: list[str], **kw) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def curl(url: str, dest: Path, max_bytes: int | None = None, verified_later: bool = False) -> None:
    # No Authorization header here: these are public upstream/homebrew URLs;
    # authenticated requests go through github_api() only.
    cmd = ["curl", "-fsSL", "--retry", "3", "--connect-timeout", "30", url, "-o", str(dest)]
    r = subprocess.run(cmd)
    # curl exit 60: the server's certificate failed verification (upstream
    # sites do let them expire; sigrok.org did at v8.5.0). When the caller
    # checks the download against a known sha256 afterwards, that hash, not
    # TLS, is what proves the file, so retry without certificate checks.
    if r.returncode == 60 and verified_later:
        print(f"    warning: TLS certificate check failed for {url}; "
              f"retrying without it, the sha256 check still applies", file=sys.stderr)
        r = subprocess.run(cmd[:1] + ["--insecure"] + cmd[1:])
    if r.returncode != 0:
        die(f"download failed (curl exit {r.returncode}): {url}")
    if not dest.is_file() or dest.stat().st_size == 0:
        die(f"download produced nothing: {url}")
    if max_bytes and dest.stat().st_size > max_bytes:
        die(f"download too large ({dest.stat().st_size} bytes): {url}")


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def is_copyleft(licence: str) -> bool:
    """True for any SPDX string that grants GPL/LGPL terms (incl. dual/tri licences)."""
    return "GPL" in licence  # GPL-2.0-only, GPL-3.0-or-later, LGPL-2.1-or-later, ....


# ---------------------------------------------------------------------------
# scan
# ---------------------------------------------------------------------------

def brew_prefix(brew: str) -> Path:
    r = run([brew, "--prefix"])
    if r.returncode != 0:
        die(f"could not locate Homebrew: {r.stderr.strip()}")
    return Path(r.stdout.strip())


def brew_installed_json(brew: str) -> dict:
    r = run([brew, "info", "--json=v2", "--installed", "--quiet"])
    if r.returncode != 0:
        die(f"brew info --json=v2 --installed failed: {r.stderr.strip()}")
    return json.loads(r.stdout)


def cellar_dylib_index(prefix: Path) -> dict[str, set[tuple[str, str]]]:
    """Map dylib filename -> {(formula, keg_version)} across every installed keg.

    Follows symlinks (Homebrew ships libfoo.dylib -> libfoo.1.dylib -> libfoo.1.2.3.dylib),
    so a bundled file matches whichever name dylibbundler copied it under.
    """
    index: dict[str, set[tuple[str, str]]] = {}
    cellar = prefix / "Cellar"
    if not cellar.is_dir():
        die(f"no Homebrew Cellar at {cellar}")
    for formula_dir in sorted(cellar.iterdir()):
        if not formula_dir.is_dir():
            continue
        for keg in sorted(formula_dir.iterdir()):
            lib = keg / "lib"
            if not lib.is_dir():
                continue
            for root, _dirs, files in os.walk(lib):
                # dylibs live at lib/ or one level below (lib/gettext, ...); deeper
                # trees only contain headers/plugins.
                if Path(root).parent != lib and Path(root) != lib:
                    continue
                for name in files:
                    if name.endswith(".dylib"):
                        index.setdefault(name, set()).add((formula_dir.name, keg.name))
    return index


def bundle_dylibs(app: Path) -> list[Path]:
    dylibs: list[Path] = []
    for sub in ("Contents/Frameworks", "Contents/Resources/plugins", "plugins"):
        d = app / sub
        if d.is_dir():
            dylibs.extend(sorted(p for p in d.iterdir() if p.suffix == ".dylib"))
    return dylibs


def dylib_install_basename(path: Path) -> str:
    r = run(["otool", "-D", str(path)])
    if r.returncode != 0:
        die(f"otool -D failed for {path}: {r.stderr.strip()}")
    lines = [l for l in r.stdout.splitlines() if l.strip() and not l.startswith(str(path))]
    if not lines:
        return path.name
    return lines[0].strip().rsplit("/", 1)[-1]


def text_section_digest(path: Path) -> str | None:
    """sha256 of a Mach-O's __TEXT,__text bytes. install_name_tool and
    re-signing rewrite load commands and signatures, never the code, so the
    bundled copy and the keg it came from share this digest. otool prints
    "<address> <words...>" lines after a "(__TEXT,__text) section" header
    (older versions: "Contents of (__TEXT,__text) section"); the addresses
    are left out in case the section moved."""
    r = run(["otool", "-s", "__TEXT", "__text", str(path)])
    if r.returncode != 0:
        return None
    lines = r.stdout.splitlines()
    for i, line in enumerate(lines):
        if "(__TEXT,__text) section" in line:
            words = [w for l in lines[i + 1:] for w in l.split()[1:]]
            return hashlib.sha256(" ".join(words).encode()).hexdigest() if words else None
    return None


def keg_dylib(prefix: Path, formula: str, keg: str, name: str) -> Path | None:
    lib = prefix / "Cellar" / formula / keg / "lib"
    for p in [lib / name, *sorted(lib.glob(f"*/{name}"))]:
        if p.exists():
            return p
    return None


def bundled_keg(prefix: Path, formula: str, kegs: list[str], dylib: Path, name: str) -> str:
    """Which of several installed kegs a bundled dylib was copied from."""
    want = text_section_digest(dylib)
    matches = []
    if want:
        for keg in kegs:
            p = keg_dylib(prefix, formula, keg, name)
            if p and text_section_digest(p) == want:
                matches.append(keg)
    if len(matches) != 1:
        die(f"{formula}: cannot tell which installed keg {dylib.name} was copied from "
            f"(kegs {kegs}; code matches {matches}). Remove the stale kegs or rebuild.")
    print(f"    {formula}: kegs {kegs} installed; {dylib.name} matches {matches[0]}")
    return matches[0]


def catalogue_gpl_components(catalogue_path: Path, variants: list[str]) -> list[dict]:
    """GPL/LGPL components whose source already lives in the Amiberry repository."""
    if not catalogue_path.is_file():
        die(f"licence catalogue not found: {catalogue_path}")
    catalogue = json.loads(catalogue_path.read_text())
    out = []
    for comp in catalogue.get("components", []):
        if not is_copyleft(comp.get("licence", "")):
            continue
        if not set(comp.get("platforms", [])) & set(variants):
            continue
        out.append(
            {
                "id": comp.get("id"),
                "name": comp.get("name"),
                "version": comp.get("version", ""),
                "licence": comp.get("licence"),
                "url": comp.get("url"),
            }
        )
    return sorted(out, key=lambda c: c["id"] or "")


def from_source_components(path: Path) -> list[dict]:
    """GPL/LGPL libraries the build compiled from source (cmake/ThirdPartySources.cmake)."""
    if not path.is_file():
        die(f"from-source component list not found: {path} (written when CMake configures)")
    components = json.loads(path.read_text()).get("components", [])
    for comp in components:
        if not comp.get("id") or not comp.get("version"):
            die(f"{path}: component without id or version: {comp}")
        if not (comp.get("git_repository") and comp.get("git_ref")) and not (comp.get("url") and comp.get("sha256")):
            die(f"{path}: {comp['id']} names neither a git ref nor a checksummed URL")
    return sorted(components, key=lambda c: c["id"])


def cmd_scan(args) -> None:
    app = Path(args.app).resolve()
    if not app.is_dir():
        die(f"app bundle not found: {app}")
    built = from_source_components(Path(args.from_source)) if args.from_source else []
    prefix = brew_prefix(args.brew)
    info(f"Homebrew prefix: {prefix}")

    index = cellar_dylib_index(prefix)
    formulas = {f["name"]: f for f in brew_installed_json(args.brew).get("formulae", [])}

    gpl: dict[str, dict] = {}
    permissive: dict[str, dict] = {}
    in_tree: dict[str, dict] = {}
    external: dict[str, dict] = {}
    unknown: list[str] = []

    for dylib in bundle_dylibs(app):
        basename = dylib.name
        if basename in IN_TREE_DYLIBS:
            meta = IN_TREE_DYLIBS[basename]
            entry = in_tree.setdefault(
                meta["component"],
                {"component": meta["component"], "source": meta["source"], "licence": meta["licence"], "dylibs": []},
            )
            entry["dylibs"].append(basename)
            continue
        if basename in EXTERNAL_PLUGINS:
            meta = EXTERNAL_PLUGINS[basename]
            entry = external.setdefault(
                meta["component"],
                {"component": meta["component"], "source": meta["source"], "licence": meta["licence"], "dylibs": []},
            )
            entry["dylibs"].append(basename)
            continue

        name = basename if index.get(basename) else dylib_install_basename(dylib)
        candidates = index.get(name)
        if not candidates:
            unknown.append(f"{dylib.relative_to(app.parent)}")
            continue
        if len({c[0] for c in candidates}) > 1:
            unknown.append(f"{dylib.relative_to(app.parent)} (ambiguous formulae: "
                           f"{', '.join(sorted(f'{f}@{v}' for f, v in candidates))})")
            continue
        formula_name = next(iter(candidates))[0]
        kegs = sorted(v for (f, v) in candidates if f == formula_name)
        # Several kegs of the formula installed: check which one the bundled
        # copy really came from rather than guessing from the versions.
        keg_version = kegs[0] if len(kegs) == 1 else bundled_keg(prefix, formula_name, kegs, dylib, name)
        formula = formulas.get(formula_name)
        if formula is None:
            unknown.append(f"{dylib.relative_to(app.parent)} (formula {formula_name} not reported installed)")
            continue
        licence = formula.get("license") or "(licence not declared)"
        target = gpl if is_copyleft(licence) else permissive
        entry = target.setdefault(
            formula_name,
            {
                "formula": formula_name,
                "keg_version": keg_version,
                "stable_version": formula.get("versions", {}).get("stable", ""),
                "licence": licence,
                "homepage": formula.get("homepage", ""),
                "dylibs": [],
            },
        )
        if entry["keg_version"] != keg_version:
            die(f"{formula_name}: bundle mixes kegs {entry['keg_version']} and {keg_version}")
        entry["dylibs"].append(basename)

    for entry in list(gpl.values()) + list(permissive.values()) + list(in_tree.values()) + list(external.values()):
        entry["dylibs"] = sorted(set(entry["dylibs"]))

    if unknown and not args.allow_unknown:
        die(
            "unmapped dylibs in the bundle (no Homebrew formula, not a known in-tree "
            "or external plugin binary):\n  " + "\n  ".join(unknown) + "\n"
            "Either Homebrew upgraded the formula since this bundle was built (the "
            "old keg is gone — rebuild before scanning), the dylib comes from a "
            "formula not in the Cellar, or it needs an entry in IN_TREE_DYLIBS/"
            "EXTERNAL_PLUGINS. Use --allow-unknown to record it as unaccounted."
        )

    scan = {
        "schema": 1,
        "variant": args.variant,
        "arch": args.arch,
        "app": str(app),
        "homebrew_prefix": str(prefix),
        "scanned_at_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "gpl_components": sorted(gpl.values(), key=lambda c: c["formula"]),
        "permissive_components": sorted(permissive.values(), key=lambda c: c["formula"]),
        "in_tree_components": sorted(in_tree.values(), key=lambda c: c["component"]),
        "external_plugins": sorted(external.values(), key=lambda c: c["component"]),
        "source_built_components": built,
        "unresolved_dylibs": sorted(unknown),
    }
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(scan, indent=2) + "\n")

    info(f"variant {args.variant} ({args.arch}) scan written to {out}")
    for c in scan["gpl_components"]:
        print(f"    GPL/LGPL  {c['formula']} {c['keg_version']} [{c['licence']}] -> {', '.join(c['dylibs'])}")
    for c in scan["permissive_components"]:
        print(f"    permissive {c['formula']} {c['keg_version']} [{c['licence']}] (no source offer owed)")
    for c in scan["in_tree_components"]:
        print(f"    in-tree   {c['component']} (source already in the Amiberry repository)")
    for c in scan["external_plugins"]:
        print(f"    external  {c['component']} ({c['source']})")
    for c in built:
        print(f"    built     {c['id']} {c['version']} [{c['licence']}] (static, from source)")
    if unknown:
        print(f"    UNACCOUNTED: {unknown}")


# ---------------------------------------------------------------------------
# assemble
# ---------------------------------------------------------------------------

def formula_path_in_core(formula: str) -> str:
    # Homebrew shards homebrew-core as Formula/lib/ for lib*-prefixed names
    # and Formula/<first character>/ otherwise (non-letters go to Formula/@/);
    # see CoreTap#new_formula_subdirectory.
    shard = "lib" if formula.startswith("lib") else (formula[0].lower() if formula[0].isalpha() else "@")
    return f"Formula/{shard}/{formula}.rb"


def github_token() -> str | None:
    for var in ("GH_TOKEN", "GITHUB_TOKEN"):
        if os.environ.get(var):
            return os.environ[var]
    return None


def github_api(url: str, token: str | None) -> dict | list:
    cmd = ["curl", "-fsSL", "--retry", "3", "--connect-timeout", "30"]
    if token:
        cmd += ["-H", f"Authorization: Bearer {token}"]
    cmd.append(url)
    r = run(cmd)
    if r.returncode != 0:
        die(f"GitHub API request failed: {url}\n{r.stderr.strip()}")
    return json.loads(r.stdout)


def split_keg(keg_version: str) -> tuple[str, int]:
    """'0.5.1_1' -> ('0.5.1', 1); 'r3222' -> ('r3222', 0).

    A trailing _N on a keg directory is the formula's packaging revision
    (revision N in the .rb), not part of the upstream version.
    """
    if "_" in keg_version:
        upstream, _, suffix = keg_version.rpartition("_")
        if suffix.isdigit():
            return upstream, int(suffix)
    return keg_version, 0


def text_pkg_revision(rb_text: str) -> int | None:
    """Top-level `revision N` stanza (packaging revision, not a git ref)."""
    m = re.search(r'^  revision (\d+)$', rb_text, re.MULTILINE)
    return int(m.group(1)) if m else None


def formula_version(rb_text: str) -> str | None:
    m = re.search(r'^\s*version "([^"]+)"', rb_text, re.MULTILINE)
    return m.group(1) if m else None


def version_from_source(url: str, tag: str | None) -> str:
    """The version brew derives for the common source forms: a release
    archive named <name>-<version>.<ext>, or a git tag such as v1.2.3.
    Empty when neither applies, so the formula cannot match a keg."""
    m = re.search(r'(?:^|[-_])v?(\d+(?:\.\d+)+)\.(?:tar(?:\.\w+)?|tgz|tbz2?|txz|zip)$',
                  url.rsplit("/", 1)[-1])
    if m:
        return m.group(1)
    if tag:
        m = re.fullmatch(r'(?:[A-Za-z_-]*?)v?(\d+(?:\.\d+)+)', tag)
        if m:
            return m.group(1)
    return ""


def fetch_formula_rb(formula: str, keg_version: str, formulae_dir: Path,
                     origin_dir: Path, token: str | None, brew: str) -> Path:
    """Download the homebrew-core formula file for exactly keg_version.

    keg_version is the full keg directory name (e.g. 0.5.1_1); the formula's
    upstream version *and* packaging revision must both match. A formula's
    `version` is often implicit (derived from the stable URL), so a text
    match alone is not enough: when the file carries no explicit `version`
    stanza, brew's own parser decides whether it is the right one.

    The file is stored under <formula>/<keg_version>/ so two builds with
    different versions of the same formula (Intel + ARM legs) coexist.
    """
    upstream, pkg_rev = split_keg(keg_version)
    core_path = formula_path_in_core(formula)
    dest = formulae_dir / formula / keg_version / f"{formula}.rb"
    dest.parent.mkdir(parents=True, exist_ok=True)
    origin_dir.mkdir(parents=True, exist_ok=True)
    origin_file = origin_dir / f"{formula}-{keg_version}.origin"
    probe_dir = origin_dir.parent / "probes" / formula / keg_version
    probe_dir.mkdir(parents=True, exist_ok=True)

    def save(text: str, origin: str) -> None:
        dest.write_text(text)
        origin_file.write_text(origin + "\n")

    def matches(text: str) -> bool:
        explicit = formula_version(text)
        if explicit is not None:
            if explicit != upstream:
                return False
            rev = text_pkg_revision(text)
            # No `revision N` stanza means packaging revision 0.
            return (rev if rev is not None else 0) == pkg_rev
        # No explicit version stanza: let brew derive it from the URL. The
        # probe must be named <formula>.rb so brew can derive the class name.
        probe = probe_dir / f"{formula}.rb"
        probe.write_text(text)
        try:
            spec = parse_formula(probe, brew)
        except SystemExit:
            return False
        return (spec.get("version") == upstream
                and int(spec.get("pkg_revision") or 0) == pkg_rev)

    head_url = f"{CORE_RAW}/HEAD/{core_path}"
    r = run(["curl", "-fsSL", "--retry", "3", head_url])
    if r.returncode == 0 and r.stdout.strip():
        if matches(r.stdout):
            save(r.stdout, head_url)
            return dest
        info(f"{formula}: HEAD formula does not match installed keg {keg_version}; "
             f"walking homebrew-core history")
    else:
        info(f"{formula}: could not fetch HEAD formula ({r.stderr.strip()}); "
             f"walking homebrew-core history")

    commits: list[dict] = []
    for page in range(1, 4):  # up to 300 commits; formulae rarely lag further
        batch = github_api(f"{CORE_API}/commits?path={core_path}&per_page=100&page={page}", token)
        if not isinstance(batch, list) or not batch:
            break
        commits.extend(batch)
        if len(batch) < 100:
            break
    if not commits:
        die(f"{formula}: no homebrew-core history found for {core_path}")

    # Formulae with an explicit `version` are checked by text (fast); the
    # derived-version ones need a brew parse each, so bound that work.
    parsed = 0
    for commit in commits:
        sha = commit["sha"]
        raw_url = f"{CORE_RAW}/{sha}/{core_path}"
        r = run(["curl", "-fsSL", "--retry", "2", raw_url])
        if r.returncode != 0:
            continue
        if formula_version(r.stdout) is None:
            parsed += 1
            if parsed > 50:
                break
        if matches(r.stdout):
            save(r.stdout, raw_url)
            return dest
    die(f"{formula}: no homebrew-core revision found carrying version {upstream} "
        f"revision {pkg_rev} (checked {len(commits)} commits, {parsed} needed a "
        f"brew parse). Pin a newer bottle or add the source URL to this "
        f"archive manually.")


def parse_formula_via_brew(rb_path: Path, brew: str) -> "dict | None":
    """url/checksum/licence straight from brew's own formula parser.

    Returns None when brew cannot load the file (e.g. historical formulae
    whose DSL today's brew rejects); the caller falls back to a regex parse.
    """
    # Named so Homebrew can derive the class name; HOMEBREW_DEVELOPER in the
    # environment keeps `brew ruby` from flipping persistent developer mode on.
    named = rb_path.parent / rb_path.name
    code = (
        "f = Formulary.factory(ARGV[0]);"
        "require 'json';"
        "license = begin;"
        "  SPDX.license_expression_to_string(f.license);"
        "rescue StandardError;"
        "  f.license.to_s;"
        "end;"
        "puts({url: f.stable.url,"
        " checksum: (f.stable.checksum&.to_s rescue nil),"
        " tag: f.stable.specs[:tag],"
        " revision: f.stable.specs[:revision],"
        " pkg_revision: f.revision,"
        " license: license,"
        " version: f.version.to_s}.to_json)"
    )
    r = run([brew, "ruby", "-e", code, str(named)], env={**os.environ, "HOMEBREW_DEVELOPER": "1"})
    if r.returncode != 0:
        return None
    return json.loads(r.stdout)


def parse_formula_via_regex(rb_path: Path) -> dict:
    """Fallback parser when brew cannot load a historical formula file.

    Top-level stanzas are indented two spaces; resource/bottle blocks are
    deeper, so anchored patterns pick the formula's own url/sha256.
    """
    text = rb_path.read_text()

    def first(pattern):
        m = re.search(pattern, text, re.MULTILINE)
        return m.group(1) if m else None

    # Both the old `tag "x"` lines and today's `url "...",` followed by
    # `tag: "x"` / `revision: "x"` continuation lines.
    url = first(r'^  url "([^"]+)",?$')
    tag = first(r'^ {4,}tag:? "([^"]+)",?$')
    revision = first(r'^ {4,}revision:? "([^"]+)",?$')
    checksum = first(r'^  sha256 "([0-9a-f]{64})"$')
    licence = first(r'^  license "([^"]+)"$')
    if not url:
        die(f"could not parse a stable url from {rb_path}")
    pkg_rev = text_pkg_revision(text)
    # brew derives an implicit version from the url; do the same for the
    # common forms, or a formula without a `version` stanza never matches.
    version = formula_version(text) or version_from_source(url, tag)
    return {"url": url, "checksum": checksum, "tag": tag, "revision": revision,
            "pkg_revision": pkg_rev if pkg_rev is not None else 0,
            "license": licence or "", "version": version, "parser": "regex"}


def parse_formula(rb_path: Path, brew: str) -> dict:
    spec = parse_formula_via_brew(rb_path, brew)
    if spec is not None:
        return spec
    info(f"brew could not parse {rb_path.name} (historical DSL?); using a regex parse")
    return parse_formula_via_regex(rb_path)


PATCH_BLOCK_RE = re.compile(r'patch(?:\s+:p\d+)?\s+do\b(?P<body>.*?)^\s*end\b', re.DOTALL | re.MULTILINE)


def external_patches(rb_text: str) -> list[dict]:
    """Homebrew `patch do ... end` blocks that carry data outside the .rb.

    url-patches are downloaded from their declared URL (with the formula's
    sha256); file-patches live in the homebrew-core repository itself under
    the declared path (e.g. Patches/<formula>/foo.patch) and are fetched
    from the same commit as the formula file. Inline __END__ DATA patches
    are already inside the .rb we archive.
    """
    patches = []
    for m in PATCH_BLOCK_RE.finditer(rb_text):
        body = m.group("body")

        def stanza(pattern):
            s = re.search(pattern, body)
            return s.group(1) if s else None

        url = stanza(r'url\s+"([^"]+)"')
        file = stanza(r'file\s+"([^"]+)"')
        sha = stanza(r'sha256\s+"([0-9a-f]{64})"')
        if url:
            patches.append({"kind": "url", "url": url, "sha256": sha})
        elif file:
            patches.append({"kind": "file", "path": file, "sha256": sha})
    return patches


def patch_source_url(patch: dict, formula: str, formula_origin: str) -> str:
    """Download URL for a patch block; needs the .rb's origin for file patches."""
    if patch["kind"] == "url":
        return patch["url"]
    m = re.search(r'homebrew-core/([^/]+)/', formula_origin)
    if not m:
        die(f"{formula}: cannot locate the homebrew-core revision in "
            f"'{formula_origin}' to fetch patch {patch['path']}")
    return f"{CORE_RAW}/{m.group(1)}/{patch['path']}"


def verify_patch(path: Path, expected: str | None, formula: str) -> tuple[str, str]:
    """(sha256, status). A declared checksum that does not match fails assembly."""
    actual = sha256_file(path)
    if expected:
        if actual != expected:
            die(f"{formula}: patch sha256 mismatch for {path.name}\n"
                f"  formula: {expected}\n  actual:  {actual}")
        print(f"    patch sha256 OK ({expected[:16]}...)")
        return actual, "verified against homebrew-core formula"
    print(f"    patch sha256 recorded ({actual[:16]}...; none declared)")
    return actual, "recorded (no checksum declared in the formula)"


def source_download_target(url: str, tag: str | None, revision: str | None, formula: str) -> tuple[str, str]:
    """(download URL, filename). For git-URL specs, fetch the host's archive endpoint."""
    if url.endswith(".git"):
        # GitLab instances (gitlab.com, code.videolan.org, ...) expose
        # <repo>/-/archive/<ref>/<project>-<ref>.tar.gz; that covers every
        # git-URL formula homebrew-core currently ships.
        base = url[:-4]
        ref = tag or revision
        if not ref:
            die(f"{formula}: git source without tag/revision; cannot build an archive URL")
        return f"{base}/-/archive/{ref}/{base.rsplit('/', 1)[-1]}-{ref}.tar.gz", \
            f"{formula}-{ref}.tar.gz"
    return url, f"{formula}-{url.rsplit('/', 1)[-1]}"


def verify_download(path: Path, checksum: str | None, formula: str) -> str:
    actual = sha256_file(path)
    if checksum:
        if actual != checksum:
            die(f"{formula}: sha256 mismatch for {path.name}\n"
                f"  formula: {checksum}\n  actual:  {actual}")
        print(f"    sha256 OK ({checksum[:16]}...)")
    else:
        # git-archive sources carry no formula checksum; at least prove the
        # tarball parses. bsdtar/GNU tar both list this way.
        r = run(["tar", "-tf", str(path)])
        if r.returncode != 0 or not r.stdout.strip():
            die(f"{formula}: downloaded archive is not a readable tarball: {path.name}")
        print(f"    tar OK, sha256 recorded ({actual[:16]}...)")
    return actual


def amiberry_version(source_root: Path) -> str:
    text = source_root / "CMakeLists.txt"
    if text.is_file():
        m = re.search(r"project\s*\(\s*amiberry\s+VERSION\s+(\S+)", text.read_text())
        if m:
            return m.group(1).strip('"')
    return ""


def git_revision(source_root: Path) -> dict:
    rev = {"git": "", "dirty": False}
    r = run(["git", "-C", str(source_root), "rev-parse", "HEAD"])
    if r.returncode == 0:
        rev["git"] = r.stdout.strip()
        s = run(["git", "-C", str(source_root), "status", "--porcelain"])
        rev["dirty"] = bool(s.stdout.strip())
    return rev


def cmd_assemble(args) -> None:
    scans = []
    for path in args.scan:
        p = Path(path)
        if not p.is_file():
            die(f"scan file not found: {p}")
        scans.append(json.loads(p.read_text()))
    if not scans:
        die("no scan files given")
    variants = sorted({s["variant"] for s in scans})
    token = github_token()
    tag = args.tag

    # Union components across scans: same formula at the same keg version
    # merges; different versions of the same formula stay separate entries.
    components: dict[tuple[str, str], dict] = {}
    permissive: dict[tuple[str, str], dict] = {}
    for scan in scans:
        for comp in scan.get("gpl_components", []):
            key = (comp["formula"], comp["keg_version"])
            entry = components.setdefault(key, {**comp, "dylibs": [], "variants": [], "archs": []})
            entry["dylibs"] = sorted(set(entry["dylibs"]) | set(comp["dylibs"]))
            entry["variants"] = sorted(set(entry["variants"]) | {scan["variant"]})
            entry["archs"] = sorted(set(entry["archs"]) | {scan.get("arch", "")})
        for comp in scan.get("permissive_components", []):
            key = (comp["formula"], comp["keg_version"])
            entry = permissive.setdefault(key, {**comp, "variants": [], "archs": []})
            entry["variants"] = sorted(set(entry["variants"]) | {scan["variant"]})
            entry["archs"] = sorted(set(entry["archs"]) | {scan.get("arch", "")})
    # Libraries compiled from source and linked statically: same id at the
    # same version merges across scans.
    built: dict[tuple[str, str], dict] = {}
    for scan in scans:
        for comp in scan.get("source_built_components", []):
            key = (comp["id"], comp["version"])
            entry = built.setdefault(key, {**comp, "variants": [], "archs": []})
            entry["variants"] = sorted(set(entry["variants"]) | {scan["variant"]})
            entry["archs"] = sorted(set(entry["archs"]) | {scan.get("arch", "")})

    # GPL/LGPL components whose source ships inside the Amiberry repository
    # (src/, external/): the tagged source tree is their corresponding source,
    # so they are listed but not duplicated into this archive. Components the
    # bundles get as Homebrew dylibs (gpl_components above) are not in-tree
    # and must not be listed here.
    FORMULA_TO_CATALOGUE_ID = {
        "libmpeg2": "libmpeg2", "mpg123": "mpg123", "ffmpeg": "ffmpeg",
        "x264": "x264", "x265": "x265", "lame": "lame",
        "libserialport": "libserialport",
    }
    formula_backed = {FORMULA_TO_CATALOGUE_ID.get(f) for (f, _v) in components}
    formula_backed |= {cid for (cid, _v) in built}
    vendored = {"mt32emu", "floppybridge", "capsimage"}
    in_tree = []
    own_ids = set()
    for c in catalogue_gpl_components(Path(args.catalogue), variants):
        if c["id"] in formula_backed:
            continue  # covered by gpl_components with its exact source
        if c["id"] in OWN_PROJECT_BINARIES:
            own_ids.add(c["id"])  # archived below from its own repository
            continue
        in_tree.append({
            **c,
            "source": (f"https://github.com/BlitterStudio/amiberry/tree/"
                       f"{tag or 'master'}/external/{c['id']}") if c["id"] in vendored
            else "Amiberry source tree (src/); see the tagged Amiberry source",
        })
    external = sorted(
        {c["component"]: c for s in scans for c in s.get("external_plugins", [])}.values(),
        key=lambda c: c["component"],
    )
    unresolved = sorted({u for s in scans for u in s.get("unresolved_dylibs", [])})

    out = Path(args.out or f"amiberry-{tag or 'local'}-third-party-sources.tar.xz")
    workdir = Path(args.work_dir) if args.work_dir else Path(tempfile.mkdtemp(prefix="amiberry-3rdp-"))
    root = workdir / f"amiberry-{tag or 'local'}-third-party-sources"
    (root / "components").mkdir(parents=True, exist_ok=True)
    try:
        manifest_components = []
        for (formula, keg_version) in sorted(components):
            comp = components[(formula, keg_version)]
            info(f"{formula} {keg_version} [{comp['licence']}] "
                 f"({', '.join(comp['variants'])}/{','.join(comp['archs'])})")
            # Everything this keg version contributes lives under its own
            # directory so two builds with different versions of the same
            # formula (Intel + ARM legs) never overwrite each other.
            ver_dir = f"{formula}/{keg_version}"
            rb = fetch_formula_rb(formula, keg_version,
                                  root / "homebrew-formulae", workdir / "origins",
                                  token, args.brew)
            spec = parse_formula(rb, args.brew)
            url, filename = source_download_target(
                spec["url"], spec.get("tag"), spec.get("revision"), formula)
            dest = root / "components" / ver_dir / filename
            dest.parent.mkdir(parents=True, exist_ok=True)
            curl(url, dest, max_bytes=800 * 1024 * 1024, verified_later=bool(spec.get("checksum")))
            actual = verify_download(dest, spec.get("checksum"), formula)
            origin = (workdir / "origins" / f"{formula}-{keg_version}.origin").read_text().strip()

            patches = []
            for p in external_patches(rb.read_text()):
                purl = patch_source_url(p, formula, origin)
                pname = purl.rsplit("/", 1)[-1].split("?")[0] or "patch"
                pdest = root / "patches" / ver_dir / pname
                pdest.parent.mkdir(parents=True, exist_ok=True)
                curl(purl, pdest, verified_later=bool(p["sha256"]))
                psha, pstatus = verify_patch(pdest, p["sha256"], formula)
                patches.append({
                    "source": purl,
                    "kind": p["kind"],
                    "file": f"patches/{ver_dir}/{pname}",
                    "sha256": psha,
                    "sha256_status": pstatus,
                })

            manifest_components.append({
                "formula": formula,
                "version": split_keg(keg_version)[0],
                "keg_version": keg_version,
                "licence": spec.get("license") or comp["licence"],
                "homepage": comp["homepage"],
                "source_url": url,
                "source_sha256": actual,
                "source_sha256_status": "verified against homebrew-core formula"
                if spec.get("checksum") else "recorded (git archive; formula carries no checksum)",
                "file": f"components/{ver_dir}/{filename}",
                "formula_file": f"homebrew-formulae/{ver_dir}/{formula}.rb",
                "formula_file_origin": origin,
                "formula_parser": spec.get("parser", "brew-ruby"),
                "patches": patches,
                "dylibs": comp["dylibs"],
                "variants": comp["variants"],
                "archs": comp["archs"],
            })
        built_components = []
        for (cid, version) in sorted(built):
            comp = built[(cid, version)]
            info(f"{cid} {version} [{comp['licence']}] built from source "
                 f"({', '.join(comp['variants'])}/{','.join(comp['archs'])})")
            if comp.get("url"):
                url = comp["url"]
                filename = url.rsplit("/", 1)[-1]
                expected = comp["sha256"].lower()
            else:
                m = re.match(r"https://github\.com/([^/]+)/([^/]+?)(?:\.git)?/?$", comp["git_repository"])
                if not m:
                    die(f"{cid}: only GitHub repositories can be archived: {comp['git_repository']}")
                owner, repo = m.groups()
                url = f"https://github.com/{owner}/{repo}/archive/{comp['git_ref']}.tar.gz"
                filename = f"{repo}-{comp['git_ref']}.tar.gz"
                expected = None
            rel = f"components/{cid}/{version}/{filename}"
            dest = root / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            curl(url, dest, max_bytes=800 * 1024 * 1024, verified_later=bool(expected))
            actual = verify_download(dest, expected, cid)
            built_components.append({
                "component": cid,
                "version": version,
                "licence": comp["licence"],
                "source_url": url,
                "source_sha256": actual,
                "source_sha256_status": "verified against the checksum the build pinned"
                if expected else f"recorded (GitHub archive of {comp['git_ref']}, the ref the build pinned)",
                "file": rel,
                "variants": comp["variants"],
                "archs": comp["archs"],
            })

        source_root = Path(args.source_root)
        own_components = []
        for cid in sorted(own_ids):
            meta = OWN_PROJECT_BINARIES[cid]
            binary = source_root / meta["binary"]
            m = re.search(meta["version_re"], binary.read_bytes()) if binary.is_file() else None
            if not m:
                die(f"{cid}: no version string in {binary}")
            version = m.group(1).decode()
            repo_name = meta["repo"].split("/")[1]
            url = f"https://github.com/{meta['repo']}/archive/refs/tags/v{version}.tar.gz"
            rel = f"components/{repo_name}/{version}/{repo_name}-{version}.tar.gz"
            dest = root / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            info(f"{cid} {version} from {meta['repo']} v{version}")
            curl(url, dest)
            own_components.append({
                "component": cid,
                "binary": meta["binary"],
                "version": version,
                "source_url": url,
                "source_sha256": sha256_file(dest),
                "file": rel,
            })

        manifest = {
            "schema": 1,
            "generated_by": "packaging/sources/collect-third-party-sources.py",
            "purpose": ("Corresponding source (GPLv2 S3 / GPLv3 S6 / LGPL S4) for the "
                        "third-party GPL/LGPL components in the Amiberry Apple binaries "
                        "of this release."),
            "amiberry_version": amiberry_version(source_root),
            "amiberry_revision": git_revision(source_root),
            "tag": tag or "",
            "created_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
            "variants": variants,
            "gpl_components": manifest_components,
            "source_built_components": built_components,
            "permissive_components": [
                {k: c[k] for k in ("formula", "keg_version", "licence", "variants", "archs")}
                for c in sorted(permissive.values(), key=lambda c: c["formula"])
            ],
            "in_tree_components": in_tree,
            "own_project_components": own_components,
            "external_plugins": external,
            "unresolved_dylibs": unresolved,
        }
        (root / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")

        lines = [
            "Amiberry third-party sources",
            "============================",
            "",
            f"Release tag : {tag or '(none; local build)'}",
            f"Amiberry   : {manifest['amiberry_version']} rev {manifest['amiberry_revision']['git'][:12]}",
            f"Variants   : {', '.join(variants)}",
            "",
            "This archive offers the exact corresponding source of every third-party",
            "GPL/LGPL library that the Apple binaries of this release were built",
            "against (GPLv2 S3 / GPLv3 S6 / LGPL S4). Each components/<formula>/",
            "entry is the upstream source tarball, checksum-verified against",
            "the exact homebrew-core formula file under homebrew-formulae/,",
            "with the patches Homebrew applied (external patch URLs and",
            "homebrew-core file patches, sha256-verified where the formula",
            "declares one) under patches/; inline DATA patches are in the .rb.",
            "",
            "Libraries that a build compiled from source and linked statically",
            "(no dylib, no Homebrew formula) are under components/<id>/ as the",
            "exact release tarball or GitHub archive of the tag or commit the",
            "build pinned; see source_built_components in manifest.json.",
            "",
            "Components whose source already ships in the Amiberry repository",
            "(external/) are covered by the tagged Amiberry source tree and are not",
            "duplicated here; see in_tree_components in manifest.json. Binaries",
            "built from other BlitterStudio repositories (host-quit, from",
            "host-tools) come with the source of the release they report.",
            "",
            "Contents:",
        ]
        for c in manifest_components:
            lines.append(f"  {c['file']:<52} {c['formula']} {c['version']} [{c['licence']}] "
                         f"-> {', '.join(c['variants'])}")
        for c in built_components:
            lines.append(f"  {c['file']:<52} {c['component']} {c['version']} [{c['licence']}] "
                         f"-> {', '.join(c['variants'])} ({','.join(c['archs'])}, static)")
        for c in own_components:
            lines.append(f"  {c['file']:<52} {c['component']} {c['version']} (BlitterStudio)")
        (root / "README.txt").write_text("\n".join(lines) + "\n")

        info(f"packing {out}")
        if out.exists():
            out.unlink()
        r = run(["tar", "-cJf", str(out.resolve()), "-C", str(workdir), root.name])
        if r.returncode != 0:
            die(f"tar failed: {r.stderr.strip()}")
        print(f"{out} ({out.stat().st_size} bytes)")
        info("manifest summary:")
        print(json.dumps({k: manifest[k] for k in
                          ("tag", "variants", "gpl_components", "source_built_components", "in_tree_components",
                           "external_plugins", "unresolved_dylibs")}, indent=2))
    finally:
        if args.work_dir:
            print(f"work dir kept: {workdir}")
        else:
            shutil.rmtree(workdir, ignore_errors=True)


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = p.add_subparsers(dest="cmd", required=True)

    ps = sub.add_parser("scan", help="map a built .app bundle to Homebrew formula versions")
    ps.add_argument("--app", required=True, help="path to the built Amiberry.app")
    ps.add_argument("--variant", required=True, choices=("macos", "macos-store", "ios"))
    ps.add_argument("--arch", default="", help="x86_64 / arm64 (informational)")
    ps.add_argument("--out", required=True, help="output scan JSON")
    ps.add_argument("--brew", default="brew")
    ps.add_argument("--allow-unknown", action="store_true",
                    help="record unmapped dylibs instead of failing")
    ps.add_argument("--from-source", default="",
                    help="third-party-from-source.json from the build folder: GPL/LGPL "
                         "libraries linked statically, which leave no dylib to scan")
    ps.set_defaults(func=cmd_scan)

    pa = sub.add_parser("assemble", help="download verified sources and build the release archive")
    pa.add_argument("--scan", action="append", required=True, help="scan JSON (repeatable)")
    pa.add_argument("--tag", default="", help="release tag (archive name + manifest)")
    pa.add_argument("--out", default="", help="output .tar.xz (default from tag)")
    pa.add_argument("--brew", default="brew")
    pa.add_argument("--catalogue", default=str(SOURCE_ROOT_DEFAULT / "packaging/licences/catalogue.json"))
    pa.add_argument("--source-root", default=str(SOURCE_ROOT_DEFAULT),
                    help="Amiberry checkout (version/revision/catalogue)")
    pa.add_argument("--work-dir", default="", help="keep staging here instead of a temp dir")
    pa.set_defaults(func=cmd_assemble)

    args = p.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
