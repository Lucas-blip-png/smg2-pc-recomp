"""Validated Super Mario Galaxy 2 1.3.1 installs from ExeFS and RomFS folders. No NCA extraction or keys.

The existing runner owns step events and atomic checkpoints. Game-derived temporary files stay in a separately
marked task directory; only verified files enter the portable destination. No prebuilt TotK runtime is reused.
"""
import hashlib
import copy
import json
import os
import sys
import shutil
import signal
import stat
import subprocess
import tempfile
import time
from dataclasses import replace
from pathlib import Path

from . import layout as layouts
from . import state as statefile
from . import exefs_patch
from . import ini
from . import renhdrum
from .events import LauncherReporter, Reporter, render
from .runner import Context, InstallError, Step, run_steps

STATE = 'galaxy-install.json'
OWNER = '.dkb-setup-owner.json'
DEST_OWNER = '.dkb-install-owner.json'
SAVES_OWNER = '.dkb-saves-owner.json'
KEPT_SAVES = ('profile', 'galaxy.ini', 'mods')
NESTED = '.dkb-setup'   # the work folder's parent: beside the install folder, or inside it for the AppImage
# Written last by a --prepare run that finished, and removed when the next one starts: RecompLauncher's prepare.done
# (recomplauncher.json), so a run that stopped, or a game built before this file existed, counts as not set up
PREPARE_DONE = '.galaxy-setup-done'
GAME = 'smg2v131'
MODULES = ('main', 'subsdk2', 'sdk')   # the modules lifted and linked (docs/galaxy-plan.md F0)
TARGETS = (GAME,)   # the one supported version, 1.3.1; tools/data/expected-<target>.json
POSIX = os.name != 'nt'
EXE = '.exe' if os.name == 'nt' else ''
CHUNK = 8 << 20
COMMIT_WARN_GIB = 24   # the game commits about 14 GB; README asks for 16 GB of RAM plus a large page file


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        while block := f.read(CHUNK):
            h.update(block)
    return h.hexdigest()


def digest(*parts):
    h = hashlib.sha256()
    for part in parts:
        h.update(json.dumps(part, sort_keys=True, ensure_ascii=False).encode() + b'\0')
    return h.hexdigest()


def linked(path):
    return path.is_symlink() or (hasattr(path, 'is_junction') and path.is_junction())


def contains(parent, child):
    return child == parent or parent in child.parents


# macOS keeps /var, /tmp and /etc as fixed links into /private, so every temporary folder ($TMPDIR is under /var)
# has one above it. They are part of the system, not a redirect someone placed, and do not count as links here.
SYSTEM_LINKS = {Path('/var'), Path('/tmp'), Path('/etc')} if sys.platform == 'darwin' else set()


def ensure_plain(path):
    if any(linked(p) and p not in SYSTEM_LINKS for p in (path, *path.parents)):
        raise InstallError('dkb.path_link', path=str(path))


def plain_tree(root):
    """Reject existing redirects without descending through them, before a tool can reuse the workspace."""
    ensure_plain(root)
    if not root.is_dir():
        return
    def failed(error):
        raise error
    for directory, dirs, files in os.walk(root, followlinks=False, onerror=failed):
        for name in dirs + files:
            p = Path(directory) / name
            if linked(p):
                raise InstallError('dkb.path_link', path=str(p))


def plain_destination(dest, dlls=()):
    # profile/ and caches belong to the player and are never traversed or written by setup.
    files = (STATE, STATE + '.tmp', DEST_OWNER, DEST_OWNER + '.tmp', SAVES_OWNER, '.dkb-setup.lock', PREPARE_DONE, PREPARE_DONE + '.tmp',
             'galaxy.ini', 'galaxy.ini.tmp', 'totk.ini',
             'totk.ini.tmp', 'romfs-index.bin', 'seed-nvn2.bin', 'galaxy' + EXE, *(p.name for p in dlls))
    for name in ('exefs', 'romfs', *files, *(name + '.setup-part' for name in files)):
        plain_tree(dest / name)


def plain_outputs(ctx):
    plain_tree(ctx.temp)
    plain_destination(ctx.dest, ctx.layout.dlls)


def tree_files(root):
    """Same file selection as dkb_pack_romfs; refuse links instead of following data outside the selected folder."""
    result = []
    for directory, dirs, files in os.walk(root):
        for name in dirs + files:
            p = Path(directory) / name
            if linked(p):
                raise InstallError('dkb.path_link', path=str(p))
        result += [Path(directory) / n for n in files if not n.startswith('.')]
    return sorted(result, key=lambda p: p.relative_to(root).as_posix().encode())


def inventory(root, reporter):
    files = tree_files(root)
    if not files:
        raise InstallError('dkb.romfs_empty', path=str(root))
    # The largest real RomFS file is about 55 MB; a file past 1 GiB is a RomFS image from a dumping tool.
    if any(p.stat().st_size > 1 << 30 for p in files):
        raise InstallError('dkb.romfs_image', path=str(root))
    result = []
    for i, p in enumerate(files):
        before = p.stat()
        value = sha256(p)
        after = p.stat()
        if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
            raise InstallError('dkb.input_changed', path=str(p))
        result.append({'path': p.relative_to(root).as_posix(), 'size': before.st_size, 'sha256': value})
        reporter.progress('check', 'dkb_hash', i + 1, len(files), 'files')
    return result


ROMFS_SHORT_OK = 0.01   # check_romfs_count: the share of a version's RomFS files a dump may lack and still install
ROMFS_INDEX_SCHEMA = 1  # bump when pack_manifest/load_loose_manifest's accepted index format or rules change
# This fingerprint describes Data's persisted output, not the installer implementation: ordinary releases can
# change installer files without changing the saved RomFS output. Bump the version manually whenever Data's
# output/checkpoint format or its interpretation changes.
ROMFS_DATA_FORMAT_VERSION = 1


def romfs_count_limits(layout, game):
    data = json.loads((layout.tools / 'data' / f'expected-{game}.json').read_text(encoding='utf-8'))
    most = data.get('romfs_file_count')
    return data, most, most


def romfs_count_too_short(count, least):
    """The single hard-incomplete threshold shared by fresh and cached RomFS checks."""
    return least is not None and count < least * (1 - ROMFS_SHORT_OK)


def check_romfs_count(layout, game, count, path, reporter):
    """A RomFS with fewer files than the version has is an incomplete extraction (the game then fails to load a
    resource and crashes); more files are mods or leftovers and only warn. Up to ROMFS_SHORT_OK of the files missing
    only warns. A version file without the count skips the check."""
    data, most, least = romfs_count_limits(layout, game)
    if most is None or least is None or least <= count <= most:
        return
    params = dict(path=str(path), count=count, expected=least if count < least else most,
                  version=data.get('display_version', game))
    if romfs_count_too_short(count, least):
        raise InstallError('dkb.romfs_incomplete', **params)
    reporter.warning('warn.dkb_romfs_short' if count < least else 'warn.dkb_romfs_extra', **params)


def romfs_count_incomplete(layout, game, count):
    """Whether a cached count would fail the version's hard incomplete-extraction threshold."""
    _, most, least = romfs_count_limits(layout, game)
    return most is not None and romfs_count_too_short(count, least)


def pack_manifest(folder, verify_image=True):
    """Validate the packed index; optionally hash the whole image.

    Skipping the image hash is safe only after the caller matched the recorded image size/mtime and index SHA-256.
    Bump ROMFS_INDEX_SCHEMA when the accepted index format or its validation rules change.
    """
    try:
        m = json.loads((folder / 'index.json').read_text(encoding='utf-8'))
        if m.get('status') != 'pass' or not isinstance(m['files'], list) or not m['files']:
            raise ValueError('missing verified file index')
        size, previous = m['romfs_size'], -1
        paths = set()
        for e in m['files']:
            p = Path(e['path'])
            if (not e['path'] or p.is_absolute() or p.drive or '..' in p.parts or '\\' in e['path'] or '\0' in e['path'] or
                    e['path'] in paths or e['offset'] < 0 or e['offset'] < previous or e['size'] < 0 or
                    e['offset'] + e['size'] > size):
                raise ValueError('invalid file range or path')
            paths.add(e['path'])
            previous = e['offset'] + e['size']
        image = folder / 'romfs.bin'
        if image.stat().st_size != size or (verify_image and sha256(image) != m['romfs_sha256']):
            raise ValueError('packed image checksum mismatch')
        return m
    except (OSError, KeyError, TypeError, ValueError) as e:
        raise InstallError('dkb.pack_invalid', path=str(folder), detail=str(e)) from None


