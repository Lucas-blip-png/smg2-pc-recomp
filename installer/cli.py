"""Command line: python -m installer --source DIR --dest DIR [--package DIR] (a folder holding exefs/ and romfs/ of
              Super Mario Galaxy 2 1.3.1)
              or python -m installer --exefs DIR --romfs DIR --dest DIR [--package DIR]

A first install needs the game files. On a folder with galaxy-install.json (resume after a cancel or failure, or update
with a newer release) only --dest is needed: --lang defaults to the recorded language, and the game files are needed
only when the extraction has to run again. Prints JSON events on stdout (events.py), or with --prepare the `progress`
lines RecompLauncher reads. Exit code: 0 done, 1 failed, 2 bad command line, 3 cancelled (Ctrl+C or Ctrl+Break).
"""
import argparse
import sys
from pathlib import Path

from . import layout as layouts
from . import update
from .events import Reporter, ensure_utf8_stdio, load_catalog, render


class Parser(argparse.ArgumentParser):
    prepare = False   # --prepare is on the command line: RecompLauncher reads plain lines, not JSON events

    def error(self, message, wrong_input=None):
        if self.prepare:
            # The launcher shows the last lines a failed step printed: the reason goes out as a plain line, after
            # `wrong-input <id> <reason>` when it is about one of the files the player picked
            text = ' '.join(render(load_catalog(), 'cli.usage', {'detail': message}).split())
            if wrong_input:
                print(f'wrong-input {wrong_input} {text}')
            print(text, flush=True)
        else:
            Reporter().error('cli.usage', {'detail': message})
        sys.exit(2)


def child_dir(folder, name):
    """folder/name as a folder, whatever the case of its name (dump tools write exefs, ExeFS or EXEFS)."""
    for p in folder.iterdir():
        if p.is_dir() and p.name.lower() == name:
            return p
    return None


def source_inputs(source):
    """--source as (exefs, romfs): a folder that holds exefs/ and romfs/ (RecompLauncher hands over the player's copy
    as one path). None when it is not one."""
    if not source.is_dir():
        return None
    exefs, romfs = child_dir(source, 'exefs'), child_dir(source, 'romfs')
    return None if exefs is None or romfs is None else (exefs, romfs)


def forget_prepared(argv):
    """A --prepare run removes RecompLauncher's prepare.done marker (installer/bananza.py PREPARE_DONE) before it reads
    the rest of the command line: a run refused here, by argparse or by Parser.error, must not leave the marker of an
    older build, or the launcher counts the game as set up and Play starts that build. --dest is read by hand because
    the full parse can be what fails; like argparse, the last one counts. bananza.main removes the marker again and
    reports it when that fails."""
    dest = None
    for i, arg in enumerate(argv):
        if arg == '--dest' and i + 1 < len(argv):
            dest = argv[i + 1]
        elif arg.startswith('--dest='):
            dest = arg[len('--dest='):]
    if dest:
        from .bananza import PREPARE_DONE
        try:
            (Path(dest) / PREPARE_DONE).unlink(missing_ok=True)
        except OSError:
            pass


def main(argv=None):
    ensure_utf8_stdio()
    # No abbreviated options: forget_prepared and the --prepare check below read the command line by the full names,
    # so `--des X` or `--prep` is refused instead of running as --dest or --prepare with the old marker left in place
    ap = Parser(prog='python -m installer', description=__doc__.splitlines()[0], allow_abbrev=False)
    ap.prepare = '--prepare' in (sys.argv[1:] if argv is None else argv)
    if ap.prepare:
        forget_prepared(sys.argv[1:] if argv is None else list(argv))
    ap.add_argument('--lang', help='game language, a Switch language code (en-US, en-GB, ja, de, ru, ...)')
    ap.add_argument('--dest', type=Path, required=True, help='install folder')
    ap.add_argument('--root', type=Path, help='release folder or repository (default: the folder above installer/)')
    ap.add_argument('--temp', type=Path, help='temp folder (default: temp/ of the release on Windows, .setup-temp in '
                                              'the install folder on Linux, build/install-temp in a repository)')
    ap.add_argument('--verify', action='store_true', help='hash every kept file, also those this release made')
    ap.add_argument('--clean', action='store_true',
                    help='delete the kept build files (generated C, objects, logs) of the install in --dest')
    ap.add_argument('--uninstall', action='store_true',
                    help='remove the install in --dest and its build files; keeps profile/ and galaxy.ini')
    ap.add_argument('--delete-saves', action='store_true', help='with --uninstall: also delete profile/ and galaxy.ini')
    ap.add_argument('--exefs', type=Path, help='Super Mario Galaxy 2 1.3.1 ExeFS folder')
    ap.add_argument('--romfs', type=Path, help='RomFS folder (loose files, or a packed romfs.bin/index.json folder)')
    ap.add_argument('--romfs-in-place', action='store_true',
                    help='the game reads the --romfs folder where it is instead of a packed copy in the install; '
                         'the folder must stay there (romfs_dir in galaxy.ini)')
    ap.add_argument('--source', type=Path,
                    help='a folder containing exefs/ and romfs/ (replaces --exefs and --romfs)')
    ap.add_argument('--prepare', action='store_true',
                    help='for RecompLauncher (recomplauncher.json): print "progress <0..1> <text>" lines instead of '
                         'JSON events')
    ap.add_argument('--package', type=Path, help='tool package with llvm/, runtime/deps/ and bin/')
    ap.add_argument('--toolchain', type=Path, help='LLVM toolchain directory')
    ap.add_argument('--deps', type=Path, help='build dependency directory with include/ and lib/')
    ap.add_argument('--ninja', type=Path, help='Ninja executable')
    ap.add_argument('--dll-dir', type=Path, help='runtime DLL directory (Windows)')
    ap.add_argument('--renhdrum', choices=('on', 'off'),
                    help='off: do not fetch RenHDrum (its library, installer/renhdrum.py) and leave files already next '
                         'to the game alone; on (the default): fetch it. A later setup keeps the choice')
    ap.add_argument('--add-mod', type=Path, action='append',
                    help='copy a mod .zip into <dest>/mods/ and unpack it (repeatable); nothing is rebuilt')
    ap.add_argument('--jobs', type=int, default=6, help='worker limit (default 6)')
    ap.add_argument('--no-update-check', action='store_true',
                    help='do not ask GitHub for a newer release (also GALAXY_NO_UPDATE_CHECK=1)')
    args = ap.parse_args(argv)
    if args.source:
        if args.exefs or args.romfs:
            ap.error('--source replaces --exefs and --romfs')
        found = source_inputs(args.source)
        if found is None:
            ap.error(f'--source {args.source}: not a folder with exefs/ and romfs/ in it', wrong_input='game')
        args.exefs, args.romfs = found

    if args.delete_saves and not args.uninstall:
        ap.error('--delete-saves needs --uninstall')
    if args.add_mod:
        from .bananza import add_mod_main
        return add_mod_main(args)
    if args.uninstall:
        from .bananza import uninstall_main
        return uninstall_main(args)
    if args.clean:
        from .bananza import clean_main
        return clean_main(args)

    # Only for a person at a terminal: the window checks by itself, and its CLI subprocess and the tests are not a tty.
    if sys.stdout.isatty() and not update.disabled(args.no_update_check):
        found = update.newer_release(layouts.find(args.root).release)
        if found:
            Reporter().warning('warn.update_available', tag=found[0], url=found[1])

    from .bananza import main as bananza_main
    return bananza_main(args)
