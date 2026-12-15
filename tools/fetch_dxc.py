# Puts the DirectX Shader Compiler DLL pair the game ships (dxcompiler.dll and dxil.dll from DXC
# release v1.10.2611) in lib/dxc/, where CMakeLists.txt copies them beside the program.
#
#   python tools/fetch_dxc.py              download the release zip (32.5 MB) from GitHub
#   python tools/fetch_dxc.py <zip path>   use a zip already downloaded
#
# The zip and both DLLs are checked against the SHA-256 sums below; tools/release.py checks the
# DLLs in build/ and build-br/ against the same sums, and CMakeLists.txt repeats them (change both).
# RT64's own copy (lib/rt64/src/contrib/dxc, v1.7.2212) is the fallback when lib/dxc/ lacks this
# pair; its dxil.dll licence forbids redistribution.
# Run from the project folder. Never run on a hot path: a setup step only.
import hashlib
import http.client
import io
import os
import sys
import tempfile
import urllib.request
import zipfile

URL = 'https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip'
ZIP_SHA256 = 'c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113'
FILES = {
    # name in the zip: (name in lib/dxc/, SHA-256)
    'bin/x64/dxcompiler.dll': ('dxcompiler.dll', '518cca724267f5d89e1ab5610b70cdcb29311ed65bb9f20ce956f451e7245238'),
    'bin/x64/dxil.dll': ('dxil.dll', '5f85c590a2580c261c8969d1667b8ffeb9bd4bb4e983e067ec880ae4e7039b85'),
}
OUT = os.path.join('lib', 'dxc')


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def main():
    if not os.path.isfile('CMakeLists.txt'):
        sys.exit('fetch_dxc: run from the project folder')
    if len(sys.argv) > 1:
        try:
            with open(sys.argv[1], 'rb') as f:
                data = f.read()
        except OSError as error:
            sys.exit('fetch_dxc: cannot read ' + sys.argv[1] + ': ' + str(error))
    else:
        print('fetch_dxc: downloading ' + URL)
        try:
            with urllib.request.urlopen(URL, timeout=120) as response:
                data = response.read()
        except (OSError, http.client.HTTPException) as error:
            sys.exit('fetch_dxc: download failed: ' + str(error))
    if sha256(data) != ZIP_SHA256:
        sys.exit('fetch_dxc: the zip is not dxc_2026_11_26.zip of DXC v1.10.2611 (SHA-256 differs)')
    # Both checked before either is written.
    blobs = {}
    with zipfile.ZipFile(io.BytesIO(data)) as zf:
        names = {n.replace('\\', '/'): n for n in zf.namelist()}
        for inner, (name, digest) in FILES.items():
            if inner not in names:
                sys.exit('fetch_dxc: ' + inner + ' is not in the zip')
            blob = zf.read(names[inner])
            if sha256(blob) != digest:
                sys.exit('fetch_dxc: ' + inner + ' differs from the expected file')
            blobs[name] = blob
    # Both written whole under unique names first, then the two quick renames: a run cut off
    # mid-way leaves a mixed pair only between the renames, and CMakeLists.txt checks the sums.
    temps = {}
    try:
        os.makedirs(OUT, exist_ok=True)
        for name, blob in blobs.items():
            fd, temps[name] = tempfile.mkstemp(prefix=name + '.', suffix='.tmp', dir=OUT)
            with os.fdopen(fd, 'wb') as f:
                f.write(blob)
        for name, temp in temps.items():
            path = os.path.join(OUT, name)
            os.replace(temp, path)
            print('fetch_dxc: ' + path)
    except OSError as error:
        sys.exit('fetch_dxc: cannot write ' + OUT + ': ' + str(error))
    finally:
        for temp in temps.values():
            try:
                os.remove(temp)
            except OSError:
                pass  # renamed already, or held by a scanner: a stray .tmp only
    print('fetch_dxc: done; run cmake again (cmake -S . -B build, and build-br), then build:')
    print('fetch_dxc: the DLL folder is chosen at configure time')


if __name__ == '__main__':
    main()
