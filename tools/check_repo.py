#!/usr/bin/env python3

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

ALLOWED_ROOT_MD = {
    "AGENTS.md",
    "README.md",
    "ROADMAP.md",
    "CONTRIBUTING.md",
    "CHANGELOG.md",
}

ALLOWED_SPEC_FILES = {
    "01-containers.md",
    "02-tags.md",
    "03-bytecode-vm.md",
    "04-timeline.md",
    "05-rendering.md",
    "06-host-api.md",
    "07-references.md",
}

ALLOWED_DOCS_TOP_FILES = {
    "OPEN_QUESTIONS.md",
}

ALLOWED_DOCS_SUBDIRS = {
    "spec",
    "ADR",
}

ALLOWED_SPEC_DATA_FILES = {
    "sources.json",
    "tags.json",
    "opcodes.json",
    "filters_blends.json",
    "claims.json",
}

VALID_STATUSES = {"pub", "static", "runtime", "conflict", "unknown"}

FORBIDDEN_ASSET_EXTS = {
    ".dll",
    ".exe",
    ".so",
    ".dylib",
    ".pdb",
    ".ifs",
    ".afp",
    ".ap2",
    ".geo",
    ".bsi",
    ".txp2",
    ".gpr",
}

IGNORED_DIRS = {
    ".git",
    ".local",
    "build",
    "out",
    "tmp",
    "__pycache__",
    ".vs",
    ".vscode",
    ".idea",
}

MAX_TRACKED_FILE_BYTES = 2 * 1024 * 1024

MD_LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")
Q_HEADING_RE = re.compile(r"^###\s+(Q-\d+)\s*:", re.MULTILINE)
SRC_ID_RE = re.compile(r"^SRC-\d{3,}$")
Q_ID_RE = re.compile(r"^Q-\d{3,}$")
CLAIM_ID_RE = re.compile(r"^CLM-\d{3,}$")

CPP_OPCODE_ARRAY_RE = re.compile(r"kOpcodeTable\[\]\s*=\s*\{(.*?)\n\};", re.DOTALL)
CPP_OPCODE_ROW_RE = re.compile(
    r'\{\s*(0x[0-9A-Fa-f]+)\s*,\s*"([A-Za-z0-9_]+)"\s*,\s*(true|false)\s*,\s*(true|false)\s*\}'
)
CPP_TAG_FUNC_RE = re.compile(r"ap2_tag_name\([^)]*\)\s*noexcept\s*\{(.*?)\n\}", re.DOTALL)
CPP_TAG_CASE_RE = re.compile(r'case\s+(0x[0-9A-Fa-f]+)\s*:\s*return\s+"([A-Za-z0-9_]+)"\s*;')

def check_layout(errors: list[str]) -> None:

    for p in ROOT.iterdir():
        if p.is_file() and p.suffix.lower() == ".md":
            if p.name not in ALLOWED_ROOT_MD:
                errors.append(
                    f"[layout] Disallowed root markdown file: {p.name} "
                    f"(allowed: {sorted(ALLOWED_ROOT_MD)})"
                )
        if p.is_dir() and p.name.lower() in {"reports", "tasks", "handoff", "kb"}:
            errors.append(
                f"[layout] Disallowed legacy sprawl directory at root: {p.name}/"
            )

    docs_dir = ROOT / "docs"
    if docs_dir.is_dir():
        for p in docs_dir.iterdir():
            if p.is_file():
                if p.name not in ALLOWED_DOCS_TOP_FILES:
                    errors.append(
                        f"[layout] Disallowed file in docs/: {p.name} "
                        f"(allowed: {sorted(ALLOWED_DOCS_TOP_FILES)})"
                    )
            elif p.is_dir():
                if p.name not in ALLOWED_DOCS_SUBDIRS:
                    errors.append(
                        f"[layout] Disallowed subdirectory in docs/: {p.name}/ "
                        f"(allowed: {sorted(ALLOWED_DOCS_SUBDIRS)})"
                    )

        spec_dir = docs_dir / "spec"
        if not spec_dir.is_dir():
            errors.append("[layout] Missing docs/spec/ directory")
        else:
            found_specs = {p.name for p in spec_dir.iterdir() if p.is_file()}
            extra_specs = found_specs - ALLOWED_SPEC_FILES
            missing_specs = ALLOWED_SPEC_FILES - found_specs
            for name in sorted(extra_specs):
                errors.append(f"[layout] Disallowed extra spec file: docs/spec/{name}")
            for name in sorted(missing_specs):
                errors.append(f"[layout] Missing required spec slot: docs/spec/{name}")
            for sub in spec_dir.iterdir():
                if sub.is_dir():
                    errors.append(f"[layout] Disallowed subdirectory in docs/spec/: {sub.name}/")

        adr_dir = docs_dir / "ADR"
        if not adr_dir.is_dir():
            errors.append("[layout] Missing docs/ADR/ directory")
        else:
            for p in adr_dir.iterdir():
                if p.is_dir():
                    errors.append(f"[layout] Disallowed subdirectory in docs/ADR/: {p.name}/")
                elif p.name != "README.md" and not re.match(r"^ADR-\d{3,}-[a-z0-9-]+\.md$", p.name):
                    errors.append(
                        f"[layout] ADR filename must match ADR-NNN-kebab-case.md: docs/ADR/{p.name}"
                    )

    sd_dir = ROOT / "spec-data"
    if sd_dir.is_dir():
        found_sd = {p.name for p in sd_dir.iterdir() if p.is_file()}
        for name in sorted(found_sd - ALLOWED_SPEC_DATA_FILES):
            errors.append(
                f"[layout] Disallowed extra file in spec-data/: {name} "
                f"(no *_inbox.json or ad-hoc dumps allowed)"
            )
        for name in sorted(ALLOWED_SPEC_DATA_FILES - found_sd):
            errors.append(f"[layout] Missing required spec-data file: spec-data/{name}")

