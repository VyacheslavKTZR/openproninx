"""Build the X.Org server and its dependencies with OpenProninx headers and libc."""

from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import tarfile
from clients import build_clients

base = Path(sys.argv[1])
port = Path('ports/xorg')
out = base / 'xorg'
cache = Path(os.environ.get('XDG_CACHE_HOME') or Path.home() / '.cache') / 'openproninx/xorg'
cache.mkdir(parents=True, exist_ok=True)
out.mkdir(parents=True, exist_ok=True)
work = tempfile.TemporaryDirectory(dir=out)
src = Path(work.name)
install = src / 'install/usr'
bin_dir = install / 'bin'
xkb_dir = install / 'share/X11/xkb'
licenses = install / 'share/licenses/Xorg'
headers = src / 'headers'
for directory in (bin_dir, xkb_dir, licenses, headers):
    directory.mkdir(parents=True)

# Only expose the host's X11 protocol and transport headers to the target compiler.
headers.joinpath('X11').symlink_to((base / 'deps/usr/include/X11').resolve() if (base / 'deps/usr/include/X11').is_dir() else Path('/usr/include/X11'))
for line in (port / 'sources').read_text().splitlines():
    digest, url = line.split()
    archive = cache / Path(url).name
    if not archive.exists() or sha256(archive.read_bytes()).hexdigest() != digest:
        download = cache / (archive.name + '.part')
        legacy = out / 'distfiles' / archive.name
        if legacy.is_file() and sha256(legacy.read_bytes()).hexdigest() == digest:
            shutil.move(legacy, download)
        else:
            subprocess.run(['curl', '-fsSL', '--retry', '3', '-o', download, url], check=True)
        if sha256(download.read_bytes()).hexdigest() != digest:
            sys.exit(f'Checksum mismatch for {url}')
        download.replace(archive)
    # Upstream releases also contain Autotools and platform-specific build
    # scripts. Only unpack inputs used by the OpenProninx build.
    with tarfile.open(archive) as release:
        for member in release:
            path = Path(member.name)
            if not member.isfile() or 'xwin' in path.parts:
                continue
            if path.name in ('COPYING', 'Makefile.am', 'XLC_LOCALE.pre') or path.suffix in (
                    '.c', '.h', '.py', '.xml', '.bdf', '.in'):
                release.extract(member, src, filter='data')
    name = archive.name.split('.tar.')[0]
    shutil.copyfile(src / name / 'COPYING', licenses / name)

server = src / 'xorg-server-21.1.16'
pix = src / 'pixman-0.44.2/pixman'
font = src / 'libXfont2-2.0.7'
md = src / 'libmd-1.1.0'
kb = src / 'libxkbfile-1.1.3'
au = src / 'libXau-1.0.12'
subprocess.run(['patch', '-d', server, '-p1'], stdin=(port / 'server.patch').open(), check=True)
shutil.copyfile(port / 'console.c', server / 'hw/vfb/console.c')
subprocess.run(['xkbcomp', '-w', '0', '-xkm', port / 'default.xkb', xkb_dir / 'default.xkm'],
               check=True)

version = (pix / 'pixman-version.h.in').read_text()
for part, value in zip(['MAJOR', 'MINOR', 'MICRO'], ['0','44','2']):
    version = version.replace('@PIXMAN_VERSION_'+part+'@', value)
(headers / 'pixman-version.h').write_text(version)
includes = [font, Path('third_party/zlib'), Path('ports/xorg'), font/'include', kb/'include', au/'include', headers, pix, md/'include']
dirs = 'dix mi fb Xi xkb render randr xfixes composite damageext miext/damage hw/vfb'.split()
files = [file for folder in dirs for file in (server / folder).glob('*.c')]
files += [server / 'os' / (name+'.c') for name in
          'WaitFor access auth backtrace client connection inputthread io mitauth oscolor osinit ospoll utils xdmauth xsha1 xstrans xprintf log timingsafe_memcmp strcasestr'.split()]
files += [server / 'Xext' / (name+'.c') for name in
          'bigreq geext shape sleepuntil sync xcmisc xtest hashtable'.split()]
files.extend([server/'miext/sync/misync.c', server/'present/present_fake.c'])
files += [f for f in pix.glob('*.c') if f.stem.split('-')[-1] not in
          'neon simd dspr2 mmx rvv sse2 ssse3 vmx region timer'.split()]
files += [file for folder in 'bitmap builtins fontfile stubs util'.split()
          for file in (font/'src'/folder).glob('*.c') if file.stem not in
          'bunzip2 catalogue fontencc reallocarray realpath strlcat strlcpy'.split()]
files += [au/'AuRead.c', au/'AuDispose.c', md/'src/sha1.c']

common = ['clang', '-target', 'x86_64-unknown-none-elf', '-nostdinc', '-Iinclude', '-I.',
          '-fno-pic', '-fno-stack-protector', '-std=gnu11', '-O2', '-ffunction-sections',
          '-fdata-sections', '-fno-strict-aliasing']
common.extend('-I' + str(folder) for folder in includes)
server_dirs = dirs + ['include', 'present', 'Xext', 'os', 'miext/sync', 'miext/shadow']


def compile_source(source):
    obj = source.with_suffix('.o')
    flags = common.copy()
    if server in source.parents:
        flags.extend(['-DHAVE_DIX_CONFIG_H', '-include', 'dix-config.h'])
        flags.extend('-I' + str(server / folder) for folder in server_dirs)
    else:
        flags.extend(['-DHAVE_CONFIG_H', '-I' + str(font / 'src')])
    subprocess.run([*flags, '-c', source, '-o', obj], check=True)
    return obj


def link(name, objects):
    subprocess.run(['ld.lld', '-T', 'user/user.ld', '--gc-sections', '-o', bin_dir / name,
                    base / 'lib/csu/crt0.o', *objects, '-L' + str(base / 'lib'),
                    '-lz', '-lm', '-lc', '-lfnu'], check=True)


with ThreadPoolExecutor(min(os.cpu_count() or 1, 8)) as pool:
    link('Xorg', list(pool.map(compile_source, sorted(files))))
shutil.copyfile(port / 'xcheck.c', src / 'xcheck.c')
link('xcheck', [compile_source(src / 'xcheck.c')])
shutil.copyfile(port / "startx", bin_dir / "startx")
(bin_dir / "startx").chmod(0o755)
build_clients(src, base, install, headers)
shutil.rmtree(out / 'install', ignore_errors=True)
install.parent.replace(out / 'install')