def packed_checkpoint_current(folder, record):
    """Cheaply check the installed packed RomFS against its checkpoint without reading the image contents."""
    try:
        image = folder / 'romfs.bin'
        return (image.stat().st_size == record['size'] and image.stat().st_mtime_ns == record['mtime_ns'] and
                sha256(folder / 'index.json') == record['index_sha256'])
    except (OSError, KeyError, TypeError):
        return False


def load_loose_manifest(index, source):
    """Read and validate the saved index for an in-place RomFS; no source files are opened."""
    manifest = json.loads(index.read_text(encoding='utf-8'))
    files = manifest.get('files')
    size = manifest.get('romfs_size')
    source_hash = manifest.get('romfs_sha256')
    if (manifest.get('status') != 'pass' or
            manifest.get('source') != 'loose RomFS folder read in place; each file hashed by the setup' or
            manifest.get('loose') != str(source) or
            not isinstance(files, list) or not files or
            not isinstance(size, int) or isinstance(size, bool) or size < 0 or
            not isinstance(source_hash, str) or len(source_hash) != 64 or
            any(ch not in '0123456789abcdef' for ch in source_hash)):
        raise ValueError('missing or invalid loose RomFS index')
    previous, paths = -1, set()
    for entry in files:
        if not isinstance(entry, dict):
            raise ValueError('invalid loose RomFS entry')
        name, offset, length, file_hash = (entry.get('path'), entry.get('offset'),
                                            entry.get('size'), entry.get('sha256'))
        path = Path(name) if isinstance(name, str) else Path()
        if (not isinstance(name, str) or not name or path.is_absolute() or path.drive or '..' in path.parts or
                chr(92) in name or chr(0) in name or name in paths or
                not isinstance(offset, int) or isinstance(offset, bool) or offset < 0 or offset < previous or
                not isinstance(length, int) or isinstance(length, bool) or length < 0 or offset + length > size or
                not isinstance(file_hash, str) or len(file_hash) != 64 or
                any(ch not in '0123456789abcdef' for ch in file_hash)):
            raise ValueError('invalid loose RomFS file range or path')
        paths.add(name)
        previous = offset + length
    return manifest


def loose_checkpoint_current(folder, source, record):
    """Validate the saved loose index and stat each indexed file without opening or hashing file contents."""
    try:
        source = Path(source)
        ensure_plain(source)
        source = source.resolve()
        loose = Path(record['loose'])
        ensure_plain(loose)
        loose = loose.resolve()
        if loose != source or not loose.is_dir():
            return None
        index = folder / 'index.json'
        ensure_plain(index)
        if not index.is_file() or sha256(index) != record['index_sha256']:
            return None

        # The runtime uses the saved index to open loose files. Check every indexed path exactly as it will be
        # consumed: it must still be a regular file of the recorded size. Do not hash the file contents here.
        # ensure_plain(source) already checked the source root and its ancestors. Check each nested directory once,
        # then each file itself; ensure_plain(path) for every file would repeatedly walk the same parent directories.
        manifest = load_loose_manifest(index, source)
        checked_dirs = set()
        for entry in manifest['files']:
            relative = Path(entry['path'])
            parent_parts = relative.parts[:-1]
            for depth in range(1, len(parent_parts) + 1):
                key = parent_parts[:depth]
                if key not in checked_dirs:
                    directory = source.joinpath(*key)
                    if linked(directory):
                        raise InstallError('dkb.path_link', path=str(directory))
                    checked_dirs.add(key)

            path = source / relative
            if linked(path):
                raise InstallError('dkb.path_link', path=str(path))
            info = path.stat()
            if not stat.S_ISREG(info.st_mode) or info.st_size != entry['size']:
                return None

        count, source_hash = len(manifest['files']), manifest['romfs_sha256']
        if (record.get('romfs_index_schema') != ROMFS_INDEX_SCHEMA or
                record.get('romfs_file_count') != count or record.get('sha256') != source_hash):
            record.update(sha256=source_hash, romfs_file_count=count, romfs_index_schema=ROMFS_INDEX_SCHEMA)
        return count, source_hash
    except (InstallError, OSError, KeyError, TypeError, ValueError):
        return None


def expected_exefs(layout, exefs, game=GAME):
    expected = json.loads((layout.tools / 'data' / f'expected-{game}.json').read_text(encoding='utf-8'))
    # Only the lifted modules and main.npdm: recomp/layout.py lays out every NSO in the installed ExeFS, so an
    # unlifted subsdk copied there would be loaded and its DT_INIT would jump into code that was never lifted.
    hashes = {name: value for name, value in expected['exefs_sha256'].items() if name in (*MODULES, 'main.npdm')}
    for name, value in hashes.items():
        p = exefs / name
        ensure_plain(p)
        if not p.is_file() or sha256(p) != value:
            raise InstallError('dkb.exefs_invalid', path=str(p))
    return hashes


def select_target(layout, exefs):
    main = exefs / 'main'
    ensure_plain(main)
    if main.is_file():
        value = sha256(main)
        for game in TARGETS:
            path = layout.tools / 'data' / f'expected-{game}.json'
            if path.is_file():
                expected = json.loads(path.read_text(encoding='utf-8'))
                if expected['exefs_sha256']['main'] == value:
                    return game
    raise InstallError('dkb.exefs_invalid', path=str(main))


def tool_layout(layout, options):
    package = (options.package or layout.root).resolve()
    llvm = (options.toolchain or (package / 'llvm' if (package / 'llvm').is_dir() else layout.llvm)).resolve()
    deps = options.deps or (package / 'runtime' / 'deps' if (package / 'runtime' / 'deps').is_dir() else layout.deps)
    ninja = options.ninja or (package / 'bin' / ('ninja' + EXE))
    if not ninja.is_file():
        ninja = layout.ninja if layout.ninja.is_file() else Path(shutil.which('ninja') or ninja)
    dll_dir = options.dll_dir
    if dll_dir is None:
        # A tool package without the runtime DLLs (#433: a folder picked in the setup's tool package field) falls back
        # to the setup's own bin, which every release carries.
        tries = ([deps / 'bin'] if deps else []) + [package / 'bin', layout.root / 'bin']
        dll_dir = next((d for d in tries if (d / 'SDL3.dll').is_file()), package / 'bin')
    dlls = tuple(sorted(dll_dir.glob('*.dll'))) if os.name == 'nt' else layout.dlls
    return replace(layout, llvm=llvm, deps=deps.resolve() if deps else None, ninja=ninja.resolve(), dlls=dlls)


def source_key(layout, *folders):
    values = []
    for folder in folders:
        base = layout.root / folder
        for p in sorted(base.rglob('*')) if base.is_dir() else [base]:
            if p.is_file() and '__pycache__' not in p.parts:
                values.append((p.relative_to(layout.root).as_posix(), sha256(p)))
    return digest(values)


def tree_key(base):
    return digest([(p.relative_to(base).as_posix(), sha256(p)) for p in sorted(base.rglob('*'))
                   if p.is_file() and '__pycache__' not in p.parts])


def prebuilt_runtime(layout):
    """The release's runtime/libgalaxyrt.a, built with the folder's toolchain and sysroot, or None: a checkout compiles
    runtime/ from source, and so does a source package that carries no library."""
    return layout.runtime_lib if not layout.dev and layout.runtime_lib.is_file() else None


def matches_owner(path, expected):
    ensure_plain(path)
    try:
        return json.loads(path.read_text(encoding='utf-8')) == expected
    except (OSError, ValueError):
        return False


