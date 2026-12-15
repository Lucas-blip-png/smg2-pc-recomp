"""Folder installer safety/resume tests with synthetic files and tiny stand-in build tools; no game or GPU."""
import contextlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from installer import bananza as b
from installer import cli
from installer.events import Reporter, load_catalog, render
from installer.guilogic import Catalog, Form
from installer.layout import Layout


def symlinks_allowed():
    """Whether this account may create symbolic links: Windows allows it only with Developer Mode or administrator
    rights (WinError 1314 otherwise). The redirect tests below need them; the junction test does not."""
    with tempfile.TemporaryDirectory() as folder:
        try:
            (Path(folder) / 'link').symlink_to(Path(folder) / 'target')
            return True
        except OSError:
            return False


SYMLINKS = symlinks_allowed()
NO_SYMLINKS = 'this account may not create symbolic links (Windows: Developer Mode off and not administrator)'


def tree(folder):
    """A folder as a {name: bytes | tree} snapshot."""
    return {p.name: tree(p) if p.is_dir() else p.read_bytes() for p in sorted(folder.iterdir())}


class InstallerTest(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory()
        self.addCleanup(self.work.cleanup)
        # The check step asks for the space a real install needs (about 13 GiB for these tiny files, since it adds
        # fixed headroom); the synthetic install writes kilobytes, so the free space of the test machine's temp disk
        # must not decide the result. A test that wants the space error patches disk_usage itself.
        roomy = patch.object(b.shutil, 'disk_usage', return_value=SimpleNamespace(free=1 << 50))
        roomy.start()
        self.addCleanup(roomy.stop)
        # The RenHDrum step fetches on every setup of its platforms; no test may reach the network, so the download is a
        # stand-in that writes one byte per file.
        def renhdrum_fetch(folder, progress=None):
            for _, name, _, _ in b.renhdrum.FILES:
                (Path(folder) / name).write_bytes(b'x')
        stand_in = [patch.object(b.renhdrum, 'fetch', side_effect=renhdrum_fetch),
                    patch.object(b.renhdrum, 'FILES', tuple((u, n, 1, h) for u, n, _, h in b.renhdrum.FILES))]
        for p in stand_in:
            p.start()
            self.addCleanup(p.stop)
        base = Path(self.work.name).resolve()   # macOS: $TMPDIR is under the /var link, which the installer resolves
        self.root, self.exefs, self.romfs = base / 'source', base / 'dump exefs', base / 'dump romfs'
        self.dest, self.temp = base / 'installed [game]', base / 'temporary'
        self.calls = []
        for p in (self.root, self.exefs, self.romfs):
            p.mkdir()
        for name in ('main', 'subsdk2', 'sdk', 'rtld', 'main.npdm'):
            (self.exefs / name).write_bytes(('synthetic ' + name).encode())
        (self.romfs / 'folder').mkdir()
        (self.romfs / 'folder' / 'café.bin').write_bytes(b'synthetic resource' * 23)
        (self.romfs / 'other.bin').write_bytes(bytes(range(251)))
        for name in ('tools/data', 'recomp', 'runtime', 'llvm/bin', 'deps/include', 'deps/lib', 'bin'):
            (self.root / name).mkdir(parents=True, exist_ok=True)
        hashes = {p.name: b.sha256(p) for p in self.exefs.iterdir()}
        (self.root / 'tools/data/expected-smg2v131.json').write_text(json.dumps({'exefs_sha256': hashes}))
        (self.root / 'runtime/romfs.c').write_text('// synthetic fixture')
        (self.root / 'recomp/patches-smg2v131.txt').write_text('# synthetic patch table')
        shutil.copyfile(ROOT / 'tools/dkb_pack_romfs.py', self.root / 'tools/dkb_pack_romfs.py')
        (self.root / 'tools/romfs_index.py').write_text('# synthetic fixture')
        (self.root / 'recomp/gen.py').write_text('''
import json, pathlib, sys
a=sys.argv; out=pathlib.Path(a[a.index('--out')+1])
assert a[a.index('--modules')+1]=='main,subsdk2,sdk'
assert pathlib.Path(a[a.index('--patches')+1]).name=='patches-smg2v131.txt'
out.mkdir(parents=True,exist_ok=True)
(out/'layout.json').write_text('{}'); (out/'patches.h').write_text('// synthetic')
for name in ('main','subsdk2','sdk'):
    (out/name).mkdir(exist_ok=True)
    (out/name/(name+'_0000.c')).write_text('// synthetic fixture, no game code')
    (out/name/'manifest.json').write_text(json.dumps({'chunks':[name+'_0000.c'],'stats':{'patched_sites':1}}))
''')
        (self.root / 'tools/build_game.py').write_text('''
import pathlib, sys
a=sys.argv; out=pathlib.Path(a[a.index('--out')+1]); out.mkdir(parents=True,exist_ok=True)
assert a[a.index('--version')+1]=='smg2v131' and '--runtime-lib' not in a
assert '--full-build' in a and pathlib.Path(a[a.index('--expected')+1]).name=='expected-smg2v131.json'
(out/('galaxy.exe' if sys.platform=='win32' else 'galaxy')).write_bytes(b'synthetic executable')
(out/'romfs-index.bin').write_bytes(b'synthetic index')
(out/'obj').mkdir(exist_ok=True)
(out/'obj/guest.o').write_bytes(b'synthetic object')
''')
        for name in ('clang' + b.EXE, 'ninja' + b.EXE):
            (self.root / ('llvm/bin' if name.startswith('clang') else 'bin') / name).write_bytes(b'synthetic tool')
        dlls = []
        if os.name == 'nt':
            for name in ('SDL3.dll', 'libopus-0.dll'):
                p = self.root / 'bin' / name
                p.write_bytes(b'synthetic runtime library')
                dlls.append(p)
        self.layout = Layout(root=self.root, dev=True, release='test', python=Path(sys.executable),
                             tools=self.root/'tools', recomp=self.root/'recomp', llvm=self.root/'llvm',
                             deps=self.root/'deps', runtime=self.root/'runtime', runtime_lib=self.root/'unused.a',
                             ninja=self.root/'bin'/('ninja'+b.EXE),
                             dlls=tuple(dlls), temp=self.temp)
        self.options = SimpleNamespace(base=None, update=None, keys=None, jobs=2, lang='en-US', exefs=self.exefs,
                                       romfs=self.romfs, dest=self.dest, temp=self.temp, root=self.root, verify=False,
                                       package=self.root, toolchain=None, deps=None, ninja=None, dll_dir=None)

    def run_install(self, fail=None):
        original = b.run_tool
        def tool(ctx, step, command, env=None, cwd=None, name=None):
            self.calls.append((step, list(map(str, command))))
            if fail:
                fail(ctx, step, command)
            if step == 'dkb_verify':
                return
            return original(ctx, step, command, env, cwd, name)
        output = io.StringIO()
        with patch.object(b.layouts, 'find', return_value=self.layout), patch.object(b.Check, 'host'), \
                patch.object(b, 'run_tool', side_effect=tool), contextlib.redirect_stdout(output):
            code = b.main(self.options)
        lines = output.getvalue().splitlines()
        if getattr(self.options, 'prepare', False):   # RecompLauncher's lines, not JSON events
            return code, lines
        return code, [json.loads(line) for line in lines]

    def track_data_runs(self):
        """Track Data.run directly; in-place paths do not call run_tool."""
        runs = []
        original = b.Data.run

        def track(step, ctx):
            runs.append(step.id)
            return original(step, ctx)

        return runs, patch.object(b.Data, 'run', new=track)

    def host_warnings(self, **extra):
        host = dict(x86_64_v3=True, loader=True, devices=[{'name': 'gpu', 'api': [1, 3, 0]}], **extra)
        out = io.StringIO()
        ctx = SimpleNamespace(temp=self.temp, layout=self.layout, reporter=Reporter(out=out))
        with patch.object(b, 'run_tool'), patch.object(b.subprocess, 'run',
                                                       return_value=SimpleNamespace(stdout=json.dumps(host), returncode=0)):
            b.Check().host(ctx)   # a warning must not raise
        return [json.loads(line)['id'] for line in out.getvalue().splitlines() if json.loads(line)['type'] == 'warning']

    def check_space(self, dest_free, temp_free):
        """Run the check step's space test with the install folder and the temporary folder on two disks."""
        self.dest.mkdir()
        self.temp.mkdir()
        free = {self.dest: dest_free, self.temp: temp_free}
        real_stat = Path.stat
        def stat(path, **kw):
            if path in free:   # one device per folder, so the two needs are checked separately
                return SimpleNamespace(st_dev=1 if path == self.dest else 2, st_mode=real_stat(path, **kw).st_mode)
            return real_stat(path, **kw)
        ctx = SimpleNamespace(dest=self.dest, temp=self.temp, info={'romfs_size': 1 << 30},
                              reporter=Reporter(out=io.StringIO()))
        with patch.object(b.shutil, 'disk_usage', side_effect=lambda p: SimpleNamespace(free=free[Path(p)])), \
                patch.object(Path, 'stat', autospec=True, side_effect=stat), \
                self.assertRaises(b.InstallError) as error:
            b.Check().run(ctx)
        return error.exception

    def test_space_error_names_the_short_temporary_disk(self):
        # A player who moves only the install folder to a roomy disk must learn that the setup folder's disk is full.
        error = self.check_space(dest_free=1 << 40, temp_free=1 << 30)
        self.assertEqual(error.id, 'dkb.temp_disk_space')
        self.assertEqual(error.params['path'], str(self.temp))
        self.assertEqual((error.params['need'], error.params['free']), (11.0, 1.0))

    def test_space_error_names_the_short_install_disk(self):
        error = self.check_space(dest_free=1 << 30, temp_free=1 << 40)
        self.assertEqual(error.id, 'dkb.space')
        self.assertEqual(error.params['path'], str(self.dest))
        self.assertEqual((error.params['need'], error.params['free']), (4.0, 1.0))

    def test_low_commit_limit_warns_and_continues(self):
        self.assertEqual(self.host_warnings(commit_limit_gib=17.9), ['warn.low_commit_limit'])

    def test_enough_or_unknown_commit_limit_does_not_warn(self):
        self.assertEqual(self.host_warnings(commit_limit_gib=30.0), [])
        self.assertEqual(self.host_warnings(), [])

    def test_invalid_base_writes_nothing(self):
        (self.exefs / 'main').write_bytes(b'unsupported update')
        code, events = self.run_install()
        self.assertEqual(code, 1)
        self.assertEqual(next(e['id'] for e in events if e['type']=='error'), 'dkb.exefs_invalid')
        self.assertFalse(self.dest.exists())
        self.assertFalse(self.temp.exists())

    def test_unrelated_destination_is_preserved(self):
        self.dest.mkdir()
        (self.dest / 'keep.txt').write_text('untouched')
        self.assertEqual(self.run_install()[0], 1)
        self.assertEqual((self.dest / 'keep.txt').read_text(), 'untouched')
        self.assertFalse(self.temp.exists())

    def test_overlap_is_rejected(self):
        self.options.dest = self.exefs / 'output'
        self.assertEqual(self.run_install()[0], 1)
        self.assertFalse(self.options.dest.exists())

    def test_unowned_temp_is_preserved(self):
        tag = b.hashlib.sha256(str(self.dest).lower().encode()).hexdigest()[:12]
        safe = ''.join(c if c.isascii() and (c.isalnum() or c in '._-') else '_' for c in self.dest.name)
        target = self.temp / f'dkb-{safe}-{tag}'
        target.mkdir(parents=True)
        (target / 'keep.txt').write_text('untouched')
        self.assertEqual(self.run_install()[0], 1)
        self.assertEqual((target / 'keep.txt').read_text(), 'untouched')
        self.assertFalse(self.dest.exists())

    def appimage_install(self):
        """A run as the AppImage runs it: APPIMAGE set, no --temp, and a layout without a temp folder."""
        self.options.temp = None
        self.layout = self.layout.__class__(**{**self.layout.__dict__, 'temp': None})
        return patch.dict(os.environ, {'APPIMAGE': '/tmp/Galaxy-Setup.AppImage'})

    def test_a_missing_temp_folder_is_replaced_by_the_work_folder(self):
        # RecompLauncher on Windows started the setup with TMP and TEMP naming no folder, and clang failed (#547)
        names = ('TMP', 'TEMP') if os.name == 'nt' else ('TMPDIR',)
        gone = str(self.dest.parent / 'no-such-folder')
        with patch.dict(os.environ, dict.fromkeys(names, gone)):
            b.fix_temp_env(self.dest)
            for n in names:
                self.assertEqual(os.environ[n], str(self.dest / 'tmp'))
                self.assertTrue(os.path.isdir(os.environ[n]))
            self.assertEqual(tempfile.gettempdir(), str(self.dest / 'tmp'))
        tempfile.tempdir = None
        with patch.dict(os.environ, dict.fromkeys(names, str(self.dest.parent))):   # a valid one is kept
            b.fix_temp_env(self.dest / 'other')
            self.assertEqual(os.environ[names[0]], str(self.dest.parent))

    def test_appimage_work_folder_lives_in_the_install_folder(self):
        with self.appimage_install():
            code, events = self.run_install()
            self.assertEqual(code, 0, events)
            folder = b.work_folder(self.dest.resolve(), None, None)
            self.assertEqual(folder.parent, self.dest.resolve() / '.dkb-setup')
            self.assertTrue((folder / b.OWNER).is_file())
            self.assertFalse((self.dest.parent / '.dkb-setup').exists())
            self.calls.clear()
            self.assertEqual(self.run_install()[0], 0)   # a resume does not trip over its own work folder
            self.assertEqual(self.calls, [])
            freed = b.clean(self.dest)[1]
            self.assertGreater(freed, 0)
            self.assertFalse(folder.exists())
            self.assertTrue((self.dest / 'galaxy-install.json').is_file())
            self.assertEqual(self.run_install()[0], 0)
            removed, _ = b.uninstall(self.dest, keep_saves=False)
            self.assertIn(str(folder), removed)
            self.assertFalse(self.dest.exists())

    def test_appimage_still_refuses_a_temp_inside_the_install_folder(self):
        with self.appimage_install():
            self.options.temp = self.dest / 'work'
            self.assertEqual(self.run_install()[0], 1)
            self.assertFalse(self.dest.exists())

    def test_build_game_cmd_arg_quotes_posix_shell_metacharacters_and_escapes_ninja_dollars(self):
        import shlex
        sys.path.insert(0, str(ROOT / 'tools'))
        try:
            import build_game
        finally:
            sys.path.pop(0)

        with patch.object(build_game, 'WIN', False):
            self.assertEqual(build_game.cmd_arg('plain/path_1-a.c'), 'plain/path_1-a.c')
            samples = [
                '/tmp/installed [game]/.dkb-setup/dkb-x/build',
                '/tmp/DKB (2)/build',
                '/tmp/cost $100 [a]/build',
                "/tmp/don't $(rm) [x]/build",
            ]
            for raw in samples:
                quoted = build_game.cmd_arg(raw)
                # Every literal '$' must be doubled for Ninja before /bin/sh sees the command.
                self.assertEqual(quoted.count('$$'), raw.count('$'), raw)
                self.assertNotIn('$', quoted.replace('$$', ''), raw)
                # After Ninja unescapes '$$' -> '$', POSIX /bin/sh must recover the exact token.
                self.assertEqual(shlex.split(quoted.replace('$$', '$')), [raw], raw)

            rt = Path(self.work.name) / 'rt [v1]'
            gen = Path(self.work.name) / 'installed [game]' / 'gen'
            out = Path(self.work.name) / 'cost $100 (2)' / 'build'
            for folder in (rt, gen, out):
                folder.mkdir(parents=True)
            with patch.object(build_game, 'RUNTIME', rt), patch.object(build_game, 'DARWIN', False), \
                    patch.object(build_game, 'DEPS', None), patch.object(build_game, 'vma_include', return_value=rt):
                text = build_game.ninja_file(gen, out, {}, 2)[0]
            vars_by_name = dict(line.split(' = ', 1) for line in text.splitlines() if ' = ' in line)
            gen_tokens = shlex.split(vars_by_name['genflags'].replace('$$', '$'))
            rt_tokens = shlex.split(vars_by_name['rtflags'].replace('$$', '$'))
            ld_tokens = shlex.split(vars_by_name['ldflags'].replace('$$', '$'))
            self.assertIn(build_game.flag_path(rt), gen_tokens)
            self.assertIn(build_game.flag_path(gen), gen_tokens)
            self.assertIn(build_game.flag_path(out), rt_tokens)
            self.assertIn(f'-Map={build_game.flag_path(out / "galaxy.map")}', ld_tokens)

        with patch.object(build_game, 'WIN', True):
            self.assertEqual(build_game.cmd_arg('plain/path'), 'plain/path')
            self.assertEqual(build_game.cmd_arg('C:/Program Files/dkb'), '"C:/Program Files/dkb"')
            self.assertEqual(build_game.cmd_arg('C:/a$b/c d'), '"C:/a$$b/c d"')
            self.assertEqual(build_game.cmd_arg('C:/a$b/cd'), 'C:/a$$b/cd')

    def test_outside_the_appimage_the_work_folder_stays_beside_the_install_folder(self):
        with patch.dict(os.environ):
            os.environ.pop('APPIMAGE', None)
            self.assertEqual(b.work_folder(self.dest.resolve(), None, None).parent,
                             self.dest.resolve().parent / '.dkb-setup')
            self.layout = self.layout.__class__(**{**self.layout.__dict__, 'temp': None})
            self.options.temp = self.dest / 'work'
            self.assertEqual(self.run_install()[0], 1)

    def test_setup_writes_only_to_the_install_and_work_folders(self):
        # The same idea as the CI job's empty HOME (.github/workflows/installer-tests.yml), as a test: the home, config,
        # cache and temp folders a tool could fall back on all point at one empty folder, which must stay empty (#402).
        home = Path(self.work.name) / 'home'
        home.mkdir()
        names = ('HOME', 'USERPROFILE', 'APPDATA', 'LOCALAPPDATA', 'XDG_CACHE_HOME', 'XDG_CONFIG_HOME', 'XDG_DATA_HOME',
                 'TMP', 'TEMP', 'TMPDIR')
        with patch.dict(os.environ, {n: str(home) for n in names}), patch.object(tempfile, 'tempdir', str(home)):
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(list(home.iterdir()), [])

    def test_clean_deletes_only_an_owned_work_folder(self):
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        folder = b.work_folder(self.dest.resolve(), self.temp, None)
        self.assertTrue(folder.is_dir())
        expected = b.folder_size(folder)
        before = tree(self.dest)
        out = io.StringIO()
        args = SimpleNamespace(dest=self.dest, temp=self.temp, root=self.root)
        with patch.object(b.layouts, 'find', return_value=self.layout), contextlib.redirect_stdout(out):
            self.assertEqual(b.clean_main(args), 0)
        self.assertEqual(json.loads(out.getvalue().splitlines()[-1])['bytes'], expected)
        self.assertFalse(folder.exists())
        self.assertEqual(tree(self.dest), before)
        with patch.object(b.layouts, 'find', return_value=self.layout), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(b.clean_main(args), 1)   # nothing left to delete

    def test_clean_refuses_a_missing_or_wrong_owner_file(self):
        folder = b.work_folder(self.dest.resolve(), self.temp, None)
        folder.mkdir(parents=True)
        (folder / 'keep.txt').write_text('untouched')
        with self.assertRaises(b.InstallError):
            b.clean(self.dest, self.temp)
        (folder / b.OWNER).write_text(json.dumps({'game': b.GAME, 'destination': 'elsewhere', 'temporary': str(folder)}))
        with self.assertRaises(b.InstallError):
            b.clean(self.dest, self.temp)
        self.assertEqual((folder / 'keep.txt').read_text(), 'untouched')

    def installed_with_saves(self):
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        (self.dest / 'profile').mkdir()
        (self.dest / 'profile' / 'save.bin').write_text('save')
        (self.dest / 'galaxy.ini').write_text('[x]')
        (self.dest / 'mods').mkdir()
        return b.work_folder(self.dest.resolve(), self.temp, None)

    def test_uninstall_keeps_saves_by_default(self):
        folder = self.installed_with_saves()
        removed, freed = b.uninstall(self.dest, self.temp)
        self.assertGreater(freed, 0)
        self.assertIn(str(folder), removed)
        self.assertFalse(folder.exists())
        self.assertEqual({p.name for p in self.dest.iterdir()}, {b.SAVES_OWNER, 'galaxy.ini', 'mods', 'profile'})
        self.assertEqual((self.dest / 'profile' / 'save.bin').read_text(), 'save')

    def test_reinstall_after_keeping_saves_preserves_files_and_can_resume(self):
        self.installed_with_saves()
        (self.dest / 'mods').rmdir()
        mods = self.dest / 'Mods'
        mods.mkdir()
        mod = mods / 'personal.txt'
        mod.write_text('mod')
        setting = self.dest / 'galaxy.ini'
        setting.write_text('music_volume = 37\n')
        b.uninstall(self.dest, self.temp)

        with patch.object(b.shutil, 'disk_usage', return_value=SimpleNamespace(free=0)):
            self.assertEqual(self.run_install()[0], 1)
        self.assertTrue((self.dest / b.SAVES_OWNER).is_file())
        self.assertFalse((self.dest / b.STATE).exists())
        self.assertFalse((self.dest / b.DEST_OWNER).exists())
        with self.assertRaises(b.InstallError) as error:
            b.uninstall(self.dest, self.temp, keep_saves=False)
        self.assertEqual(error.exception.id, 'dkb.uninstall_unowned')

        (self.dest / (b.STATE + '.tmp')).write_text('interrupted checkpoint')
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertTrue((self.dest / b.STATE).is_file())
        self.assertTrue((self.dest / b.DEST_OWNER).is_file())
        self.assertFalse((self.dest / b.SAVES_OWNER).exists())
        self.assertEqual((self.dest / 'profile' / 'save.bin').read_text(), 'save')
        self.assertEqual(mod.read_text(), 'mod')
        self.assertIn('music_volume = 37', setting.read_text())

        b.uninstall(self.dest, self.temp, keep_saves=False)
        self.assertFalse(self.dest.exists())

    def test_reinstall_resumes_after_first_checkpoint_before_owner_transition(self):
        self.installed_with_saves()
        b.uninstall(self.dest, self.temp)
        save = b.statefile.save
        pending_owner = self.dest / (b.DEST_OWNER + '.tmp')

        def interrupt(dest, state, name):
            if name == b.DEST_OWNER:
                pending_owner.write_text('partial owner')
                raise KeyboardInterrupt
            save(dest, state, name)

        with patch.object(b.statefile, 'save', side_effect=interrupt):
            self.assertEqual(self.run_install()[0], 3)
        self.assertTrue((self.dest / b.STATE).is_file())
        self.assertTrue((self.dest / b.SAVES_OWNER).is_file())
        self.assertTrue(pending_owner.is_file())

        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertTrue((self.dest / b.DEST_OWNER).is_file())
        self.assertFalse((self.dest / b.SAVES_OWNER).exists())
        self.assertFalse(pending_owner.exists())
        self.assertEqual((self.dest / 'profile' / 'save.bin').read_text(), 'save')

    def test_reinstall_refuses_unrelated_content_and_unrecognized_markers(self):
        self.installed_with_saves()
        b.uninstall(self.dest, self.temp)
        unrelated = self.dest / 'unrelated.txt'
        unrelated.write_text('keep this')
        code, events = self.run_install()
        self.assertEqual(code, 1, events)
        self.assertIn('dkb.dest_unrelated', [e.get('id') for e in events])
        self.assertEqual(unrelated.read_text(), 'keep this')
        unrelated.unlink()

        marker = self.dest / b.SAVES_OWNER
        original = marker.read_bytes()
        marker.unlink()
        for name, contents in (('', b''), (b.SAVES_OWNER, b'[]'), (b.SAVES_OWNER.upper(), original)):
            with self.subTest(marker=name, contents=contents):
                if name:
                    (self.dest / name).write_bytes(contents)
                code, events = self.run_install()
                self.assertEqual(code, 1, events)
                self.assertIn('dkb.dest_unrelated', [e.get('id') for e in events])
                self.assertEqual((self.dest / 'profile' / 'save.bin').read_text(), 'save')
                if name:
                    (self.dest / name).unlink()

    def test_uninstall_without_player_files_leaves_no_marker(self):
        with patch.object(b.shutil, 'disk_usage', return_value=SimpleNamespace(free=0)):
            self.assertEqual(self.run_install()[0], 1)
        b.uninstall(self.dest, self.temp)
        self.assertEqual(list(self.dest.iterdir()), [])

    def test_uninstall_keeps_ownership_until_install_files_are_removed(self):
        self.installed_with_saves()
        rmtree = shutil.rmtree

        def refuse_exefs(path):
            if path == self.dest.resolve() / 'exefs':
                raise PermissionError('ExeFS in use')
            return rmtree(path)

        with patch.object(b.shutil, 'rmtree', side_effect=refuse_exefs), self.assertRaises(PermissionError):
            b.uninstall(self.dest, self.temp)
        self.assertTrue((self.dest / b.STATE).is_file())
        self.assertTrue((self.dest / b.DEST_OWNER).is_file())
        b.uninstall(self.dest, self.temp)
        self.assertEqual({p.name for p in self.dest.iterdir()}, {b.SAVES_OWNER, 'galaxy.ini', 'mods', 'profile'})

    def test_uninstall_can_delete_saves_too(self):
        folder = self.installed_with_saves()
        (self.dest / '.dkb-setup.lock').unlink(missing_ok=True)   # uninstall's own lock file must go too
        b.uninstall(self.dest, self.temp, keep_saves=False)
        self.assertFalse(folder.exists())
        self.assertFalse(self.dest.exists())

    def test_uninstall_refuses_a_folder_that_is_not_ours(self):
        self.dest.mkdir()
        (self.dest / 'mine.txt').write_text('mine')
        with self.assertRaises(b.InstallError):
            b.uninstall(self.dest, self.temp, keep_saves=False)
        self.assertEqual((self.dest / 'mine.txt').read_text(), 'mine')

    def test_uninstall_refuses_a_link_and_deletes_nothing(self):
        if not symlinks_allowed():
            self.skipTest('symlinks are not allowed here')
        folder = self.installed_with_saves()
        outside = Path(self.work.name) / 'outside'
        outside.mkdir()
        (outside / 'keep.txt').write_text('keep')
        (self.dest / 'cache-link').symlink_to(outside, target_is_directory=True)
        with self.assertRaises(b.InstallError):
            b.uninstall(self.dest, self.temp)
        self.assertTrue(folder.is_dir())
        self.assertTrue((self.dest / 'galaxy-install.json').is_file())
        self.assertEqual((outside / 'keep.txt').read_text(), 'keep')

    def test_renhdrum_fetched_without_asking(self):
        # No option: on its platforms every setup fetches the library once and keeps it; a failed fetch warns, setup
        # still succeeds and the next setup tries again; elsewhere nothing is fetched.
        fetched = []
        lib = b.renhdrum.FILES[0][1]
        def fetch(folder, progress=None):
            fetched.append(Path(folder))
            for _, name, _, _ in b.renhdrum.FILES:
                (Path(folder) / name).write_bytes(b'x')
        files = tuple((url, name, 1, sha) for url, name, _, sha in b.renhdrum.FILES)
        platform = patch.object(b, 'renhdrum_platform', return_value=True)
        platform.start()
        self.addCleanup(platform.stop)
        with patch.object(b.renhdrum, 'fetch', side_effect=fetch), patch.object(b.renhdrum, 'FILES', files):
            self.assertEqual(self.run_install()[0], 0)
            self.assertEqual(fetched, [self.dest])
            self.assertTrue(b.statefile.load(self.dest, b.STATE)['steps']['dkb_renhdrum']['files'])
            self.assertEqual(self.run_install()[0], 0)
            self.assertEqual(fetched, [self.dest])   # recorded: nothing fetched again
            (self.dest / lib).unlink()
            self.assertEqual(self.run_install()[0], 0)
            self.assertEqual(len(fetched), 2)
        (self.dest / lib).unlink()
        offline = b.renhdrum.FetchError(lib, 'offline')
        with patch.object(b.renhdrum, 'fetch', side_effect=offline):
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertIn('warn.dkb_renhdrum_failed', [e.get('id') for e in events if e['type'] == 'warning'])
        self.assertFalse(b.statefile.load(self.dest, b.STATE)['steps']['dkb_renhdrum']['files'])

    def test_renhdrum_off_fetches_nothing_and_keeps_files(self):
        # --renhdrum off is recorded (a later setup without the flag keeps it), fetches nothing and leaves a
        # library already in the folder byte for byte; on turns the download back on.
        fetched = []
        lib = b.renhdrum.FILES[0][1]
        platform = patch.object(b, 'renhdrum_platform', return_value=True)
        platform.start()
        self.addCleanup(platform.stop)
        with patch.object(b.renhdrum, 'fetch', side_effect=lambda *a, **k: fetched.append(a)):
            self.options.renhdrum = 'off'
            self.assertEqual(self.run_install()[0], 0)
            (self.dest / lib).write_bytes(b'user managed')
            self.options.renhdrum = None
            self.assertEqual(self.run_install()[0], 0)
            self.assertEqual(fetched, [])
            self.assertEqual(b.statefile.load(self.dest, b.STATE)['renhdrum'], 'off')
            self.assertEqual((self.dest / lib).read_bytes(), b'user managed')
            self.options.renhdrum = 'on'
            self.assertEqual(self.run_install()[0], 0)
            self.assertEqual(len(fetched), 1)
            self.assertNotIn('renhdrum', b.statefile.load(self.dest, b.STATE))

    def test_renhdrum_platforms(self):
        for os_name, platform, wanted in (('nt', 'win32', True), ('posix', 'linux', True), ('posix', 'darwin', False)):
            with patch.object(b.os, 'name', os_name), patch.object(b.sys, 'platform', platform):
                self.assertEqual(b.renhdrum_platform(), wanted, platform)

    def test_fresh_portable_install_and_resume(self):
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        state = b.statefile.load(self.dest, b.STATE)
        self.assertEqual(state['game'], 'smg2v131')
        self.assertEqual(set(state['steps']), {'dkb_data','lift','compile','dkb_renhdrum','dkb_verify'})
        self.assertEqual((self.dest/'exefs/main').read_bytes(), (self.exefs/'main').read_bytes())
        self.assertTrue((self.dest/('galaxy' + b.EXE)).is_file())
        self.assertFalse((self.dest/'build.ninja').exists())
        self.calls.clear()
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(self.calls, [])
        self.assertEqual({e['step'] for e in events if e['type']=='step' and e['state']=='skipped'},
                         {'dkb_data','lift','compile','dkb_renhdrum','dkb_verify'})

    def test_update_reuses_installed_romfs_without_rescanning_sources(self):
        self.assertEqual(self.run_install()[0], 0)
        state = b.statefile.load(self.dest, b.STATE)
        record = state['steps']['dkb_data']
        record.pop('romfs_file_count', None)
        record.pop('romfs_index_schema', None)
        b.statefile.save(self.dest, state, b.STATE)
        self.options.exefs = self.options.romfs = None
        self.calls.clear()
        image = self.dest / 'romfs' / 'romfs.bin'
        original_sha256 = b.sha256

        def reject_full_image_hash(path):
            if Path(path) == image:
                raise AssertionError('ordinary update must not hash the full packed RomFS image')
            return original_sha256(path)

        with patch.object(b, 'inventory', side_effect=AssertionError('ordinary update must not inventory loose RomFS')), \
                patch.object(b, 'pack_manifest', wraps=b.pack_manifest) as parse, \
                patch.object(b, 'sha256', side_effect=reject_full_image_hash):
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        parse.assert_called_once()
        migrated = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']
        self.assertGreater(migrated['romfs_file_count'], 0)
        self.assertEqual(migrated['romfs_index_schema'], b.ROMFS_INDEX_SCHEMA)

        with patch.object(b, 'inventory', side_effect=AssertionError('ordinary update must not inventory loose RomFS')), \
                patch.object(b, 'pack_manifest', side_effect=AssertionError('migrated packed index must be cached')), \
                patch.object(b, 'sha256', side_effect=reject_full_image_hash):
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(self.calls, [])

    def test_cancel_before_compile_resumes_without_redoing_pack(self):
        def cancel(ctx, step, command):
            if step == 'compile':
                raise KeyboardInterrupt
        self.assertEqual(self.run_install(cancel)[0], 3)
        self.assertNotIn('compile', b.statefile.load(self.dest, b.STATE)['steps'])
        self.calls.clear()
        self.assertEqual(self.run_install()[0], 0)
        self.assertNotIn('dkb_data', [step for step, _ in self.calls])
        self.assertNotIn('lift', [step for step, _ in self.calls])

    def test_resume_recovers_sources_and_build_tools_from_state(self):
        self.assertEqual(self.run_install()[0], 0)
        self.options.exefs = self.options.romfs = self.options.package = None
        self.calls.clear()
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(self.calls, [])

    def test_moved_source_folders_fall_back_to_the_install_folders_copy(self):
        self.assertEqual(self.run_install()[0], 0)
        shutil.move(self.romfs, self.root / 'moved romfs')
        shutil.move(self.exefs, self.root / 'moved exefs')
        # An explicit folder that is missing is still an error.
        self.options.exefs, self.options.romfs = self.exefs, self.romfs
        code, events = self.run_install()
        self.assertEqual(code, 1)
        self.assertIn('dkb.need_folders', [e.get('id') for e in events if e['type'] == 'error'])
        # Nothing given and the recorded folders gone: the copy in the install folder is verified where it is.
        self.options.exefs = self.options.romfs = None
        self.calls.clear()
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(self.calls, [])
        self.assertEqual(b.statefile.load(self.dest, b.STATE)['sources']['romfs'], str(self.romfs.resolve()))
        # A forced Data step checks the packed image and fails on a changed one.
        with (self.dest / 'romfs' / 'romfs.bin').open('r+b') as image:
            image.write(b'\xff')
        self.options.verify = True
        code, events = self.run_install()
        self.assertEqual(code, 1)

    def test_moved_source_folders_reject_changed_installed_romfs_index(self):
        self.assertEqual(self.run_install()[0], 0)
        self.romfs.rename(self.root / 'moved romfs')
        self.exefs.rename(self.root / 'moved exefs')
        self.options.exefs = self.options.romfs = None
        original = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']

        # Change a file's name without touching the packed image or the index's recorded image checksum.
        index = self.dest / 'romfs' / 'index.json'
        original_index = index.read_bytes()
        manifest = json.loads(original_index)
        manifest['files'][0]['path'] = 'renamed-resource.bin'
        index.write_text(json.dumps(manifest), encoding='utf-8')
        self.calls.clear()
        for verify in (False, True):
            with self.subTest(verify=verify):
                self.options.verify = verify
                code, events = self.run_install()
                self.assertEqual(code, 1, events)
                error = next(e for e in events if e['type'] == 'error')
                self.assertEqual(error['id'], 'dkb.input_changed')
                self.assertEqual(error['params']['path'], str(index.resolve()))
                self.assertEqual(b.statefile.load(self.dest, b.STATE)['steps']['dkb_data'], original)
                self.assertEqual(self.calls, [])

        index.write_bytes(original_index)
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(self.calls, [])

    def test_moved_source_folders_need_a_recorded_romfs_index_hash(self):
        self.assertEqual(self.run_install()[0], 0)
        self.romfs.rename(self.root / 'moved romfs')
        self.options.exefs = self.options.romfs = None
        state = b.statefile.load(self.dest, b.STATE)
        state['steps']['dkb_data'].pop('index_sha256')
        b.statefile.save(self.dest, state, b.STATE)

        code, events = self.run_install()
        self.assertEqual(code, 1, events)
        error = next(e for e in events if e['type'] == 'error')
        self.assertEqual(error['id'], 'dkb.input_changed')
        self.assertEqual(error['params']['path'], str(self.dest.resolve() / 'romfs' / 'index.json'))

    def test_concurrent_setup_lock_and_release(self):
        self.temp.mkdir()
        first = b.lock_temp(self.temp)
        try:
            with self.assertRaises(b.InstallError) as error:
                b.lock_temp(self.temp)
            self.assertEqual(error.exception.id, 'dkb.busy')
        finally:
            first.close()
        b.lock_temp(self.temp).close()

    def test_failure_before_first_checkpoint_resumes_owned_empty_destination(self):
        with patch.object(b.shutil, 'disk_usage', return_value=SimpleNamespace(free=0)):
            self.assertEqual(self.run_install()[0], 1)
        self.assertFalse((self.dest/b.STATE).exists())
        self.assertEqual(self.run_install()[0], 0)

    def test_destination_lock_also_covers_different_workspaces(self):
        self.assertEqual(self.run_install()[0], 0)
        lock = b.lock_temp(self.dest)
        try:
            self.options.temp = self.temp.parent / 'different workspace'
            code, events = self.run_install()
            self.assertEqual(code, 1)
            self.assertEqual(next(e['id'] for e in events if e['type']=='error'), 'dkb.busy')
        finally:
            lock.close()

    def cancelled_workspace(self):
        def cancel(ctx, step, command):
            if step == 'compile':
                raise KeyboardInterrupt
        self.assertEqual(self.run_install(cancel)[0], 3)
        return next(self.temp.glob('dkb-*'))

    @unittest.skipUnless(SYMLINKS, NO_SYMLINKS)
    def test_owned_workspace_directory_redirects_rejected_before_writers(self):
        workspace = self.cancelled_workspace()
        outside = Path(self.work.name) / 'outside workspace'
        outside.mkdir()
        (outside/'keep.txt').write_text('untouched')
        for relative in ('gen', 'build', 'logs', 'data', 'data/romfs', 'build/obj/runtime'):
            with self.subTest(relative=relative):
                link = workspace/relative
                if link.exists():
                    shutil.rmtree(link)
                link.parent.mkdir(parents=True, exist_ok=True)
                link.symlink_to(outside, target_is_directory=True)
                self.calls.clear()
                try:
                    code, events = self.run_install()
                    self.assertEqual(code, 1, events)
                    self.assertEqual(next(e['id'] for e in events if e['type']=='error'), 'dkb.path_link')
                    self.assertEqual(self.calls, [], 'a writer started before rejecting the redirected workspace')
                    self.assertEqual({p.name for p in outside.iterdir()}, {'keep.txt'})
                    self.assertEqual((outside/'keep.txt').read_text(), 'untouched')
                finally:
                    link.unlink()

    @unittest.skipUnless(SYMLINKS, NO_SYMLINKS)
    def test_owned_workspace_leaf_and_owner_links_rejected_before_writers(self):
        workspace = self.cancelled_workspace()
        outside = Path(self.work.name) / 'outside-file.txt'
        outside.write_text('untouched')
        for relative in ('gen/main/main_0000.c', 'logs/compile.log', b.OWNER):
            with self.subTest(relative=relative):
                link = workspace/relative
                old = link.read_bytes() if link.exists() else None
                if link.exists():
                    link.unlink()
                link.parent.mkdir(parents=True, exist_ok=True)
                link.symlink_to(outside)
                self.calls.clear()
                try:
                    code, events = self.run_install()
                    self.assertEqual(code, 1, events)
                    self.assertEqual(next(e['id'] for e in events if e['type']=='error'), 'dkb.path_link')
                    self.assertEqual(self.calls, [])
                    self.assertEqual(outside.read_text(), 'untouched')
                finally:
                    link.unlink()
                    if old is not None:
                        link.write_bytes(old)

    @unittest.skipUnless(SYMLINKS, NO_SYMLINKS)
    def test_managed_destination_redirect_rejected_before_writers(self):
        self.cancelled_workspace()
        outside = Path(self.work.name) / 'outside-exefs'
        shutil.move(self.dest/'exefs', outside)
        (self.dest/'exefs').symlink_to(outside, target_is_directory=True)
        self.calls.clear()
        code, events = self.run_install()
        self.assertEqual(code, 1, events)
        self.assertEqual(next(e['id'] for e in events if e['type']=='error'), 'dkb.path_link')
        self.assertEqual(self.calls, [])

    @unittest.skipUnless(SYMLINKS, NO_SYMLINKS)
    def test_subprocess_writer_rechecks_workspace_before_opening_log_or_spawning(self):
        workspace = self.cancelled_workspace()
        outside = Path(self.work.name)/'outside-writer'
        outside.mkdir()
        (workspace/'build').symlink_to(outside, target_is_directory=True)
        ctx = SimpleNamespace(temp=workspace, dest=self.dest, layout=self.layout, reporter=Reporter(out=io.StringIO()))
        with patch.object(b.subprocess, 'Popen') as child:
            with self.assertRaises(b.InstallError) as error:
                b.run_tool(ctx, 'compile', [sys.executable, '-c', 'raise AssertionError()'])
            self.assertEqual(error.exception.id, 'dkb.path_link')
            child.assert_not_called()
        self.assertEqual(list(outside.iterdir()), [])

    def test_elevation_required_is_a_friendly_error(self):
        ctx = SimpleNamespace(temp=Path(self.work.name)/'elev', dest=self.dest, layout=self.layout, reporter=Reporter(out=io.StringIO()))
        ctx.temp.mkdir()
        denied = OSError(0, 'The requested operation requires elevation')
        denied.winerror = 740
        with patch.object(b.subprocess, 'Popen', side_effect=denied):
            with self.assertRaises(b.InstallError) as error:
                b.run_tool(ctx, 'compile', [str(Path('x')/'galaxy.exe'), '--selftest'])
        self.assertEqual((error.exception.id, error.exception.params), ('dkb.elevation_required', {'exe': 'galaxy.exe'}))

    def test_native_directory_junction_is_rejected_without_following_it(self):
        workspace = self.cancelled_workspace()
        outside = Path(self.work.name)/'outside-junction'
        outside.mkdir()
        (outside/'keep.txt').write_text('untouched')
        junction = workspace/'build'
        if os.name == 'nt':
            literal = lambda p: "'" + str(p).replace("'", "''") + "'"
            command = 'New-Item -ItemType Junction -Path ' + literal(junction) + ' -Target ' + literal(outside)
            subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', command],
                           check=True, capture_output=True)
            self.assertTrue(junction.is_junction())
        else:
            junction.symlink_to(outside, target_is_directory=True)
        self.calls.clear()
        try:
            code, events = self.run_install()
            self.assertEqual(code, 1, events)
            self.assertEqual(next(e['id'] for e in events if e['type']=='error'), 'dkb.path_link')
            self.assertEqual(self.calls, [])
            self.assertEqual({p.name for p in outside.iterdir()}, {'keep.txt'})
        finally:
            if os.name == 'nt':
                junction.rmdir()
            else:
                junction.unlink()

    def test_changed_source_invalidates_data_and_downstream(self):
        self.assertEqual(self.run_install()[0], 0)
        (self.romfs/'other.bin').write_bytes(b'a changed source')
        self.calls.clear()
        self.assertEqual(self.run_install()[0], 0)
        self.assertEqual([step for step, _ in self.calls], ['dkb_data','lift','compile','dkb_verify'])

    def test_source_mutation_during_pack_is_not_installed(self):
        def mutate(ctx, step, command):
            if step == 'dkb_data':
                (self.romfs/'other.bin').write_bytes(b'changed after preflight')
        code, events = self.run_install(mutate)
        self.assertEqual(code, 1)
        self.assertEqual(next(e['id'] for e in events if e['type']=='error'), 'dkb.input_changed')
        self.assertFalse((self.dest/'romfs/romfs.bin').exists())

    def test_corrupt_installed_pack_is_repaired_with_verify(self):
        self.assertEqual(self.run_install()[0], 0)
        image = self.dest/'romfs/romfs.bin'
        with image.open('r+b') as f:
            f.write(b'bad')
        self.options.verify = True
        self.calls.clear()
        self.assertEqual(self.run_install()[0], 0)
        self.assertIn('dkb_data', [step for step, _ in self.calls])
        b.pack_manifest(self.dest/'romfs')

    def test_profile_survives_rebuild(self):
        self.assertEqual(self.run_install()[0], 0)
        (self.dest/'profile').mkdir()
        (self.dest/'profile/save.bin').write_bytes(b'synthetic user save')
        (self.root/'runtime/romfs.c').write_text('// changed synthetic runtime')
        self.assertEqual(self.run_install()[0], 0)
        self.assertEqual((self.dest/'profile/save.bin').read_bytes(), b'synthetic user save')

    def test_base_install_removes_generated_code_and_objects(self):
        self.assertEqual(self.run_install()[0], 0)
        workspace = next(self.temp.glob('dkb-*'))
        self.assertFalse((workspace/'gen').exists() or (workspace/'build').exists())

    def test_already_packed_input_is_verified_and_copied(self):
        packed = self.root / 'packed input'
        subprocess.run([sys.executable, str(ROOT/'tools/dkb_pack_romfs.py'), '--dir', str(self.romfs),
                        '--out', str(packed)], check=True, capture_output=True)
        self.options.romfs = packed
        self.assertEqual(self.run_install()[0], 0)
        self.assertEqual(b.sha256(packed/'romfs.bin'), b.sha256(self.dest/'romfs/romfs.bin'))
        self.assertNotIn('dkb_data', [step for step, _ in self.calls])

    def test_incomplete_romfs_folder_is_refused_and_extra_files_only_warn(self):
        # The synthetic folder holds 2 files; the version file says how many a complete RomFS has (#632).
        path = self.root / 'tools/data/expected-smg2v131.json'
        expected = json.loads(path.read_text())
        path.write_text(json.dumps({**expected, 'romfs_file_count': 3, 'display_version': '1.0.0'}))
        code, events = self.run_install()
        error = next(e for e in events if e['type'] == 'error')
        self.assertEqual((code, error['id'], error['params']['count'], error['params']['expected']), (1, 'dkb.romfs_incomplete', 2, 3))
        path.write_text(json.dumps({**expected, 'romfs_file_count': 1}))
        code, events = self.run_install()
        self.assertEqual(code, 0)
        self.assertIn('warn.dkb_romfs_extra', [e['id'] for e in events if e['type'] == 'warning'])

    def test_romfs_in_place_packs_nothing_and_switches_back(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        self.assertFalse((self.dest/'romfs/romfs.bin').exists())
        self.assertNotIn('dkb_data', [step for step, _ in self.calls])
        index = json.loads((self.dest/'romfs/index.json').read_text(encoding='utf-8'))
        self.assertEqual(index['loose'], str(self.romfs.resolve()))
        self.assertEqual([e['path'] for e in index['files']], ['folder/café.bin', 'other.bin'])
        self.assertIn(f'romfs_dir = {self.romfs.resolve()}', (self.dest/'galaxy.ini').read_text(encoding='utf-8'))
        # The setup's RomFS tools read the loose folder through the same index (tools/romfs_index.py open_image).
        sys.path.insert(0, str(ROOT/'tools'))
        try:
            import romfs_index
        finally:
            sys.path.pop(0)
        with romfs_index.open_image(self.dest/'romfs', index) as image:
            for e in index['files']:
                image.seek(e['offset'])
                self.assertEqual(image.read(e['size']), (self.romfs/e['path']).read_bytes())
        # A resume without folders keeps reading in place; giving the folder again without the option packs it.
        self.calls.clear()
        self.options.romfs_in_place, self.options.romfs, self.options.exefs = False, None, None
        self.assertEqual(self.run_install()[0], 0)
        self.assertEqual(self.calls, [])
        self.options.romfs, self.options.exefs = self.romfs, self.exefs
        self.assertEqual(self.run_install()[0], 0)
        self.assertTrue((self.dest/'romfs/romfs.bin').is_file())
        self.assertNotIn('romfs_dir =', (self.dest/'galaxy.ini').read_text(encoding='utf-8'))

    def test_ordinary_update_reuses_in_place_romfs_without_rescanning_sources(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        record = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']
        self.assertEqual(record['romfs_file_count'], 2)
        self.assertEqual(record['romfs_index_schema'], b.ROMFS_INDEX_SCHEMA)
        self.assertEqual(record['sha256'],
                         json.loads((self.dest/'romfs'/'index.json').read_text(encoding='utf-8'))['romfs_sha256'])

        self.options.exefs = self.options.romfs = None
        self.calls.clear()
        for enabled in (True, False):
            self.options.romfs_in_place = enabled
            with patch.object(b, 'inventory', side_effect=AssertionError('ordinary in-place update must not hash loose RomFS')), \
                    patch.object(b, 'load_loose_manifest', wraps=b.load_loose_manifest) as parse:
                code, events = self.run_install()
            self.assertEqual(code, 0, events)
            parse.assert_called_once()
            self.assertEqual(self.calls, [])
            self.assertFalse((self.dest/'romfs'/'romfs.bin').exists())

    def test_loose_checkpoint_checks_each_parent_directory_once(self):
        # Two files under the same nested folder must share one directory-link check.
        (self.romfs / 'folder' / 'second.bin').write_bytes(b'another nested resource')
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        record = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']

        with patch.object(b, 'linked', wraps=b.linked) as link_check:
            checkpoint = b.loose_checkpoint_current(self.dest / 'romfs', self.romfs, record)

        self.assertIsNotNone(checkpoint)
        checked = [Path(call.args[0]) for call in link_check.call_args_list]
        self.assertEqual(checked.count(self.romfs / 'folder'), 1)
        self.assertEqual(checked.count(self.romfs / 'folder' / 'café.bin'), 1)
        self.assertEqual(checked.count(self.romfs / 'folder' / 'second.bin'), 1)
        self.assertEqual(checked.count(self.romfs / 'other.bin'), 1)

    def test_release_update_reuses_packed_romfs_checkpoint_without_full_hash(self):
        self.assertEqual(self.run_install()[0], 0)
        self.layout = b.replace(self.layout, release='test-update')
        self.options.exefs = self.options.romfs = None
        self.calls.clear()
        data_runs, data_spy = self.track_data_runs()
        image = self.dest / 'romfs' / 'romfs.bin'
        original_sha256 = b.sha256

        def reject_full_image_hash(path):
            if Path(path) == image:
                raise AssertionError('release update must not hash the full packed RomFS image')
            return original_sha256(path)

        with patch.object(b, 'inventory', side_effect=AssertionError('packed checkpoint update must not inventory loose RomFS')), \
                patch.object(b, 'pack_manifest', side_effect=AssertionError('packed checkpoint update must not re-parse the image')), \
                patch.object(b, 'sha256', side_effect=reject_full_image_hash), data_spy:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(data_runs, [])

    def test_release_update_reuses_in_place_checkpoint_after_file_stats(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        self.layout = b.replace(self.layout, release='test-update')
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False
        self.calls.clear()
        data_runs, data_spy = self.track_data_runs()

        with patch.object(b, 'inventory', side_effect=AssertionError('release update must not hash loose RomFS')), \
                patch.object(b, 'load_loose_manifest', wraps=b.load_loose_manifest) as parse, data_spy:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        parse.assert_called_once()
        self.assertEqual(data_runs, [])

    def test_release_update_rebuilds_in_place_checkpoint_when_installed_exefs_is_invalid(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        self.layout = b.replace(self.layout, release='test-update')
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False

        installed_main = self.dest / 'exefs' / 'main'
        installed_main.write_bytes(b'damaged installed ExeFS')
        # Same size, so only a full inventory notices it: without the preflight's ExeFS check, Data.run would take this
        # in a re-inventory after Lift and the overlays were planned with the old key, and the next run would rebuild them.
        (self.romfs / 'other.bin').write_bytes(b'X' * 251)
        self.calls.clear()
        data_runs, data_spy = self.track_data_runs()
        with data_spy, patch.object(b, 'inventory', wraps=b.inventory) as scan:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        scan.assert_called_once()
        self.assertEqual(data_runs, ['dkb_data'])
        self.assertEqual(installed_main.read_bytes(), (self.exefs / 'main').read_bytes())

        # The preflight computed the Data key before planning dependent steps; a plain rerun must stay current.
        self.calls.clear()
        data_runs, data_spy = self.track_data_runs()
        with data_spy, patch.object(
                b, 'inventory', side_effect=AssertionError('the repaired in-place checkpoint must be reusable')):
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(data_runs, [])
        self.assertEqual(self.calls, [])

    def test_in_place_checkpoint_revalidates_when_a_file_is_resized_or_missing(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False

        (self.romfs / 'other.bin').write_bytes(b'resized file')
        self.calls.clear()
        data_runs, data_spy = self.track_data_runs()
        with data_spy, patch.object(b, 'inventory', wraps=b.inventory) as scan:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        scan.assert_called_once()
        self.assertEqual(data_runs, ['dkb_data'])
        index = self.dest / 'romfs' / 'index.json'
        manifest = json.loads(index.read_text(encoding='utf-8'))
        resized = next(entry for entry in manifest['files'] if entry['path'] == 'other.bin')
        self.assertEqual(resized['size'], len(b'resized file'))

        (self.romfs / 'folder' / 'café.bin').unlink()
        self.calls.clear()
        data_runs, data_spy = self.track_data_runs()
        with data_spy, patch.object(b, 'inventory', wraps=b.inventory) as scan:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        scan.assert_called_once()
        self.assertEqual(data_runs, ['dkb_data'])
        manifest = json.loads(index.read_text(encoding='utf-8'))
        self.assertNotIn('folder/café.bin', [entry['path'] for entry in manifest['files']])

    def test_packer_change_invalidates_cached_in_place_data_key(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        old_record = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False
        packer = self.root / 'tools' / 'dkb_pack_romfs.py'
        packer.write_text(packer.read_text(encoding='utf-8') + '\n# simulated packer fix\n')
        self.calls.clear()
        data_runs, data_spy = self.track_data_runs()

        with data_spy, patch.object(b, 'inventory', wraps=b.inventory) as scan:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        scan.assert_called_once()
        self.assertEqual(data_runs, ['dkb_data'])
        new_record = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']
        self.assertNotEqual(new_record['romfs_data_format'], old_record['romfs_data_format'])

    def test_release_update_reuses_cached_in_place_data_when_installer_pipeline_changes(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        old_record = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False
        self.layout = b.replace(self.layout, release='test-update')

        # Simulate a release that changes bananza.py while keeping the Data output format and packer unchanged.
        original_sha256 = b.sha256
        changed_file = Path(b.__file__).resolve()

        def changed_pipeline_hash(path):
            if Path(path).resolve() == changed_file:
                return 'f' * 64
            return original_sha256(path)

        self.assertNotEqual(changed_pipeline_hash(changed_file), original_sha256(changed_file))
        data_runs, data_spy = self.track_data_runs()
        with (
            patch.object(b, 'sha256', side_effect=changed_pipeline_hash),
            patch.object(b, 'inventory', side_effect=AssertionError(
                'release update with a valid in-place checkpoint must not inventory loose RomFS')),
            data_spy
        ):
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(data_runs, [])
        new_record = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']
        self.assertEqual(new_record['romfs_data_format'], old_record['romfs_data_format'])
        self.assertEqual(new_record['key'], old_record['key'])
        self.assertEqual(b.statefile.load(self.dest, b.STATE)['release'], 'test-update')

    def test_in_place_update_keeps_snapshot_until_sources_are_reselected(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        index = self.dest / 'romfs' / 'index.json'
        original_index_hash = b.sha256(index)
        (self.romfs / 'other.bin').write_bytes(b'X' * 251)  # same size: metadata-only checks do not detect content edits
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False
        self.calls.clear()

        with patch.object(b, 'inventory', side_effect=AssertionError('ordinary in-place update must keep the saved snapshot')):
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(self.calls, [])
        self.assertEqual(b.sha256(index), original_index_hash)

        self.options.exefs, self.options.romfs = self.exefs, self.romfs
        self.options.romfs_in_place = True
        with patch.object(b, 'inventory', wraps=b.inventory) as scan:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        scan.assert_called_once()
        manifest = json.loads(index.read_text(encoding='utf-8'))
        changed = next(entry for entry in manifest['files'] if entry['path'] == 'other.bin')
        self.assertEqual(changed['sha256'], b.sha256(self.romfs / 'other.bin'))

    def test_existing_in_place_install_migrates_cached_metadata_once(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        state = b.statefile.load(self.dest, b.STATE)
        record = state['steps']['dkb_data']
        record.pop('sha256', None)
        record.pop('romfs_file_count', None)
        record.pop('romfs_index_schema', None)
        b.statefile.save(self.dest, state, b.STATE)
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False
        self.calls.clear()

        with patch.object(b, 'inventory', side_effect=AssertionError('migration must not scan loose files')), \
                patch.object(b, 'load_loose_manifest', wraps=b.load_loose_manifest) as parse:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        parse.assert_called_once()
        migrated = b.statefile.load(self.dest, b.STATE)['steps']['dkb_data']
        self.assertEqual(migrated['romfs_file_count'], 2)
        self.assertEqual(migrated['romfs_index_schema'], b.ROMFS_INDEX_SCHEMA)
        self.assertTrue(migrated['sha256'])

        data_runs, data_spy = self.track_data_runs()
        with patch.object(b, 'inventory', side_effect=AssertionError('ordinary in-place update must not inventory loose files')), \
                patch.object(b, 'load_loose_manifest', wraps=b.load_loose_manifest) as parse, data_spy:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        parse.assert_called_once()  # Each update reads the index to stat entries; metadata migration is already complete.
        self.assertEqual(data_runs, [])

    def test_verify_hashes_in_place_romfs_source(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        (self.romfs / 'other.bin').write_bytes(b'changed before verify')
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False
        self.options.verify = True
        self.calls.clear()

        with patch.object(b, 'inventory', wraps=b.inventory) as scan:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        scan.assert_called_once()
        manifest = json.loads((self.dest/'romfs'/'index.json').read_text(encoding='utf-8'))
        entry = next(item for item in manifest['files'] if item['path'] == 'other.bin')
        self.assertEqual(entry['sha256'], b.sha256(self.romfs / 'other.bin'))

    def test_in_place_checkpoint_invalidated_after_preflight_rebuilds_safely(self):
        self.options.romfs_in_place = True
        self.assertEqual(self.run_install()[0], 0)
        self.options.exefs = self.options.romfs = None
        self.options.romfs_in_place = False
        original_current = b.Data.current

        def stale_current(step, ctx, record):
            if 'loose' in record:
                return False
            return original_current(step, ctx, record)

        with patch.object(b.Data, 'current', stale_current), patch.object(b, 'inventory', wraps=b.inventory) as scan:
            code, events = self.run_install()
        self.assertEqual(code, 0, events)
        scan.assert_called_once()

    def test_romfs_in_place_refuses_a_packed_folder(self):
        packed = self.root / 'packed input'
        subprocess.run([sys.executable, str(ROOT/'tools/dkb_pack_romfs.py'), '--dir', str(self.romfs),
                        '--out', str(packed)], check=True, capture_output=True)
        self.options.romfs, self.options.romfs_in_place = packed, True
        code, events = self.run_install()
        self.assertEqual(code, 1)
        self.assertIn('dkb.in_place_folder', [e.get('id') for e in events if e['type'] == 'error'])
        self.assertFalse(self.dest.exists() and any(self.dest.iterdir()))

    def test_packed_input_corruption_and_traversal_are_rejected(self):
        packed = self.root / 'packed input'
        subprocess.run([sys.executable, str(ROOT/'tools/dkb_pack_romfs.py'), '--dir', str(self.romfs),
                        '--out', str(packed)], check=True, capture_output=True)
        self.options.romfs = packed
        original = (packed/'index.json').read_text()
        m = json.loads(original)
        m['files'][0]['path'] = '../outside'
        (packed/'index.json').write_text(json.dumps(m))
        self.assertEqual(self.run_install()[0], 1)
        self.assertFalse(self.dest.exists())
        (packed/'index.json').write_text(original)
        (packed/'romfs.bin').write_bytes(b'corrupt')
        self.assertEqual(self.run_install()[0], 1)
        self.assertFalse(self.temp.exists())

    def test_negative_first_packed_offset_is_rejected_before_writes(self):
        packed = self.root / 'packed input'
        subprocess.run([sys.executable, str(ROOT/'tools/dkb_pack_romfs.py'), '--dir', str(self.romfs),
                        '--out', str(packed)], check=True, capture_output=True)
        manifest = json.loads((packed/'index.json').read_text())
        manifest['files'][0]['offset'] = -1
        (packed/'index.json').write_text(json.dumps(manifest))
        self.options.romfs = packed
        self.assertEqual(self.run_install()[0], 1)
        self.assertFalse(self.dest.exists())
        self.assertFalse(self.temp.exists())

    def loose_pack(self, folder):
        out = Path(self.work.name) / 'reference pack'
        shutil.rmtree(out, ignore_errors=True)
        subprocess.run([sys.executable, str(ROOT/'tools/dkb_pack_romfs.py'), '--dir', str(folder), '--out', str(out)],
                       check=True, capture_output=True)
        return out

    def test_launcher_done_marker_is_written_last_and_removed_at_the_start(self):
        self.options.prepare = True
        marker = self.dest / b.PREPARE_DONE
        code, lines = self.run_install()
        self.assertEqual(code, 0, lines)
        self.assertEqual(marker.read_text(encoding='utf-8'), 'test\n')
        self.assertTrue(lines[-1].startswith('progress 1.000 '), lines)
        # A run that stops part way leaves no marker, and says why on a plain last line.
        (self.dest / ('galaxy' + b.EXE)).unlink()
        def stop(ctx, step, command):
            if step == 'compile':
                raise b.InstallError('dkb.space', path=str(ctx.dest), need=40, free=3)
        code, lines = self.run_install(fail=stop)
        self.assertEqual(code, 1)
        self.assertFalse(marker.exists())
        self.assertFalse(lines[-1].startswith(('progress', 'wrong-input')), lines)
        # Outside the launcher no marker is made.
        self.options.prepare = False
        self.assertEqual(self.run_install()[0], 0)
        self.assertFalse(marker.exists())


    def test_launcher_recovers_when_done_marker_write_fails(self):
        self.options.prepare = True
        marker = self.dest / b.PREPARE_DONE
        marker_tmp = marker.with_name(marker.name + '.tmp')
        original_write_text = Path.write_text

        def fail_marker_write(path, data, *args, **kwargs):
            if path.resolve() == marker_tmp.resolve():
                # Model a disk-full/flush failure after the temporary marker was created and partially written.
                original_write_text(path, data[:max(1, len(data) // 2)], *args, **kwargs)
                raise OSError('simulated PREPARE_DONE write failure')
            return original_write_text(path, data, *args, **kwargs)

        # The build and its install state finish, but RecompLauncher must not see a done marker.
        with patch.object(Path, 'write_text', new=fail_marker_write):
            code, lines = self.run_install()
        self.assertEqual(code, 1, lines)
        self.assertIn('simulated PREPARE_DONE write failure', '\n'.join(lines))
        self.assertFalse(marker.exists())
        self.assertFalse(marker_tmp.exists())
        self.assertTrue((self.dest / ('galaxy' + b.EXE)).is_file())
        state = b.statefile.load(self.dest, b.STATE)
        self.assertEqual(state['release'], self.layout.release)

        # A later run must resume the completed install, write the marker, and report success.
        self.calls.clear()
        code, lines = self.run_install()
        self.assertEqual(code, 0, lines)
        self.assertEqual(marker.read_text(encoding='utf-8'), self.layout.release + '\n')
        self.assertFalse(marker_tmp.exists())
        self.assertTrue(lines[-1].startswith('progress 1.000 '), lines)
        self.assertEqual(self.calls, [])

    def test_launcher_recovers_when_done_marker_publish_fails(self):
        self.options.prepare = True
        marker = self.dest / b.PREPARE_DONE
        marker_tmp = marker.with_name(marker.name + '.tmp')
        original_replace = b.os.replace

        def fail_marker_replace(source, target, *args, **kwargs):
            if Path(target).resolve() == marker.resolve():
                self.assertEqual(Path(source).read_text(encoding='utf-8'), self.layout.release + '\n')
                raise OSError('simulated PREPARE_DONE publish failure')
            return original_replace(source, target, *args, **kwargs)

        # A complete temporary file is not enough: only the atomic replace publishes the launcher's marker.
        with patch.object(b.os, 'replace', new=fail_marker_replace):
            code, lines = self.run_install()
        self.assertEqual(code, 1, lines)
        self.assertIn('simulated PREPARE_DONE publish failure', '\n'.join(lines))
        self.assertFalse(marker.exists())
        self.assertFalse(marker_tmp.exists())

        self.calls.clear()
        code, lines = self.run_install()
        self.assertEqual(code, 0, lines)
        self.assertEqual(marker.read_text(encoding='utf-8'), self.layout.release + '\n')
        self.assertFalse(marker_tmp.exists())
        self.assertTrue(lines[-1].startswith('progress 1.000 '), lines)
        self.assertEqual(self.calls, [])

    def test_launcher_done_marker_goes_when_a_rerun_stops_on_a_wrong_input(self):
        # The launcher runs the step again with a game folder that is gone: the run stops in preflight, and the old
        # marker must not tell the launcher the game is set up.
        self.options.prepare = True
        marker = self.dest / b.PREPARE_DONE
        self.assertEqual(self.run_install()[0], 0)
        self.assertTrue(marker.is_file())
        self.layout = b.replace(self.layout, release='test-next')
        self.options.exefs = self.options.romfs.with_name('gone')
        self.options.romfs = self.options.romfs.with_name('gone too')
        code, lines = self.run_install()
        self.assertEqual(code, 1)
        self.assertFalse(marker.exists())
        self.assertTrue(any(line.startswith('wrong-input game ') for line in lines), lines)
        self.assertEqual(lines[-1], render(load_catalog(), 'dkb.need_folders'))
        # The same for a state file the run cannot read
        marker.write_text('test\n', encoding='utf-8')
        (self.dest / b.STATE).write_text('{', encoding='utf-8')
        self.assertEqual(self.run_install()[0], 1)
        self.assertFalse(marker.exists())

    def stale_tools(self):
        """The receipt of a finished install, with tool paths of a release folder that was deleted since."""
        self.assertEqual(self.run_install()[0], 0)
        state = b.statefile.load(self.dest, b.STATE)
        gone = Path(self.work.name) / 'deleted release'
        state['build_tools'] = {'toolchain': str(gone / 'llvm'), 'deps': str(gone / 'runtime/deps'),
                                'ninja': str(gone / 'bin' / ('ninja' + b.EXE)), 'dll_dir': str(gone / 'bin')}
        b.statefile.save(self.dest, state, b.STATE)
        self.calls.clear()
        self.options.exefs = self.options.romfs = None

    def test_tool_paths_of_a_deleted_release_are_not_reused(self):
        self.stale_tools()
        self.options.package = None
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(b.statefile.load(self.dest, b.STATE)['build_tools']['ninja'], str(self.layout.ninja.resolve()))

    def test_a_release_uses_its_own_tools_over_recorded_ones(self):
        self.stale_tools()
        other = Path(self.work.name) / 'older release'
        shutil.copytree(self.root / 'bin', other / 'bin')
        state = b.statefile.load(self.dest, b.STATE)
        state['build_tools']['ninja'] = str(other / 'bin' / ('ninja' + b.EXE))
        b.statefile.save(self.dest, state, b.STATE)
        self.options.package = None
        self.layout = b.replace(self.layout, dev=False)
        code, events = self.run_install()
        self.assertEqual(code, 0, events)
        self.assertEqual(b.statefile.load(self.dest, b.STATE)['build_tools']['ninja'], str(self.layout.ninja.resolve()))

    def test_linked_source_is_rejected_before_writes(self):
        actual = b.linked
        with patch.object(b, 'linked', side_effect=lambda p: p == self.exefs/'main' or actual(p)):
            self.assertEqual(self.run_install()[0], 1)
        self.assertFalse(self.dest.exists())
        self.assertFalse(self.temp.exists())

    def test_bananza_form_and_catalog(self):
        form = Form(exefs=str(self.exefs), romfs=str(self.romfs), dest=str(self.dest))
        self.assertEqual(form.problems(), [])
        command = form.command(sys.executable, tools={'jobs':2})
        self.assertIn('--exefs', command)
        self.assertNotIn('--update', command)
        self.assertIn('galaxy.exe' if os.name=='nt' else 'galaxy', Catalog('en')('ui.done_text', dest='here'))

    def test_native_gui_finish_fixtures_cover_all_real_steps(self):
        from installer.gui import SAMPLE_OK, SAMPLE_RUN
        from installer.guilogic import Model, STEP_ORDER, DONE
        model = Model()
        for event in SAMPLE_OK:
            model.apply(event)
        model.finish(0)
        self.assertEqual(tuple(model.steps), STEP_ORDER)
        self.assertEqual(set(model.states.values()), {DONE})
        self.assertEqual(model.dest, 'Z:/selftest/Galaxy')
        cancelled = Model()
        for event in SAMPLE_RUN[:3]:
            cancelled.apply(event)
        cancelled.finish(3)
        self.assertEqual(tuple(cancelled.steps), STEP_ORDER)
        self.assertEqual(cancelled.dest, 'Z:/selftest/Galaxy')

    def test_python312_cli_does_not_import_container_extractor(self):
        code = "import installer.cli,installer.bananza,sys; assert 'extract' not in sys.modules"
        result = subprocess.run([sys.executable, '-c', code], cwd=ROOT, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_dest_only_resume_uses_bananza_dispatch_on_python312(self):
        self.assertEqual(self.run_install()[0], 0)
        result = subprocess.run([sys.executable, '-m', 'installer', '--dest', str(self.dest)],
                                cwd=ROOT, capture_output=True, text=True)
        # This checkout's pinned real hashes reject the synthetic fixture, after selecting the correct pipeline.
        self.assertEqual(result.returncode, 1, result.stderr)
        events = [json.loads(line) for line in result.stdout.splitlines()]
        self.assertEqual(next(e['id'] for e in events if e['type']=='error'), 'dkb.exefs_invalid')

    def test_catalogs_cover_same_messages_and_placeholders(self):
        import re
        english, russian = Catalog('en').english, Catalog('ru').texts
        self.assertEqual(set(english), set(russian))
        for key in english:
            self.assertEqual(sorted(re.findall(r'\{\w+\}', english[key])),
                             sorted(re.findall(r'\{\w+\}', russian[key])), key)


class ModZipTest(unittest.TestCase):
    def unpack(self, dest):
        warnings = []
        rep = Reporter(out=io.StringIO())
        rep.warning = lambda id, **params: warnings.append((id, params))
        b.unpack_mod_zips(dest, rep)
        return warnings

    def make(self, dest, name, files):
        import zipfile
        (dest / 'mods').mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(dest / 'mods' / name, 'w') as zf:
            for path, data in files.items():
                zf.writestr(path, data)

    def test_layouts_and_move(self):
        with tempfile.TemporaryDirectory() as d:
            dest = Path(d)
            self.make(dest, 'Foo.zip', {'Foo/romfs/a.bin': 'a'})
            self.make(dest, 'Flat.ZIP', {'romfs/b.bin': 'b', 'mod.toml': ''})
            self.make(dest, 'Atmo.zip', {'atmosphere/contents/0100/romfs/c.bin': 'c'})
            self.assertEqual(self.unpack(dest), [])
            mods = dest / 'mods'
            self.assertEqual((mods / 'Foo' / 'romfs' / 'a.bin').read_text(), 'a')
            self.assertEqual((mods / 'Flat' / 'romfs' / 'b.bin').read_text(), 'b')
            self.assertTrue((mods / 'Atmo' / 'atmosphere' / 'contents' / '0100' / 'romfs' / 'c.bin').is_file())
            for n in ('Foo.zip', 'Flat.ZIP', 'Atmo.zip'):
                self.assertTrue((mods / '.zips' / n).is_file())
                self.assertFalse((mods / n).exists())

    def test_zip_slip_refused(self):
        for bad in ('../evil.bin', '/abs.bin', 'C:/x.bin', 'a/../../evil.bin'):
            with tempfile.TemporaryDirectory() as d:
                dest = Path(d)
                self.make(dest, 'Bad.zip', {'ok.bin': 'x', bad: 'y'})
                self.assertEqual([w[0] for w in self.unpack(dest)], ['warn.dkb_mod_zip_refused'])
                self.assertEqual(sorted(p.name for p in (dest / 'mods').iterdir()), ['Bad.zip'])
                self.assertFalse((dest / 'evil.bin').exists())

    def test_existing_folder_skipped(self):
        with tempfile.TemporaryDirectory() as d:
            dest = Path(d)
            (dest / 'mods' / 'Foo').mkdir(parents=True)
            self.make(dest, 'Foo.zip', {'romfs/a.bin': 'a'})
            self.assertEqual([w[0] for w in self.unpack(dest)], ['warn.dkb_mod_zip_exists'])
            self.assertTrue((dest / 'mods' / 'Foo.zip').is_file())
            self.assertFalse((dest / 'mods' / 'Foo' / 'romfs').exists())


if __name__ == '__main__':
    unittest.main()
