"""Pinned downloads: a file fetched over HTTPS is kept only when its size and SHA-256 match the pin (installer/renhdrum.py)."""
import hashlib
import http.client
import os
import urllib.error
import urllib.request

CHUNK = 1 << 20
TIMEOUT = 60
# What a download can raise besides our own refusal: a connection or HTTP error (URLError, a subclass of OSError), a
# reply cut short or garbled (http.client.HTTPException: IncompleteRead on a chunked or proxied reply), a file that
# cannot be written or renamed (OSError).
NET_ERRORS = (urllib.error.URLError, http.client.HTTPException, OSError)


class FetchError(Exception):
    """A file could not be fetched or did not match its pinned size and SHA-256: (what, detail)."""


def _sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(CHUNK), b''):
            h.update(block)
    return h.hexdigest()


def _get(url, size, sha, out, progress=None, base=None):
    """Streams url into out (a temporary name next to it), checks size and SHA-256, then moves it into place."""
    part = out.with_name(out.name + '.part')
    h, got = hashlib.sha256(), 0
    try:
        with urllib.request.urlopen(url, timeout=TIMEOUT) as r, open(part, 'wb') as f:
            for block in iter(lambda: r.read(CHUNK), b''):
                got += len(block)
                if got > size:
                    raise FetchError(out.name, f'more than the expected {size} bytes')
                h.update(block)
                f.write(block)
                if progress:
                    progress((base or 0) + got)
    except NET_ERRORS as e:
        part.unlink(missing_ok=True)
        raise FetchError(out.name, str(getattr(e, 'reason', e)) or type(e).__name__) from e
    except FetchError:
        part.unlink(missing_ok=True)
        raise
    if got != size or h.hexdigest() != sha:
        part.unlink(missing_ok=True)
        raise FetchError(out.name, f'{got} bytes with SHA-256 {h.hexdigest()}, expected {size} bytes with {sha}')
    try:
        os.replace(part, out)
    except OSError as e:   # the old file in use (galaxy.exe running) or the folder not writable
        part.unlink(missing_ok=True)
        raise FetchError(out.name, str(e)) from e