def preflight(layout, options, dest, temp, rep):
    if options.jobs < 1:
        raise InstallError('dkb.jobs')
    if options.lang and ini.canonical_language(options.lang) not in ini.LANGUAGES:
        raise InstallError('ui.need_lang')
    ensure_plain(dest / STATE)
    old = statefile.load(dest, STATE)
    if old is not None and (old.get('game') not in TARGETS or old.get('destination') != str(dest)):
        raise InstallError('dkb.dest_unrelated', path=str(dest))
    recorded = old['sources'] if old else {}
    data_record = old.get('steps', {}).get('dkb_data', {}) if old else {}
    pipeline = digest(*(sha256(Path(__file__).with_name(n)) for n in ('bananza.py', 'runner.py', 'state.py')))
    packer = layout.tools / 'dkb_pack_romfs.py'
    romfs_data_format = (digest(ROMFS_DATA_FORMAT_VERSION, ROMFS_INDEX_SCHEMA, sha256(packer))
                         if packer.is_file() else None)
    data_format_current = (romfs_data_format is not None and
                           data_record.get('romfs_data_format') == romfs_data_format)
    use_recorded_source = not (options.exefs or options.romfs)
    exefs_arg = options.exefs or (Path(recorded['exefs']) if recorded.get('exefs') else None)
    romfs_arg = options.romfs or (Path(recorded['romfs']) if recorded.get('romfs') else None)
    source_missing = use_recorded_source and not (
        exefs_arg and romfs_arg and exefs_arg.is_dir() and romfs_arg.is_dir())
    # Reuse the installed packed snapshot on ordinary updates, even while the original dump is still present.
    # Loose in-place RomFS has its own checkpoint below because the game reads that source folder directly.
    dest_source = bool(
        old and use_recorded_source and
        (data_format_current or source_missing) and
        (not getattr(options, 'verify', False) or source_missing) and
        not getattr(options, 'romfs_in_place', False) and not recorded.get('romfs_in_place') and
        {'key', 'sha256'} <= data_record.keys() and
        (dest / 'exefs').is_dir() and (dest / 'romfs' / 'romfs.bin').is_file() and
        (dest / 'romfs' / 'index.json').is_file())
    dest_source_cached = False
    if dest_source:
        ensure_plain(dest / 'romfs' / 'romfs.bin')
        ensure_plain(dest / 'romfs' / 'index.json')
        dest_source_cached = data_format_current and packed_checkpoint_current(dest / 'romfs', data_record)
        if not dest_source_cached and not source_missing:
            dest_source = False
        if dest_source_cached:
            try:
                expected_exefs(layout, dest / 'exefs', old['game'])
            except InstallError as error:
                if error.id != 'dkb.exefs_invalid':
                    raise
                if source_missing:
                    raise
                dest_source = dest_source_cached = False
        if dest_source_cached:
            cached_count = data_record.get('romfs_file_count')
            needs_index_check = data_record.get('romfs_index_schema') != ROMFS_INDEX_SCHEMA
            needs_index_check = (needs_index_check or not isinstance(cached_count, int) or
                                 isinstance(cached_count, bool) or cached_count < 1)
            if needs_index_check:
                try:
                    manifest = pack_manifest(dest / 'romfs', verify_image=False)
                except InstallError:
                    if source_missing:
                        raise
                    dest_source = dest_source_cached = False
                else:
                    cached_count = len(manifest['files'])
                    data_record['romfs_file_count'] = cached_count
                    data_record['romfs_index_schema'] = ROMFS_INDEX_SCHEMA
            if dest_source_cached and not source_missing and romfs_count_incomplete(layout, old['game'], cached_count):
                dest_source = dest_source_cached = False

    # In-place RomFS has no packed image to checkpoint. Its saved index already records every path, size and hash;
    # compare that small checkpoint and the recorded source path instead of inventorying the 70k loose files again.
    # Explicitly reselecting either source or --verify opts back into a full source inventory.
    dest_in_place_cached = False
    if (old and use_recorded_source and not source_missing and
            data_format_current and not getattr(options, 'verify', False) and recorded.get('romfs_in_place') and
            exefs_arg and romfs_arg):
        ensure_plain((dest / 'romfs').absolute())
        try:
            expected_exefs(layout, dest / 'exefs', old['game'])
        except InstallError as error:
            if error.id != 'dkb.exefs_invalid':
                raise
        else:
            checkpoint = loose_checkpoint_current(dest / 'romfs', romfs_arg, data_record)
            if checkpoint:
                cached_count, cached_hash = checkpoint
                if not romfs_count_incomplete(layout, old['game'], cached_count):
                    data_record.update(sha256=cached_hash, romfs_file_count=cached_count,
                                       romfs_index_schema=ROMFS_INDEX_SCHEMA)
                    dest_in_place_cached = True

    if dest_source:
        exefs_arg, romfs_arg = dest / 'exefs', dest / 'romfs'
    if not exefs_arg or not romfs_arg:
        raise InstallError('dkb.need_folders')
    for p in (exefs_arg, romfs_arg, dest, temp):
        ensure_plain(p.absolute())
    exefs, romfs = exefs_arg.resolve(), romfs_arg.resolve()
    if not exefs.is_dir() or not romfs.is_dir():
        raise InstallError('dkb.need_folders')
    game = select_target(layout, exefs)
    # The recorded sources stay as they were, so the Data step's key and a later run still work.
    inputs = () if dest_source else (exefs, romfs)   # the install folder is the source: no overlap to reject
    sources = dict(recorded) if dest_source else {'exefs': str(exefs), 'romfs': str(romfs)}
    # In place: the game reads the RomFS folder itself (romfs_dir, runtime/romfs.c loose mode) and no 9 GB image is
    # packed into the install. A resume without folders keeps the choice the last run recorded.
    if getattr(options, 'romfs_in_place', False) or (not options.romfs and recorded.get('romfs_in_place')):
        sources['romfs_in_place'] = True
    in_place = bool(sources.get('romfs_in_place'))
    if old is not None and old['game'] != game:
        raise InstallError('dkb.dest_unrelated', path=str(dest))
    if dest.exists() and not dest.is_dir():
        raise InstallError('dkb.dest_unrelated', path=str(dest))
    nested = nested_work(dest, options.temp, layout.temp)
    for a, b in ((dest, temp), *((out, source) for out in (dest, temp) for source in inputs)):
        if (a, b) == (dest, temp) and nested:
            continue   # the AppImage's default work folder lives in the install folder, and nowhere else may
        if contains(a, b) or contains(b, a):
            raise InstallError('dkb.path_overlap', path=str(a), other=str(b))
    entries = {p.name for p in dest.iterdir()} if dest.exists() else set()
    dest_owner = {'game': game, 'destination': str(dest)}
    from_saved_folder = SAVES_OWNER in entries and matches_owner(dest / SAVES_OWNER, dest_owner)
    if old is None and entries:
        resume_files = {'.dkb-setup.lock', NESTED}
        if from_saved_folder:
            allowed = {SAVES_OWNER, STATE + '.tmp', *resume_files}
            ours = all(name in allowed or name.lower() in KEPT_SAVES for name in entries)
        else:
            ours = entries <= {DEST_OWNER, *resume_files} and matches_owner(dest / DEST_OWNER, dest_owner)
        if not ours:
            raise InstallError('dkb.dest_unrelated', path=str(dest))
    owner = {'game': game, 'destination': str(dest), 'temporary': str(temp)}
    for p in (temp / OWNER, dest / STATE, dest / (STATE + '.tmp'), dest / DEST_OWNER):
        ensure_plain(p)
    if temp.exists() and any(temp.iterdir()):
        try:
            actual = json.loads((temp / OWNER).read_text(encoding='utf-8'))
        except (ValueError, OSError):
            actual = None
        if actual != owner:
            raise InstallError('dkb.temp_unrelated', path=str(temp))
    plain_tree(temp)
    plain_destination(dest, layout.dlls)
    # Reject mixed-version inputs before any writer can replace a checkpoint or installed file.
    rep.progress('check', 'dkb_base')
    hashes = expected_exefs(layout, exefs, game)
    packed = (romfs / 'index.json').is_file() and (romfs / 'romfs.bin').is_file()
    if packed and in_place:
        raise InstallError('dkb.in_place_folder', path=str(romfs))
    if packed:
        ensure_plain(romfs / 'index.json')
        ensure_plain(romfs / 'romfs.bin')
        if dest_source_cached:
            count = data_record['romfs_file_count']
            manifest = None
            romfs_id = None
            romfs_size = 0
        else:
            manifest = pack_manifest(romfs)
            count = len(manifest['files'])
            romfs_id = digest(manifest)
            romfs_size = 0 if dest_source else manifest['romfs_size']   # verified where it is: nothing is copied
        check_romfs_count(layout, game, count, romfs, rep)
        files = None
    else:
        if dest_in_place_cached:
            files = None
            count = data_record['romfs_file_count']
            check_romfs_count(layout, game, count, romfs, rep)
            romfs_id = data_record['sha256']
            romfs_size = 0
        else:
            files = inventory(romfs, rep)
            check_romfs_count(layout, game, len(files), romfs, rep)
            romfs_id = digest(files)
            romfs_size = 0 if in_place else sum(e['size'] + 15 for e in files)   # in place: nothing copied or packed
    missing = [p for p in (layout.clang, layout.ninja, layout.recomp / 'gen.py',
                           layout.recomp / f'patches-{game}.txt', layout.tools / 'dkb_pack_romfs.py',
                           layout.tools / 'data' / f'expected-{game}.json')
               if not p.is_file()]
    # The release compiles runtime/ into libgalaxyrt.a except the install-side sources, so romfs.c is only needed without it.
    if prebuilt_runtime(layout) is None and not (layout.runtime / 'romfs.c').is_file():
        missing.append(layout.runtime / 'romfs.c')
    if layout.deps:
        missing += [p for p in (layout.deps / 'include', layout.deps / 'lib') if not p.is_dir()]
    if os.name == 'nt':
        names = {p.name for p in layout.dlls}
        lacking = {'SDL3.dll', 'libopus-0.dll'} - names
        if lacking:
            # Name the folder and the files, so a report (#433) shows whether the package lost them or the wrong
            # folder was searched.
            folder = layout.dlls[0].parent if layout.dlls else (Path(options.dll_dir) if options.dll_dir else
                                                                 layout.root / 'bin')
            raise InstallError('dkb.dlls_missing', path=str(folder), files=', '.join(sorted(lacking)))
    if missing:
        raise InstallError('dkb.tools_missing', paths='; '.join(map(str, missing)))
    return dict(old=old, from_saved_folder=from_saved_folder, game=game, sources=sources, hashes=hashes, files=files,
                romfs_id=romfs_id, romfs_size=romfs_size,
                owner=owner, packed=packed, in_place=in_place, dest_source=dest_source,
                dest_source_cached=dest_source_cached, dest_in_place_cached=dest_in_place_cached,
                pipeline=pipeline, romfs_data_format=romfs_data_format)


