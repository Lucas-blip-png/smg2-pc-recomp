"""The Galaxy Recomp installer: builds a playable folder from the player's own game files (docs/installer.md).

    python -m installer --source DIR --lang CODE --dest DIR [--root DIR] [--temp DIR]

Modules: layout (where the bundled tools are, release or repository), events (JSON progress on stdout and the log
file), state (galaxy-install.json), runner (which steps run: resume and update), bananza (the steps), ini (galaxy.ini),
cli (the command line). text/en.json holds the English text of every message id the events carry.

Standard library only. Runs on Python 3.14.
"""
