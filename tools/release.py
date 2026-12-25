# Pack the release zips. Run through tools/release.sh from the project folder.
import hashlib
import json
import os
import re
import sys
import zipfile

NAME = 'SouthParkRecompiled'
NAME_BR = 'SouthParkBrazilRecompiled'    # the program for the Brazilian ROM


def fail(text):
    print('release: ' + text)
    sys.exit(1)


def add(zf, source, name):
    # Fixed time stamp and attributes: the same input gives the same zip.
    info = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o644 << 16
    with open(source, 'rb') as f:
        zf.writestr(info, f.read(), compresslevel=9)


def write_zip(out, members):
    # Written whole under a temporary name, then renamed: a stopped or failed run never leaves a
    # partial zip under the release name.
    temp = out + '.tmp'
    try:
        with zipfile.ZipFile(temp, 'w') as zf:
            for source, inner in members:
                add(zf, source, inner)
        os.replace(temp, out)
    except BaseException:
        if os.path.exists(temp):
            os.remove(temp)
        raise


def main():
    text = open('src/main.cpp', encoding='utf-8').read()
    match = re.search(r'version_string = "([0-9.]+)"', text)
    if not match:
        fail('version_string not found in src/main.cpp')
    version = 'v' + match.group(1)
    # The tag the release is for, given by hand: a forgotten version bump stops here.
    if len(sys.argv) != 2 or sys.argv[1] != version:
        fail('give the release tag, the same as version_string: tools/release.sh %s (got %s)'
             % (version, ' '.join(sys.argv[1:]) or 'nothing'))

    exe = 'build/%s.exe' % NAME
    exe_br = 'build-br/%s.exe' % NAME_BR
    for program in (exe, exe_br):
        if not os.path.exists(program):
            fail(program + ' is missing: build first')
    sources = [os.path.join('src', n) for n in os.listdir('src')] + [os.path.join('patches', n) for n in os.listdir('patches')]
    newest = max(os.path.getmtime(f) for f in sources)
    inputs = {exe: ['names.txt', 'southpark.us.toml.in', 'aspMain.us.toml'],
              exe_br: ['names.br.txt', 'southpark.br.toml.in', 'aspMain.br.toml']}
    for program in (exe, exe_br):
        if os.path.getmtime(program) < max([newest] + [os.path.getmtime(f) for f in inputs[program]]):
            fail(program + ' is older than src/ or patches/: build first')
    # Each patch file must match the library it records, so the program holds what is shipped.
    import subprocess
    for lib in ('N64Recomp', 'N64ModernRuntime', 'rt64'):
        diff = subprocess.run(['git', '-C', 'lib/' + lib, 'diff', 'HEAD'], capture_output=True).stdout.replace(b'\r\n', b'\n')
        saved = open('patches/%s.patch' % lib, 'rb').read().replace(b'\r\n', b'\n')
        if diff != saved:
            fail('patches/%s.patch does not match lib/%s: save the patch first' % (lib, lib))
    data = open(exe, 'rb').read() + open(exe_br, 'rb').read()
    home = os.path.expanduser('~').replace('\\', '/').encode()
    if home in data or home.replace(b'/', b'\\') in data:
        fail('the program holds the path of this PC user folder')
    if b'SP_WARP' in data or b'SP_TRACE_AIM' in data:
        fail('a program is a test build: cmake -DSP_TEST_AIDS=OFF build (and build-br), then build')

    # The DXC pair must be v1.10.2611 from tools/fetch_dxc.py (the sums it checks), in both
    # build folders: RT64's v1.7.2212 dxil.dll may not be redistributed.
    # Loaded by path: putting tools/ on sys.path would let tools/dis.py shadow the standard dis.
    import importlib.util
    spec = importlib.util.spec_from_file_location('fetch_dxc', os.path.join('tools', 'fetch_dxc.py'))
    fetch_dxc = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fetch_dxc)
    for folder in ('build', 'build-br'):
        for name, digest in fetch_dxc.FILES.values():
            path = os.path.join(folder, name)
            data_ok = False
            if os.path.isfile(path):
                with open(path, 'rb') as f:
                    data_ok = fetch_dxc.sha256(f.read()) == digest
            if not data_ok:
                fail(path + ' is not the DXC v1.10.2611 file: run python tools/fetch_dxc.py, cmake again, build')

    shared = [
        ('build/SDL2.dll', 'SDL2.dll'),
        ('build/dxcompiler.dll', 'dxcompiler.dll'),
        ('build/dxil.dll', 'dxil.dll'),
        ('lib/N64ModernRuntime/COPYING', 'licenses/GPL-3.0.txt'),
        ('lib/N64Recomp/LICENSE', 'licenses/N64Recomp-MIT.txt'),
        ('lib/rt64/LICENSE', 'licenses/RT64-MIT.txt'),
        ('lib/rt64/src/contrib/mupen64plus-win32-deps/SDL2-2.26.3/COPYING.txt', 'licenses/SDL2-zlib.txt'),
        ('lib/N64ModernRuntime/thirdparty/miniz/LICENSE', 'licenses/miniz-MIT.txt'),
        ('lib/N64ModernRuntime/thirdparty/o1heap/LICENSE', 'licenses/o1heap-MIT.txt'),
        # Libraries built into the program (licenses/third-party.txt lists them with their commits).
        ('lib/N64ModernRuntime/N64Recomp/lib/fmt/LICENSE', 'licenses/fmt-MIT.txt'),
        ('lib/N64ModernRuntime/N64Recomp/lib/rabbitizer/LICENSE', 'licenses/rabbitizer-MIT.txt'),
        ('lib/N64ModernRuntime/N64Recomp/lib/sljit/LICENSE', 'licenses/sljit-BSD-2.txt'),
        ('lib/rt64/src/contrib/D3D12MemoryAllocator/LICENSE.txt', 'licenses/D3D12MemoryAllocator-MIT.txt'),
        ('lib/rt64/src/contrib/D3D12MemoryAllocator/NOTICES.txt', 'licenses/D3D12MemoryAllocator-NOTICES.txt'),
        ('lib/rt64/src/contrib/ddspp/LICENSE', 'licenses/ddspp-MIT.txt'),
        ('lib/rt64/src/contrib/hlslpp/LICENSE', 'licenses/hlslpp-MIT.txt'),
        ('lib/rt64/src/contrib/im3d/LICENSE', 'licenses/im3d-MIT.txt'),
        ('lib/rt64/src/contrib/imgui/LICENSE.txt', 'licenses/imgui-MIT.txt'),
        ('lib/rt64/src/contrib/implot/LICENSE', 'licenses/implot-MIT.txt'),
        ('lib/rt64/src/contrib/nativefiledialog-extended/LICENSE', 'licenses/nativefiledialog-extended-zlib.txt'),
        ('lib/rt64/src/contrib/re-spirv/LICENSE', 'licenses/re-spirv-MIT.txt'),
        ('lib/rt64/src/contrib/re-spirv/external/SPIRV-Headers/LICENSE', 'licenses/SPIRV-Headers.txt'),
        ('lib/rt64/src/contrib/stb/LICENSE', 'licenses/stb-MIT.txt'),
        ('lib/rt64/src/contrib/volk/LICENSE.md', 'licenses/volk-MIT.txt'),
        ('lib/rt64/src/contrib/Vulkan-Headers/LICENSE.md', 'licenses/Vulkan-Headers.txt'),
        ('lib/rt64/src/contrib/Vulkan-Headers/LICENSES/Apache-2.0.txt', 'licenses/Vulkan-Headers-Apache-2.0.txt'),
        ('lib/rt64/src/contrib/Vulkan-Headers/LICENSES/MIT.txt', 'licenses/Vulkan-Headers-MIT.txt'),
        ('lib/rt64/src/contrib/VulkanMemoryAllocator/LICENSE.txt', 'licenses/VulkanMemoryAllocator-MIT.txt'),
        ('lib/rt64/src/contrib/xxHash/LICENSE', 'licenses/xxHash-BSD-2.txt'),
        ('lib/rt64/src/contrib/zstd/LICENSE', 'licenses/zstd-BSD.txt'),
        # The controller picture of the CONTROLS page (art/README.md): CC BY-SA.
        ('art/README.md', 'licenses/controller-picture.txt'),
    ]
    # Texts kept in this repository (CC BY-SA, DXC, the list, libraries without a licence file).
    for n in sorted(os.listdir('licenses')):
        shared.append(('licenses/' + n, 'licenses/' + n))
    inners = [inner for _, inner in shared]
    if len(inners) != len(set(inners)):
        fail('two files would have the same name in the zip')
    for source, _ in shared:
        if not os.path.isfile(source):
            fail(source + ' is missing')
    # The list and the packed licence texts must match exactly, both ways.
    listed = set(re.findall(r'[A-Za-z0-9][A-Za-z0-9.+_-]*\.txt', open('licenses/third-party.txt', encoding='utf-8').read()))
    packed = set(inner[len('licenses/'):] for inner in inners if inner.startswith('licenses/')) - {'third-party.txt'}
    if listed - packed:
        fail('licenses/third-party.txt names files that are not packed: ' + ', '.join(sorted(listed - packed)))
    if packed - listed:
        fail('packed licence files not named in licenses/third-party.txt: ' + ', '.join(sorted(packed - listed)))
    # dxil.dll ships only under Microsoft's terms (accepted by the owner 2026-12-15): its licence
    # text goes in every zip that has it, and both readmes point to it.
    dxil_licence = 'licenses/DXC-LICENSE-MS.txt'
    if 'dxil.dll' in inners:
        if dxil_licence not in inners:
            fail('dxil.dll is packed without ' + dxil_licence)
        # SHA-256 of the accepted text (DXC v1.10.2611, LF line ends): new terms need a new decision.
        with open(dxil_licence, 'rb') as f:
            text = f.read().replace(b'\r\n', b'\n')
        if fetch_dxc.sha256(text) != 'e249948c6c7b0007e90638ad749d0e89c84634dcc8c28436a52b8b2dbce4a31e':
            fail(dxil_licence + ' is not the Microsoft terms the owner accepted (DXC v1.10.2611)')
        for readme in ('release/README.txt', 'release/README.br.txt'):
            if dxil_licence not in open(readme, encoding='utf-8').read().replace('\\', '/'):
                fail(readme + ' does not name ' + dxil_licence)
    # Own source only: no ROM, no generated game code, no libraries (their commits are in NOTES.md).
    source_files = ['CMakeLists.txt', 'build.bat', 'regen.sh', 'run.sh', 'NOTES.md', 'README.md', '.gitignore',
                    'names.txt', 'southpark.us.toml.in', 'aspMain.us.toml', 'names.br.txt', 'southpark.br.toml.in',
                    'aspMain.br.toml', 'recomplauncher.json', 'recomplauncher.br.json',
                    'release/README.txt', 'release/README.br.txt', 'release/README-LINUX.txt']
    # Only files git tracks: a ROM, capture or archive left in one of these folders is never packed.
    tracked = subprocess.run(['git', 'ls-files', '-z', '--', 'src', 'tools', 'patches', 'art', 'licenses'],
                             capture_output=True, check=True).stdout.decode('utf-8').split('\0')
    source_files += sorted(f for f in tracked if f)
    tracked_all = set(subprocess.run(['git', 'ls-files', '-z'], capture_output=True, check=True).stdout.decode('utf-8').split('\0'))
    # Every input is checked before any zip is written.
    for source in source_files:
        if source not in tracked_all:
            fail(source + ' is not tracked by git')
        if source.lower().endswith(('.z64', '.n64', '.v64', '.mpk', '.exe', '.pdb', '.dmp',
                                    '.zip', '.7z', '.rar', '.gz', '.tar', '.xz', '.bz2')):
            fail('refusing to pack ' + source)
        text = open(source, 'rb').read()
        if home in text or home.replace(b'/', b'\\') in text:
            fail(source + ' holds the path of this PC user folder')
    manifests = (('recomplauncher.json', 'release/README.txt'), ('recomplauncher.br.json', 'release/README.br.txt'))
    for manifest, readme in manifests:
        json.load(open(manifest, encoding='utf-8'))    # must parse

    # One zip per release of the game, each with only its own program: they are separate downloads
    # (South Park: Recompiled, and South Park: Recompiled (Brazil) in its own GitHub repository).
    os.makedirs('dist', exist_ok=True)
    outs = []
    for (name, program), (manifest, readme) in zip(((NAME, exe), (NAME_BR, exe_br)), manifests):
        out = 'dist/%s-%s-Windows-x64.zip' % (name, version)
        write_zip(out, [(program, name + '.exe'), (manifest, 'recomplauncher.json'), (readme, 'README.txt')] + shared)
        outs.append(out)
    src_out = 'dist/%s-%s-source.zip' % (NAME, version)
    write_zip(src_out, [(source, '%s-%s-source/%s' % (NAME, version, source)) for source in source_files] +
              [('lib/N64ModernRuntime/COPYING', '%s-%s-source/LICENSE' % (NAME, version))])

    for path in outs + [src_out]:
        digest = hashlib.sha256(open(path, 'rb').read()).hexdigest()
        print('%s  %d bytes  sha256 %s' % (path, os.path.getsize(path), digest))


main()