def load_json(path: Path, errors: list[str]) -> dict | None:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        errors.append(f"[json] Failed to parse {path.relative_to(ROOT)}: {exc}")
        return None
    if not isinstance(data, dict):
        errors.append(f"[json] Root must be an object in {path.relative_to(ROOT)}")
        return None
    return data

def collect_open_questions() -> set[str]:
    oq_path = ROOT / "docs" / "OPEN_QUESTIONS.md"
    if not oq_path.is_file():
        return set()
    text = oq_path.read_text(encoding="utf-8")

    text_no_comments = re.sub(r"<!--.*?-->", "", text, flags=re.DOTALL)
    return set(Q_HEADING_RE.findall(text_no_comments))

def validate_entry_refs(
    entry: dict,
    ctx: str,
    known_sources: set[str],
    known_questions: set[str],
    errors: list[str],
) -> None:
    status = entry.get("status")
    if status not in VALID_STATUSES:
        errors.append(f"[schema] {ctx}: invalid status {status!r} (allowed: {sorted(VALID_STATUSES)})")

    sources = entry.get("sources", [])
    if not isinstance(sources, list):
        errors.append(f"[schema] {ctx}: 'sources' must be a list")
    else:
        for sid in sources:
            if sid not in known_sources:
                errors.append(f"[ref] {ctx}: unknown source ID {sid!r}")

    questions = entry.get("open_questions", [])
    if not isinstance(questions, list):
        errors.append(f"[schema] {ctx}: 'open_questions' must be a list")
    else:
        for qid in questions:
            if not Q_ID_RE.match(str(qid)):
                errors.append(f"[schema] {ctx}: malformed question ID {qid!r}")
            elif qid not in known_questions:
                errors.append(f"[ref] {ctx}: unknown question ID {qid!r} (not in docs/OPEN_QUESTIONS.md)")
        if status == "conflict" and not questions:
            errors.append(f"[schema] {ctx}: status='conflict' requires at least one entry in 'open_questions'")