class BananzaContext(Context):
    patch_key = None   # set by Lift.key: the fingerprint of the mods' code patches (installer/exefs_patch.py), None without

    def save(self):
        plain_outputs(self)
        ensure_plain(self.dest / STATE)
        ensure_plain(self.dest / (STATE + '.tmp'))
        self.dest.mkdir(parents=True, exist_ok=True)
        statefile.save(self.dest, self.state, STATE)
        if self.info['from_saved_folder']:
            # The install record now establishes ownership. Until it is written, the marker only permits setup.
            statefile.save(self.dest, {'game': self.info['game'], 'destination': str(self.dest)}, DEST_OWNER)
            (self.dest / SAVES_OWNER).unlink(missing_ok=True)
            self.info['from_saved_folder'] = False


def owned_dir(ctx, path):
    ensure_plain(path)
    if not contains(ctx.temp, path) or path == ctx.temp:
        raise InstallError('dkb.path_overlap', path=str(path), other=str(ctx.temp))
    if json.loads((ctx.temp / OWNER).read_text(encoding='utf-8')) != ctx.info['owner']:
        raise InstallError('dkb.temp_unrelated', path=str(ctx.temp))
    if path.exists():
        plain_tree(path)
        shutil.rmtree(path)
    path.mkdir(parents=True)


def publish_exefs(ctx, stage):
    """Copy the checked ExeFS files into the install and delete any other file there (an unlifted subsdk left by an
    older setup would be laid out and loaded; expected_exefs)."""
    for name in ctx.info['hashes']:
        copy_file(stage / 'exefs' / name, ctx.dest / 'exefs' / name)
    for old in (ctx.dest / 'exefs').iterdir():
        if old.name not in ctx.info['hashes']:
            ensure_plain(old)
            old.unlink()


def copy_file(src, dst):
    ensure_plain(dst)
    dst.parent.mkdir(parents=True, exist_ok=True)
    temporary = dst.with_name(dst.name + '.setup-part')
    ensure_plain(temporary)
    try:
        shutil.copyfile(src, temporary)
        try:
            shutil.copymode(src, temporary)  # keeps the executable bit
        except OSError:
            pass
        os.replace(temporary, dst)
    except PermissionError:
        raise InstallError('compile.exe_in_use', path=str(dst)) from None