def check_spec_data(errors: list[str]) -> dict[str, int]:
    stats = {
        "sources": 0,
        "tags": 0,
        "opcodes": 0,
        "blends": 0,
        "filters": 0,
        "ge2d_flags": 0,
        "claims": 0,
        "open_questions": 0,
    }
    known_questions = collect_open_questions()
    stats["open_questions"] = len(known_questions)

    sd_dir = ROOT / "spec-data"
    if not sd_dir.is_dir():
        return stats
    sources_doc = load_json(sd_dir / "sources.json", errors)
    known_sources: set[str] = set()
    if sources_doc is not None:
        items = sources_doc.get("sources")
        if not isinstance(items, list):
            errors.append("[schema] spec-data/sources.json: 'sources' must be a list")
        else:
            for idx, item in enumerate(items):
                ctx = f"sources.json[{idx}]"
                if not isinstance(item, dict):
                    errors.append(f"[schema] {ctx}: must be an object")
                    continue
                sid = item.get("id")
                if not isinstance(sid, str) or not SRC_ID_RE.match(sid):
                    errors.append(f"[schema] {ctx}: invalid 'id' {sid!r} (expected SRC-NNN)")
                elif sid in known_sources:
                    errors.append(f"[schema] {ctx}: duplicate source ID {sid!r}")
                else:
                    known_sources.add(sid)
                for req in ("title", "kind", "locator"):
                    if not item.get(req):
                        errors.append(f"[schema] {ctx}: missing required field {req!r}")
            stats["sources"] = len(known_sources)

    tags_doc = load_json(sd_dir / "tags.json", errors)
    if tags_doc is not None:
        items = tags_doc.get("tags")
        if not isinstance(items, list):
            errors.append("[schema] spec-data/tags.json: 'tags' must be a list")
        else:
            seen_tags: set[tuple[str, str]] = set()
            for idx, item in enumerate(items):
                ctx = f"tags.json[{idx}]"
                if not isinstance(item, dict):
                    errors.append(f"[schema] {ctx}: must be an object")
                    continue
                tid = item.get("id")
                dialect = str(item.get("dialect", "common"))
                if tid is None or not item.get("name"):
                    errors.append(f"[schema] {ctx}: missing 'id' or 'name'")
                else:
                    key = (str(tid), dialect)
                    if key in seen_tags:
                        errors.append(f"[schema] {ctx}: duplicate (id, dialect) {key}")
                    seen_tags.add(key)
                validate_entry_refs(item, ctx, known_sources, known_questions, errors)
            stats["tags"] = len(items)

    op_doc = load_json(sd_dir / "opcodes.json", errors)
    if op_doc is not None:
        items = op_doc.get("opcodes")
        if not isinstance(items, list):
            errors.append("[schema] spec-data/opcodes.json: 'opcodes' must be a list")
        else:
            seen_ops: set[tuple[str, str]] = set()
            for idx, item in enumerate(items):
                ctx = f"opcodes.json[{idx}]"
                if not isinstance(item, dict):
                    errors.append(f"[schema] {ctx}: must be an object")
                    continue
                code = item.get("opcode")
                dialect = str(item.get("dialect", "common"))
                if code is None or not item.get("mnemonic"):
                    errors.append(f"[schema] {ctx}: missing 'opcode' or 'mnemonic'")
                else:
                    key = (str(code), dialect)
                    if key in seen_ops:
                        errors.append(f"[schema] {ctx}: duplicate (opcode, dialect) {key}")
                    seen_ops.add(key)
                validate_entry_refs(item, ctx, known_sources, known_questions, errors)
            stats["opcodes"] = len(items)

    fb_doc = load_json(sd_dir / "filters_blends.json", errors)
    if fb_doc is not None:
        for bucket in ("blends", "filters", "ge2d_flags"):
            items = fb_doc.get(bucket)
            if not isinstance(items, list):
                errors.append(f"[schema] spec-data/filters_blends.json: {bucket!r} must be a list")
                continue
            seen_keys: set[tuple[str, str]] = set()
            for idx, item in enumerate(items):
                ctx = f"filters_blends.json:{bucket}[{idx}]"
                if not isinstance(item, dict):
                    errors.append(f"[schema] {ctx}: must be an object")
                    continue
                bid = item.get("id")
                dialect = str(item.get("dialect", "common"))
                if bid is None or not item.get("name"):
                    errors.append(f"[schema] {ctx}: missing 'id' or 'name'")
                else:
                    key = (str(bid), dialect)
                    if key in seen_keys:
                        errors.append(f"[schema] {ctx}: duplicate (id, dialect) {key}")
                    seen_keys.add(key)
                validate_entry_refs(item, ctx, known_sources, known_questions, errors)
            stats[bucket] = len(items)

    cl_doc = load_json(sd_dir / "claims.json", errors)
    if cl_doc is not None:
        items = cl_doc.get("claims")
        if not isinstance(items, list):
            errors.append("[schema] spec-data/claims.json: 'claims' must be a list")
        else:
            seen_claims: set[str] = set()
            for idx, item in enumerate(items):
                ctx = f"claims.json[{idx}]"
                if not isinstance(item, dict):
                    errors.append(f"[schema] {ctx}: must be an object")
                    continue
                cid = item.get("id")
                if not isinstance(cid, str) or not CLAIM_ID_RE.match(cid):
                    errors.append(f"[schema] {ctx}: invalid 'id' {cid!r} (expected CLM-NNN)")
                elif cid in seen_claims:
                    errors.append(f"[schema] {ctx}: duplicate claim ID {cid!r}")
                else:
                    seen_claims.add(cid)
                if not item.get("summary"):
                    errors.append(f"[schema] {ctx}: missing 'summary'")
                validate_entry_refs(item, ctx, known_sources, known_questions, errors)
            stats["claims"] = len(items)

    return stats