def lock_temp(temp):
    """An OS-held lock, released even after a crashed process; no PID guessing or stale-lock deletion."""
    path = temp / '.dkb-setup.lock'
    ensure_plain(path)
    stream = path.open('a+b')
    if path.stat().st_size == 0:
        stream.write(b'0')
        stream.flush()
    stream.seek(0)
    try:
        if os.name == 'nt':
            import msvcrt
            msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(stream.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        stream.close()
        raise InstallError('dkb.busy', path=str(temp)) from None
    return stream


def run_tool(ctx, step, command, env=None, cwd=None, name=None):
    plain_outputs(ctx)
    log = ctx.temp / 'logs' / f'{name or step}.log'
    ensure_plain(log)
    log.parent.mkdir(parents=True, exist_ok=True)
    ctx.reporter.progress(step, 'dkb_run', force=True)
    with log.open('w', encoding='utf-8') as out:
        try:
            proc = subprocess.Popen(list(map(str, command)), cwd=cwd or ctx.layout.root, stdin=subprocess.DEVNULL,
                                    stdout=out, stderr=subprocess.STDOUT,
                                    env=dict(os.environ, PYTHONUNBUFFERED='1', PYTHONIOENCODING='utf-8', **(env or {})),
                                    start_new_session=os.name != 'nt')
        except OSError as e:
            if getattr(e, 'winerror', None) != 740:   # ERROR_ELEVATION_REQUIRED
                raise
            ctx.reporter.log(f'{step}: Windows requires elevation to start {command[0]}')
            raise InstallError('dkb.elevation_required', exe=Path(str(command[0])).name) from None
        try:
            code = proc.wait()
        except BaseException:
            if proc.poll() is None:
                if os.name == 'nt':
                    subprocess.run(['taskkill', '/T', '/F', '/PID', str(proc.pid)], capture_output=True)
                else:
                    os.killpg(proc.pid, signal.SIGKILL)
                proc.wait()
            raise
    if code:
        raise InstallError('dkb.tool_failed', step=step, code=code, log=str(log))
    plain_outputs(ctx)


class Check(Step):
    id, always = 'check', True

    def run(self, ctx):
        disk = lambda path: next(p for p in (path, *path.parents) if p.exists())
        dest_disk, temp_disk = disk(ctx.dest), disk(ctx.temp)
        free, temp_free = shutil.disk_usage(dest_disk).free, shutil.disk_usage(temp_disk).free
        same_disk = dest_disk.stat().st_dev == temp_disk.stat().st_dev
        temp_need = ctx.info['romfs_size'] + (10 << 30)
        need = ctx.info['romfs_size'] + (3 << 30) + (temp_need if same_disk else 0)
        ctx.reporter.emit('space', dest=str(ctx.dest), need=need, free=free, temp=str(ctx.temp),
                          temp_need=temp_need, temp_free=temp_free, same_disk=same_disk)
        # Name the disk that is short: the temporary folder defaults to the setup folder (layout.temp), not the install
        # folder, so a player who only moves the install folder to a roomier disk still fails on the setup's disk.
        gib = lambda n: round(n / (1 << 30), 1)
        if free < need:
            raise InstallError('dkb.space', path=str(ctx.dest), need=gib(need), free=gib(free))
        if temp_free < temp_need:
            raise InstallError('dkb.temp_disk_space', path=str(ctx.temp), need=gib(temp_need), free=gib(temp_free))
        ctx.temp.mkdir(parents=True, exist_ok=True)
        self.host(ctx)
        ctx.verify_kept(self.id)

    def host(self, ctx):
        exe = ctx.temp / ('hostcheck' + EXE)
        command = [ctx.layout.clang, '-O1', ctx.layout.root / 'installer' / 'hostcheck.c', '-o', exe]
        if ctx.layout.deps:
            command += ['-I', ctx.layout.deps / 'include']
        if os.name != 'nt':
            command += ['-ldl']
            homebrew = Path('/opt/homebrew/include')
            if (homebrew / 'vulkan').is_dir():
                # Homebrew's prefix is not in clang's default search list: the Vulkan header lives there (tools/build_game.py:384)
                command += ['-I', homebrew]
        if ctx.layout.sysroot:
            # The release's clang has no system headers of its own: build against the sysroot, as the game does (#293)
            command += ['--target=x86_64-linux-gnu', f'--sysroot={ctx.layout.sysroot}']
        run_tool(ctx, self.id, command)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        try:
            host = json.loads(result.stdout)
        except ValueError:
            raise InstallError('check.host_probe_failed', code=result.returncode) from None
        # Without AVX2 the game builds for x86-64-v2 (tools/build_game.py then compiles runtime/ instead of the
        # release's v3 library)
        if not host['x86_64_v3'] and not host['x86_64_v2']:
            raise InstallError('check.cpu_no_avx2')
        if not host['loader']:
            raise InstallError('check.vulkan_missing')
        if not any(tuple(d['api'][:2]) >= (1, 3) for d in host['devices']):
            raise InstallError('check.vulkan_no_device')
        commit = host.get('commit_limit_gib')   # Windows only; the game commits about 14 GB, so leave room for the system
        if commit is not None and commit < COMMIT_WARN_GIB:
            ctx.reporter.warning('warn.low_commit_limit', commit=f'{commit:.0f}', need=COMMIT_WARN_GIB)


class Data(Step):
    id = 'dkb_data'

    def key(self, ctx):
        if ctx.info['dest_source'] or ctx.info['dest_in_place_cached']:
            # Reuse the saved key only while the Data output format and all data-producing code are unchanged.
            record = ctx.state['steps'].get('dkb_data', {})
            if record.get('romfs_data_format') == ctx.info['romfs_data_format']:
                return record['key']
        parts = [ctx.info['hashes'], ctx.info['romfs_id'], ctx.info['pipeline'],
                 sha256(ctx.layout.tools / 'dkb_pack_romfs.py')]
        if ctx.info['in_place']:
            parts.append(['romfs_in_place', ctx.info['sources']['romfs']])
        return digest(*parts)

    def current(self, ctx, record):
        if record.get('romfs_data_format') != ctx.info['romfs_data_format']:
            return False
        try:
            expected_exefs(ctx.layout, ctx.dest / 'exefs', ctx.info['game'])
            if 'loose' in record:
                if ctx.info.get('dest_in_place_cached'):
                    # preflight already checked the index fingerprint and every indexed file's existence and size
                    return True
                loose = Path(record['loose'])
                source = Path(ctx.info['sources']['romfs'])
                return (loose.resolve() == source.resolve() and loose.is_dir() and
                        sha256(ctx.dest / 'romfs' / 'index.json') == record['index_sha256'])
            return packed_checkpoint_current(ctx.dest / 'romfs', record)
        except (OSError, InstallError, KeyError):
            return False

    def verify(self, ctx, record):
        if not ctx.verify and (ctx.info.get('dest_source_cached') or ctx.info.get('dest_in_place_cached')):
            # A release update may keep a current checkpoint; --verify deliberately bypasses this fast path.
            return self.current(ctx, record)
        if 'loose' in record:
            try:
                files = ctx.info['files']
                if files is None:
                    files = inventory(Path(record['loose']), ctx.reporter)
                return (self.current(ctx, record) and digest(files) == record.get('sha256') and
                        len(files) == record.get('romfs_file_count'))
            except (InstallError, OSError, TypeError):
                return False
        try:
            manifest = pack_manifest(ctx.dest / 'romfs')
            return (manifest['romfs_sha256'] == record['sha256'] and
                    (record.get('romfs_file_count') is None or
                     len(manifest['files']) == record['romfs_file_count']) and
                    record.get('romfs_index_schema') == ROMFS_INDEX_SCHEMA and
                    sha256(ctx.dest / 'romfs' / 'index.json') == record['index_sha256'])
        except (InstallError, KeyError, OSError):
            return False

    def run(self, ctx):
        if ctx.info['dest_source']:
            return self.verify_in_place(ctx)
        stage = ctx.temp / 'data'
        owned_dir(ctx, stage)
        sources = ctx.info['sources']
        exefs = Path(sources['exefs'])
        for name in ctx.info['hashes']:
            copy_file(exefs / name, stage / 'exefs' / name)
        romfs = Path(sources['romfs'])
        if ctx.info['in_place'] and ctx.info['files'] is None:
            # The loose checkpoint changed after preflight; revalidate before publishing a replacement index.
            ctx.info['files'] = inventory(romfs, ctx.reporter)
            check_romfs_count(ctx.layout, ctx.info['game'], len(ctx.info['files']), romfs, ctx.reporter)
            ctx.info['romfs_id'] = digest(ctx.info['files'])
            ctx.info['dest_in_place_cached'] = False
            ctx.keys[self.id] = self.key(ctx)
        expected_exefs(ctx.layout, stage / 'exefs', ctx.info['game'])
        if ctx.info['in_place']:
            return self.in_place(ctx, stage, romfs)
        set_romfs_dir(ctx, None)
        if ctx.info['packed']:
            for name in ('romfs.bin', 'index.json'):
                copy_file(romfs / name, stage / 'romfs' / name)
        else:
            run_tool(ctx, self.id, [ctx.layout.python, ctx.layout.tools / 'dkb_pack_romfs.py', '--dir', romfs,
                                     '--out', stage / 'romfs'])
        manifest = pack_manifest(stage / 'romfs')
        if ctx.info['packed'] and digest(manifest) != ctx.info['romfs_id']:
            raise InstallError('dkb.input_changed', path=str(romfs))
        if ctx.info['files'] is not None:
            # Compare every packed file with the preflight content snapshot; no NCA authenticity is claimed.
            files = ctx.info['files']
            if [(e['path'], e['size']) for e in manifest['files']] != [(e['path'], e['size']) for e in files]:
                raise InstallError('dkb.input_changed', path=str(romfs))
            with (stage / 'romfs' / 'romfs.bin').open('rb') as packed:
                for entry, source in zip(manifest['files'], files):
                    packed.seek(entry['offset'])
                    h, remaining = hashlib.sha256(), entry['size']
                    while remaining:
                        block = packed.read(min(CHUNK, remaining))
                        if not block:
                            raise InstallError('dkb.pack_invalid', path=str(romfs), detail='short file')
                        h.update(block)
                        remaining -= len(block)
                    if h.hexdigest() != source['sha256']:
                        raise InstallError('dkb.input_changed', path=str(romfs / source['path']))
        # Final names are replaced only after the complete stage has passed its checks.
        publish_exefs(ctx, stage)
        for name in ('romfs.bin', 'index.json'):
            copy_file(stage / 'romfs' / name, ctx.dest / 'romfs' / name)
        image = ctx.dest / 'romfs' / 'romfs.bin'
        return {'sha256': manifest['romfs_sha256'], 'size': image.stat().st_size, 'mtime_ns': image.stat().st_mtime_ns,
                'index_sha256': sha256(ctx.dest / 'romfs' / 'index.json'),
                'romfs_file_count': len(manifest['files']), 'romfs_index_schema': ROMFS_INDEX_SCHEMA,
                'romfs_data_format': ctx.info['romfs_data_format']}

    def verify_in_place(self, ctx):
        """Check the installed ExeFS and both parts of the packed RomFS before reusing them."""
        expected_exefs(ctx.layout, ctx.dest / 'exefs', ctx.info['game'])
        romfs = ctx.dest / 'romfs'
        recorded = ctx.state['steps']['dkb_data']
        manifest = pack_manifest(romfs)
        if manifest['romfs_sha256'] != recorded['sha256']:
            raise InstallError('dkb.input_changed', path=str(romfs))
        index = romfs / 'index.json'
        index_sha256 = sha256(index)
        if index_sha256 != recorded.get('index_sha256'):
            raise InstallError('dkb.input_changed', path=str(index))
        image = romfs / 'romfs.bin'
        return {'sha256': recorded['sha256'], 'size': image.stat().st_size, 'mtime_ns': image.stat().st_mtime_ns,
                'index_sha256': index_sha256, 'romfs_file_count': len(manifest['files']),
                'romfs_index_schema': ROMFS_INDEX_SCHEMA,
                'romfs_data_format': ctx.info['romfs_data_format']}

    def in_place(self, ctx, stage, romfs):
        """index.json of the folder as dkb_pack_romfs.py would pack it (the offsets only size the index), with each
        file's SHA-256 from preflight, and romfs_dir in galaxy.ini; the installed romfs.bin, if any, is removed."""
        entries, off = [], 0
        for e in ctx.info['files']:
            off += -off % 16
            entries.append({'path': e['path'], 'offset': off, 'size': e['size'], 'sha256': e['sha256']})
            off += e['size']
        manifest = {'status': 'pass', 'source': 'loose RomFS folder read in place; each file hashed by the setup',
                    'loose': str(romfs), 'romfs_size': off, 'romfs_sha256': ctx.info['romfs_id'], 'files': entries}
        (stage / 'romfs').mkdir(parents=True, exist_ok=True)
        (stage / 'romfs' / 'index.json').write_text(json.dumps(manifest), encoding='utf-8')
        publish_exefs(ctx, stage)
        copy_file(stage / 'romfs' / 'index.json', ctx.dest / 'romfs' / 'index.json')
        ensure_plain(ctx.dest / 'romfs' / 'romfs.bin')
        (ctx.dest / 'romfs' / 'romfs.bin').unlink(missing_ok=True)
        set_romfs_dir(ctx, str(romfs))
        return {'loose': str(romfs), 'sha256': ctx.info['romfs_id'],
                'romfs_file_count': len(ctx.info['files']), 'romfs_index_schema': ROMFS_INDEX_SCHEMA,
                'romfs_data_format': ctx.info['romfs_data_format'],
                'index_sha256': sha256(ctx.dest / 'romfs' / 'index.json')}
def set_romfs_dir(ctx, folder):
    """romfs_dir in galaxy.ini: the folder the game reads in place; None removes the key (the packed image is read)."""
    for name in ('galaxy.ini', 'galaxy.ini.tmp', 'totk.ini'):
        ensure_plain(ctx.dest / name)
    if folder or (ctx.dest / 'galaxy.ini').is_file() or (ctx.dest / 'totk.ini').is_file():
        ctx.dest.mkdir(parents=True, exist_ok=True)
        ini.write(ctx.dest, None, ctx.layout.ini_example, 'galaxy.ini', fallback='totk.ini',
                  change=lambda text: ini.set_value(text, 'romfs_dir', folder, 'files'))


class Lift(Step):
    id, transient = 'lift', True

    def key(self, ctx):
        # The mods' code patches (installer/exefs_patch.py): a changed set lifts and builds again, none keeps the old key.
        patches = ctx.patch_key = exefs_patch.patch_key(ctx.dest)   # once per run: Lift.run reuses it
        return digest(ctx.keys['dkb_data'], source_key(ctx.layout, 'recomp'), *([patches] if patches else []))

    def current(self, ctx, record):
        gen = ctx.temp / 'gen'
        try:
            for name in MODULES:
                m = json.loads((gen / name / 'manifest.json').read_text(encoding='utf-8'))
                if not m['chunks'] or not all((gen / name / chunk).is_file() for chunk in m['chunks']):
                    return False
            return ((gen / 'layout.json').is_file() and (gen / 'patches.h').is_file() and
                    record.get('outputs') == tree_key(gen))
        except (OSError, KeyError, ValueError):
            return False

    def run(self, ctx):
        gen = ctx.temp / 'gen'
        plain_outputs(ctx)
        gen.mkdir(parents=True, exist_ok=True)
        exefs, table = ctx.dest / 'exefs', ctx.layout.recomp / f"patches-{ctx.info['game']}.txt"
        applied = []
        if ctx.patch_key:
            # The lifter reads a patched copy; the installed ExeFS (and the hashes the game checks) stay the original.
            # The writes also go to gen/exefs_patches.json, which the game build bakes in for the guest memory.
            patched = ctx.temp / 'exefs-patched'
            owned_dir(ctx, patched)
            applied = exefs_patch.apply(ctx.dest, exefs, patched, table, ctx.reporter)
            if applied:
                exefs = patched
        run_tool(ctx, self.id, [ctx.layout.python, ctx.layout.recomp / 'gen.py', '--exefs', exefs,
                                 '--out', gen, '--modules', ','.join(MODULES), '--jobs', ctx.options.jobs,
                                 '--patches', table])
        exefs_patch.write_table(gen, applied)
        return {'outputs': tree_key(gen)}


class Compile(Step):
    id = 'compile'

    def key(self, ctx):
        lib = prebuilt_runtime(ctx.layout)
        return digest(ctx.keys['lift'], source_key(ctx.layout, 'runtime', 'tools/build_game.py', 'tools/romfs_index.py'),
                      str(ctx.layout.llvm), str(ctx.layout.deps),
                      sha256(ctx.layout.clang), sha256(ctx.layout.ninja),
                      tree_key(ctx.layout.deps) if ctx.layout.deps else 'system-libraries',
                      [(str(p), sha256(p)) for p in ctx.layout.dlls],
                      sha256(lib) if lib else 'runtime-from-source')

    def current(self, ctx, record):
        exe = ctx.dest / ('galaxy' + EXE)
        try:
            return (exe.is_file() and sha256(exe) == record.get('sha256') and
                    sha256(ctx.dest / 'romfs-index.bin') == record.get('index_sha256') and
                    all(sha256(ctx.dest / p.name) == sha256(p) for p in ctx.layout.dlls))
        except OSError:
            return False

    def run(self, ctx):
        out = ctx.temp / 'build'
        game = ctx.info['game']
        args = [ctx.layout.python, ctx.layout.tools / 'build_game.py', '--version', game, '--expected',
                ctx.layout.tools / 'data' / f'expected-{game}.json', '--gen', ctx.temp / 'gen', '--out', out,
                '--modules', ','.join(MODULES), '--exefs', ctx.dest / 'exefs', '--romfs', ctx.dest / 'romfs',
                '--profile', ctx.dest / 'profile', '--runtime', ctx.layout.runtime, '--toolchain', ctx.layout.llvm,
                '--ninja', ctx.layout.ninja, '--jobs', ctx.options.jobs, '--full-build']
        lib = prebuilt_runtime(ctx.layout)
        if lib:
            args += ['--runtime-lib', lib]
        if ctx.layout.deps:
            args += ['--deps', ctx.layout.deps]
        if ctx.layout.sysroot:
            args += ['--sysroot', ctx.layout.sysroot]
        run_tool(ctx, self.id, args)
        for p in (out / ('galaxy' + EXE), out / 'romfs-index.bin', *ctx.layout.dlls):
            copy_file(p, ctx.dest / p.name)
        return {'sha256': sha256(ctx.dest / ('galaxy' + EXE)), 'index_sha256': sha256(ctx.dest / 'romfs-index.bin')}


def renhdrum_platform():
    """Where setup fetches RenHDrum's library: Windows and Linux."""
    return os.name == 'nt' or sys.platform.startswith('linux')


class Renhdrum(Step):
    """RenHDrum's library and its license files next to the game (installer/renhdrum.py), on Windows and Linux. It
    is MIT OR Apache-2.0, so nothing is asked; the game loads it only while renhdrum = auto (F1 > Controls). A failed
    download warns and setup goes on without it; the next setup tries again. --renhdrum off, recorded as
    state['renhdrum'] = 'off' so a later setup keeps it, fetches nothing and leaves files already there untouched."""
    id = 'dkb_renhdrum'

    def key(self, ctx):
        return digest('renhdrum', renhdrum.TAG, ctx.state.get('renhdrum') or 'on')

    def current(self, ctx, record):
        if not renhdrum_platform() or ctx.state.get('renhdrum') == 'off':
            return True
        try:   # sizes only here; verify hashes them
            return record.get('files') is True and all(
                (ctx.dest / name).stat().st_size == size for _, name, size, _ in renhdrum.FILES)
        except OSError:
            return False

    def verify(self, ctx, record):
        return not renhdrum_platform() or ctx.state.get('renhdrum') == 'off' or renhdrum.installed(ctx.dest)

    def run(self, ctx):
        if not renhdrum_platform():
            ctx.reporter.log('renhdrum: no RenHDrum library for this platform; nothing fetched')
            return {'files': False}
        if ctx.state.get('renhdrum') == 'off':
            ctx.reporter.log('renhdrum: turned off; nothing fetched, files already there stay')
            return {'files': False}
        for _, name, _, _ in renhdrum.FILES:
            ensure_plain(ctx.dest / name)
            ensure_plain(ctx.dest / (name + '.part'))
        total = renhdrum.total_bytes()
        ctx.reporter.progress(self.id, 'dkb_fetch', 0, total, 'bytes', force=True)
        try:
            renhdrum.fetch(ctx.dest, lambda done: ctx.reporter.progress(self.id, 'dkb_fetch', done, total, 'bytes'))
        except renhdrum.FetchError as error:
            ctx.reporter.warning('warn.dkb_renhdrum_failed', file=error.args[0], detail=error.args[1])
            return {'files': False}   # not current: the next setup tries again
        return {'files': True, 'tag': renhdrum.TAG}


class Prepare(Step):
    id = 'dkb_verify'

    def key(self, ctx):
        return digest(ctx.keys['compile'], ctx.state['lang'])

    def current(self, ctx, record):
        return record.get('selftest') is True

    def run(self, ctx):
        for name in ('galaxy.ini', 'galaxy.ini.tmp', 'totk.ini'):
            ensure_plain(ctx.dest / name)
        ini.write(ctx.dest, ctx.state['lang'], ctx.layout.ini_example, 'galaxy.ini', fallback='totk.ini')
        run_tool(ctx, self.id, [ctx.dest / ('galaxy' + EXE), '--selftest'])
        return {'selftest': True}


class Cleanup(Step):
    id, always = 'cleanup', True

    def run(self, ctx):
        for name in ('data', 'gen', 'build'):
            p = ctx.temp / name
            if p.exists():
                owned_dir(ctx, p)
                p.rmdir()


def all_steps():
    return [Check(), Data(), Lift(), Compile(), Renhdrum(), Prepare(), Cleanup()]


def cancel(*_):
    raise KeyboardInterrupt


def write_owner(path, value):
    ensure_plain(path)
    try:
        with path.open('x', encoding='utf-8') as stream:
            json.dump(value, stream)
    except FileExistsError:
        if json.loads(path.read_text(encoding='utf-8')) != value:
            raise InstallError('dkb.temp_unrelated', path=str(path.parent)) from None


def nested_work(dest, temp, layout_temp):
    """True when the work folder goes inside dest: the AppImage's mount is read-only and its folder may sit on a
    full disk, so with no --temp the install folder (on the player's chosen drive) holds it."""
    return bool(os.environ.get('APPIMAGE')) and not temp and not layout_temp


def fix_temp_env(temp):
    """Point TMP, TEMP and TMPDIR at <temp>/tmp when the inherited value is not an existing folder. Clang makes its
    object files there and stops with "unable to make temporary file" otherwise: RecompLauncher 0.90 on Windows started
    the setup that way and the check step failed at once. A valid value is kept."""
    names = ('TMP', 'TEMP') if os.name == 'nt' else ('TMPDIR',)
    # An unset TMPDIR is fine on POSIX (/tmp); on Windows clang needs TMP or TEMP
    ok = lambda n: os.path.isdir(os.environ[n]) if os.environ.get(n) else os.name != 'nt'
    if all(ok(n) for n in names):
        return
    own = temp / 'tmp'
    own.mkdir(parents=True, exist_ok=True)
    for n in names:
        os.environ[n] = str(own)
    tempfile.tempdir = None   # gettempdir() caches its first answer


def work_folder(dest, temp, layout_temp):
    """The folder that holds this install's generated C, objects and logs, for a resolved dest."""
    raw_base = (temp or layout_temp or (dest if nested_work(dest, temp, layout_temp) else dest.parent) / NESTED).absolute()
    ensure_plain(raw_base)
    tag = hashlib.sha256(str(dest).lower().encode()).hexdigest()[:12]
    # The work folder's name goes onto compiler and MSBuild command lines that split on spaces (issue 134): keep
    # only characters that need no quoting. The tag already tells two destinations apart; a name that was safe
    # keeps its folder, so an interrupted setup still resumes.
    safe = ''.join(ch if ch.isascii() and (ch.isalnum() or ch in '._-') else '_' for ch in dest.name)
    return raw_base.resolve() / f'dkb-{safe}-{tag}'


def folder_size(folder):
    return sum(p.stat().st_size for p in folder.rglob('*') if p.is_file())


def clean(dest, temp=None, layout_temp=None):
    """Delete the work folder of the install at dest, once its owner file says it is ours; returns (folder, bytes
    freed). dest itself is never touched."""
    ensure_plain(dest.absolute())
    dest = dest.resolve()
    folder = work_folder(dest, temp, layout_temp)
    if not folder.is_dir():
        raise InstallError('dkb.clean_nothing', path=str(folder))
    try:
        ensure_plain(folder / OWNER)
        owner = json.loads((folder / OWNER).read_text(encoding='utf-8'))
        ours = (isinstance(owner, dict) and owner.get('destination') == str(dest) and owner.get('temporary') == str(folder)
                and owner.get('game') in TARGETS)
    except (OSError, ValueError):
        ours = False
    if not ours:
        raise InstallError('dkb.temp_unrelated', path=str(folder))
    plain_tree(folder)
    # A setup running on this folder holds its lock: dkb.busy then. The lock is released before the delete, since
    # Windows cannot delete a file this process holds open; a setup starting in between is the window that remains.
    lock_temp(folder).close()
    size = folder_size(folder)
    shutil.rmtree(folder)
    return folder, size


def clean_main(options):
    rep = Reporter()
    try:
        folder, size = clean(options.dest, options.temp, layouts.find(options.root).temp)
    except InstallError as e:
        rep.error(e.id, e.params)
        return 1
    rep.emit('cleaned', folder=str(folder), bytes=size)
    return 0


def uninstall(dest, temp=None, layout_temp=None, keep_saves=True):
    """Remove the install at dest and its work folder; returns (removed paths, bytes freed). Needs our state or owner
    record for this destination. With keep_saves, the destination and player files stay. Links in paths to be deleted
    are refused before anything is deleted."""
    ensure_plain(dest.absolute())
    dest = dest.resolve()
    ensure_plain(dest / STATE)
    ensure_plain(dest / DEST_OWNER)
    try:
        old = statefile.load(dest, STATE)
        owner = old if old is not None else json.loads((dest / DEST_OWNER).read_text(encoding='utf-8'))
        ours = isinstance(owner, dict) and owner.get('destination') == str(dest) and owner.get('game') in TARGETS
    except (OSError, ValueError, statefile.StateError):
        ours = False
    if not ours:
        raise InstallError('dkb.uninstall_unowned', path=str(dest))
    # dkb.busy while a setup runs. Taken before the listing, since it creates the lock file the listing must include;
    # released before the deletes, since Windows cannot delete a file this process holds open.
    lock_temp(dest).close()
    entries = list(dest.iterdir())
    kept = {p for p in entries if keep_saves and p.name.lower() in KEPT_SAVES}
    entries = [p for p in entries if p not in kept]
    for p in entries:
        plain_tree(p)
        if linked(p):
            raise InstallError('dkb.path_link', path=str(p))
    folder = work_folder(dest, temp, layout_temp)
    plain_tree(folder)
    removed, freed = [], 0
    if folder.is_dir():
        try:
            folder, size = clean(dest, temp, layout_temp)
            removed.append(str(folder))
            freed += size
        except InstallError as e:
            if e.id != 'dkb.clean_nothing':
                raise
    if kept:
        # Leave separate proof for a later setup. This marker alone never authorizes deletion.
        marker, pending_marker = dest / SAVES_OWNER, dest / (SAVES_OWNER + '.tmp')
        for p in (marker, pending_marker):
            ensure_plain(p)
        statefile.save(dest, {'game': owner['game'], 'destination': str(dest)}, SAVES_OWNER)
        entries = [p for p in entries if p not in (marker, pending_marker)]
    # Keep the install's authority until the rest is removed so an interrupted uninstall can resume.
    for p in sorted(entries, key=lambda p: p.name in (STATE, DEST_OWNER)):
        if p.is_dir():
            freed += folder_size(p)
            shutil.rmtree(p)
        else:
            freed += p.stat().st_size
            p.unlink()
        removed.append(str(p))
    if not keep_saves:
        dest.rmdir()
    return removed, freed


def uninstall_main(options):
    rep = Reporter()
    try:
        removed, freed = uninstall(options.dest, options.temp, layouts.find(options.root).temp,
                                   keep_saves=not options.delete_saves)
    except InstallError as e:
        rep.error(e.id, e.params)
        return 1
    rep.emit('uninstalled', removed=removed, bytes=freed, saves_kept=not options.delete_saves)
    return 0

MOD_MAX_BYTES = 8 << 30   # unpacked size cap of one mod zip
MOD_MAX_ENTRIES = 200000


class ModZipError(Exception):
    pass


def safe_mod_entries(names, infos):
    """The (info, relative parts) of a zip's files, with one shared top folder stripped; ModZipError for an entry that
    could leave the folder (absolute, drive letter, `..`, symlink) or for a zip over the size or count cap."""
    if len(infos) > MOD_MAX_ENTRIES:
        raise ModZipError('too many entries')
    if sum(i.file_size for i in infos) > MOD_MAX_BYTES:
        raise ModZipError('too large')
    items = []
    for info in infos:
        name = info.filename.replace('\\', '/')
        parts = [p for p in name.split('/') if p not in ('', '.')]
        if name.startswith('/') or '..' in parts or any(':' in p for p in parts):
            raise ModZipError(f'unsafe path {info.filename}')
        if (info.external_attr >> 16) & 0o170000 == 0o120000:
            raise ModZipError(f'symlink {info.filename}')
        if parts:
            items.append((info, parts, info.is_dir()))
    tops = {parts[0] for _, parts, is_dir in items if len(parts) > 1 or is_dir}
    flat = any(len(parts) == 1 and not is_dir for _, parts, is_dir in items)
    strip = len(tops) == 1 and not flat and next(iter(tops)).lower() not in ('romfs', 'exefs', 'atmosphere', 'contents')
    return [(i, parts[1:] if strip else parts, d) for i, parts, d in items if len(parts) > strip or (not d and not strip)]


def unpack_mod_zips(dest, reporter):
    """Unpack every mods/*.zip into mods/<stem>/ unless that folder exists, then move the zip to mods/.zips/. The game
    has no inflate, so setup does it. A zip is unpacked into a temp folder and renamed at the end; a refused or broken
    zip stays where it is and is reported."""
    import zipfile
    mods = Path(dest) / 'mods'
    if not mods.is_dir():
        return
    for zpath in sorted(p for p in mods.iterdir() if p.is_file() and p.suffix.lower() == '.zip'):
        target = mods / zpath.stem
        if target.exists():
            reporter.warning('warn.dkb_mod_zip_exists', zip=zpath.name, folder=target.name)
            continue
        tmp = mods / f'.unzip-{zpath.stem}.tmp'
        try:
            shutil.rmtree(tmp, ignore_errors=True)
            with zipfile.ZipFile(zpath) as zf:
                entries = safe_mod_entries(None, zf.infolist())
                tmp.mkdir()
                for info, parts, is_dir in entries:
                    out = tmp.joinpath(*parts)
                    if is_dir:
                        out.mkdir(parents=True, exist_ok=True)
                        continue
                    out.parent.mkdir(parents=True, exist_ok=True)
                    with zf.open(info) as src, open(out, 'wb') as dst:
                        shutil.copyfileobj(src, dst)
            if not any(tmp.iterdir()):
                raise ModZipError('empty')
            tmp.rename(target)
            (mods / '.zips').mkdir(exist_ok=True)
            dst = mods / '.zips' / zpath.name
            if dst.exists():
                dst.unlink()
            zpath.replace(dst)
            reporter.log(render(reporter.catalog, 'info.dkb_mod_zip_unpacked', {'zip': zpath.name, 'folder': target.name}))
        except (ModZipError, zipfile.BadZipFile, OSError, RuntimeError, NotImplementedError) as e:
            reporter.warning('warn.dkb_mod_zip_refused', zip=zpath.name, detail=str(e))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


def add_mod_main(options):
    """--add-mod: copy the given zips into <dest>/mods/ and unpack them; nothing is rebuilt."""
    rep = Reporter()
    mods = options.dest / 'mods'
    mods.mkdir(parents=True, exist_ok=True)
    for z in options.add_mod:
        if not z.is_file():
            rep.warning('warn.dkb_mod_zip_refused', zip=z.name, detail='not a file')
            return 1
        if z.parent.resolve() != mods.resolve():
            shutil.copy2(z, mods / z.name)
    unpack_mod_zips(options.dest, rep)
    rep.close()
    return 0


def main(options):
    rep = LauncherReporter() if getattr(options, 'prepare', False) else Reporter()
    done = None
    locks = []
    started = time.monotonic()
    try:
        for name in ('SIGBREAK', 'SIGTERM'):
            if hasattr(signal, name):
                signal.signal(getattr(signal, name), cancel)
        ensure_plain(options.dest.absolute())
        dest = options.dest.resolve()
        ensure_plain(dest / STATE)
        if getattr(options, 'prepare', False):
            # First, before anything can stop the run: a --prepare run that ends on a wrong input (preflight, the
            # layout, the state file) must not leave the marker of an older build, or RecompLauncher counts the game
            # as set up and Play starts that build. cli.main removes it too, for a command line it refuses.
            done = dest / PREPARE_DONE
            done_tmp = done.with_name(done.name + '.tmp')
            ensure_plain(done)
            ensure_plain(done_tmp)
            done.unlink(missing_ok=True)
            done_tmp.unlink(missing_ok=True)
        previous = statefile.load(dest, STATE)
        options = copy.copy(options)
        found = layouts.find(options.root)
        # A resume reuses the tool paths the last run recorded, for a checkout run with its own --toolchain or --deps.
        # A release carries its tools, and the folder of the release that made the install may be gone or older (a new
        # release unpacked elsewhere): its own tools win there, and so does an explicit --package. A recorded path
        # that no longer exists is never reused.
        if (previous and previous.get('game') in TARGETS and previous.get('destination') == str(dest) and found.dev and
                options.package is None):
            for name, value in previous.get('build_tools', {}).items():
                if (name in ('toolchain', 'deps', 'ninja', 'dll_dir') and getattr(options, name) is None and
                        value and Path(value).exists()):
                    setattr(options, name, Path(value))
        layout = tool_layout(found, options)
        temp = work_folder(dest, options.temp, layout.temp)
        info = preflight(layout, options, dest, temp, rep)
        # All read-only validation succeeded. Logs and owned output may now be created.
        temp.mkdir(parents=True, exist_ok=True)
        fix_temp_env(temp)
        write_owner(temp / OWNER, info['owner'])
        locks.append(lock_temp(temp))
        dest.mkdir(parents=True, exist_ok=True)
        if info['old'] is not None or not info['from_saved_folder']:
            write_owner(dest / DEST_OWNER, {'game': info['game'], 'destination': str(dest)})
        locks.append(lock_temp(dest))
        plain_tree(temp)
        plain_destination(dest, layout.dlls)
        log = temp / 'logs' / time.strftime('install-%Y%m%d-%H%M%S.log')
        ensure_plain(log)
        log.parent.mkdir(parents=True, exist_ok=True)
        rep.log_file = log.open('a', encoding='utf-8', buffering=1)
        rep.log_path = log
        ctx = BananzaContext(layout, dest, temp, rep, options, state=info['old'], verify=options.verify)
        ctx.info = info
        ctx.state.update(game=info['game'], destination=str(dest), sources=info['sources'])
        ctx.state['build_tools'] = {'toolchain': str(layout.llvm), 'deps': str(layout.deps) if layout.deps else None,
                                    'ninja': str(layout.ninja),
                                    'dll_dir': str(layout.dlls[0].parent) if layout.dlls else None}
        ctx.state['lang'] = ini.canonical_language(options.lang or ctx.state.get('lang') or 'en-US')
        choice = getattr(options, 'renhdrum', None)   # on (the default) or off: recorded, so a later setup keeps it
        if choice == 'off':
            ctx.state['renhdrum'] = 'off'
        elif choice == 'on':
            ctx.state.pop('renhdrum', None)
        unpack_mod_zips(dest, rep)   # before the steps: a zip's code patches count in this run
        steps = all_steps()
        rep.emit('start', release=layout.release, mode=ctx.mode, dev=layout.dev, dest=str(dest), log=str(log),
                 game=info['game'], game_exe='galaxy' + EXE, steps=[s.id for s in steps])
        result = run_steps(steps, ctx)
    except InstallError as e:
        rep.error(e.id, e.params)
        result = 'failed'
    except statefile.StateError as e:
        rep.error(e.id, {'path': str(e.path)})
        result = 'failed'
    except KeyboardInterrupt:
        result = 'cancelled'
    except (OSError, ValueError, KeyError, TypeError, ImportError) as e:
        rep.error('internal', {'exception': type(e).__name__, 'detail': str(e)})
        result = 'failed'
    if result == 'ok':
        unpack_mod_zips(dest, rep)
        if done is not None:
            marker_tmp = done.with_name(done.name + '.tmp')
            try:
                # Publish atomically so RecompLauncher never sees a partially written completion marker.
                marker_tmp.write_text(layout.release + '\n', encoding='utf-8')
                os.replace(marker_tmp, done)
            except OSError as e:
                try:
                    marker_tmp.unlink(missing_ok=True)
                except OSError as cleanup:
                    detail = f'{e}; could not remove temporary completion marker: {cleanup}'
                else:
                    detail = str(e)
                rep.error('internal', {'exception': type(e).__name__, 'detail': detail})
                result = 'failed'
    rep.emit('end', result=result, seconds=round(time.monotonic() - started, 1))
    rep.close()
    for lock in locks:
        lock.close()
    return {'ok': 0, 'failed': 1, 'cancelled': 3}[result]