def check_table_code_alignment(errors: list[str]) -> dict[str, int] | None:

    sd_dir = ROOT / "spec-data"
    if not sd_dir.is_dir():
        return None

    cpp_opcodes: dict[int, tuple[str, bool]] = {}
    bc_path = ROOT / "src" / "format" / "bytecode.cpp"
    if not bc_path.is_file():
        errors.append("[align] Missing C++ opcode table source: src/format/bytecode.cpp")
    else:
        bc_text = bc_path.read_text(encoding="utf-8")
        array_match = CPP_OPCODE_ARRAY_RE.search(bc_text)
        if array_match is None:
            errors.append("[align] Could not locate kOpcodeTable[] in src/format/bytecode.cpp")
        else:
            for row in CPP_OPCODE_ROW_RE.finditer(array_match.group(1)):
                code = int(row.group(1), 16)
                if code in cpp_opcodes:
                    errors.append(f"[align] C++ kOpcodeTable: duplicate opcode {row.group(1)}")
                cpp_opcodes[code] = (row.group(2), row.group(3) == "true")

    cpp_tags: dict[int, str] = {}
    ap2_path = ROOT / "src" / "format" / "ap2.cpp"
    if not ap2_path.is_file():
        errors.append("[align] Missing C++ tag table source: src/format/ap2.cpp")
    else:
        ap2_text = ap2_path.read_text(encoding="utf-8")
        func_match = CPP_TAG_FUNC_RE.search(ap2_text)
        if func_match is None:
            errors.append("[align] Could not locate ap2_tag_name() in src/format/ap2.cpp")
        else:
            for arm in CPP_TAG_CASE_RE.finditer(func_match.group(1)):
                tag_id = int(arm.group(1), 16)
                if tag_id in cpp_tags:
                    errors.append(f"[align] C++ ap2_tag_name: duplicate tag {arm.group(1)}")
                cpp_tags[tag_id] = arm.group(2)

    stats = {"opcodes_aligned": 0, "tags_aligned": 0}

    op_doc = load_json(sd_dir / "opcodes.json", errors)
    if op_doc is not None:
        if not op_doc.get("stack_notation"):
            errors.append(
                "[align] opcodes.json: missing 'stack_notation' convention declaration "
                "(TOS-right stack_effect notation is mandatory)"
            )
        items = op_doc.get("opcodes")
        if isinstance(items, list):
            spec_opcodes: dict[int, dict] = {}
            for item in items:
                if not isinstance(item, dict):
                    continue
                raw = item.get("opcode")
                try:
                    code = int(str(raw), 16)
                except (TypeError, ValueError):
                    continue
                spec_opcodes[code] = item
                effect = item.get("stack_effect")
                if not isinstance(effect, str) or not effect.strip():
                    errors.append(
                        f"[align] opcodes.json[{raw}]: missing non-empty 'stack_effect' "
                        f"(TOS-right notation required)"
                    )
            for code in sorted(spec_opcodes.keys() - cpp_opcodes.keys()):
                errors.append(
                    f"[align] opcodes.json: opcode 0x{code:02X} "
                    f"({spec_opcodes[code].get('mnemonic')}) absent from C++ kOpcodeTable"
                )
            for code in sorted(cpp_opcodes.keys() - spec_opcodes.keys()):
                errors.append(
                    f"[align] C++ kOpcodeTable: opcode 0x{code:02X} "
                    f"({cpp_opcodes[code][0]}) absent from opcodes.json"
                )
            for code in sorted(spec_opcodes.keys() & cpp_opcodes.keys()):
                item = spec_opcodes[code]
                cpp_name, cpp_modern = cpp_opcodes[code]
                if item.get("mnemonic") != cpp_name:
                    errors.append(
                        f"[align] opcode 0x{code:02X}: mnemonic mismatch "
                        f"(spec={item.get('mnemonic')!r}, cpp={cpp_name!r})"
                    )
                if bool(item.get("modern_core")) != cpp_modern:
                    errors.append(
                        f"[align] opcode 0x{code:02X} ({cpp_name}): modern_core mismatch "
                        f"(spec={item.get('modern_core')!r}, cpp={cpp_modern})"
                    )
            stats["opcodes_aligned"] = len(spec_opcodes.keys() & cpp_opcodes.keys())

    tags_doc = load_json(sd_dir / "tags.json", errors)
    if tags_doc is not None:
        items = tags_doc.get("tags")
        if isinstance(items, list):
            spec_tags: dict[int, dict] = {}
            for item in items:
                if not isinstance(item, dict):
                    continue
                raw = item.get("id")
                try:
                    tag_id = int(str(raw), 16)
                except (TypeError, ValueError):
                    continue
                spec_tags[tag_id] = item
            for tag_id in sorted(spec_tags.keys() - cpp_tags.keys()):
                errors.append(
                    f"[align] tags.json: tag 0x{tag_id:02X} "
                    f"({spec_tags[tag_id].get('name')}) absent from C++ ap2_tag_name"
                )
            for tag_id in sorted(cpp_tags.keys() - spec_tags.keys()):
                errors.append(
                    f"[align] C++ ap2_tag_name: tag 0x{tag_id:02X} "
                    f"({cpp_tags[tag_id]}) absent from tags.json"
                )
            for tag_id in sorted(spec_tags.keys() & cpp_tags.keys()):
                if spec_tags[tag_id].get("name") != cpp_tags[tag_id]:
                    errors.append(
                        f"[align] tag 0x{tag_id:02X}: name mismatch "
                        f"(spec={spec_tags[tag_id].get('name')!r}, cpp={cpp_tags[tag_id]!r})"
                    )
            stats["tags_aligned"] = len(spec_tags.keys() & cpp_tags.keys())

    return stats

def check_markdown_links(errors: list[str]) -> None:
    md_files: list[Path] = []
    for p in ROOT.iterdir():
        if p.is_file() and p.suffix.lower() == ".md":
            md_files.append(p)
    docs_dir = ROOT / "docs"
    if docs_dir.is_dir():
        md_files.extend(docs_dir.rglob("*.md"))

    for md in md_files:
        text = md.read_text(encoding="utf-8")
        text_no_comments = re.sub(r"<!--.*?-->", "", text, flags=re.DOTALL)
        for match in MD_LINK_RE.finditer(text_no_comments):
            target = match.group(1).strip()
            if not target or target.startswith(("#", "http://", "https://", "mailto:")):
                continue
            target_path = target.split("#", 1)[0]
            if not target_path:
                continue
            resolved = (md.parent / target_path).resolve()
            if not resolved.exists():
                errors.append(
                    f"[link] Broken link in {md.relative_to(ROOT)}: ({target})"
                )

def check_clean_room_hygiene(errors: list[str]) -> None:
    for path in ROOT.rglob("*"):
        rel_parts = path.relative_to(ROOT).parts
        if any(part in IGNORED_DIRS or part.startswith("cmake-build-") for part in rel_parts):
            continue
        if not path.is_file():
            continue
        if path.suffix.lower() in FORBIDDEN_ASSET_EXTS:
            errors.append(
                f"[hygiene] Forbidden binary/proprietary asset in repository: {path.relative_to(ROOT)}"
            )
        size = path.stat().st_size
        if size > MAX_TRACKED_FILE_BYTES:
            errors.append(
                f"[hygiene] File exceeds 2 MiB limit ({size} bytes): {path.relative_to(ROOT)}"
            )

def main() -> int:
    errors: list[str] = []
    check_layout(errors)
    stats = check_spec_data(errors)
    alignment = check_table_code_alignment(errors)
    check_markdown_links(errors)
    check_clean_room_hygiene(errors)

    print(
        "libafp repo stats: "
        f"sources={stats['sources']}, "
        f"tags={stats['tags']}, "
        f"opcodes={stats['opcodes']}, "
        f"blends={stats['blends']}, "
        f"filters={stats['filters']}, "
        f"ge2d_flags={stats['ge2d_flags']}, "
        f"claims={stats['claims']}, "
        f"open_questions={stats['open_questions']}"
    )
    if alignment is None:
        print("table-code alignment: skipped (spec-data/ not present)")
    else:
        print(
            "table-code alignment: "
            f"opcodes={alignment['opcodes_aligned']}, "
            f"tags={alignment['tags_aligned']} "
            "(spec-data vs C++ kOpcodeTable / ap2_tag_name)"
        )

    if errors:
        print(f"FAILED ({len(errors)} issue(s)):", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        return 1

    print("OK: all anti-rot, schema, reference, table-code alignment, and clean-room checks passed.")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
