#!/usr/bin/env python3
"""Compile sprite presentation against independently identified program bytes."""
import argparse
from pathlib import Path
import subprocess
import shutil
from run import compilers
import tempfile
from verified_reference import verified_rng_bytes
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--fragment',type=Path)
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='pacman-presentation-') as tmp:
        directory=Path(tmp)
        source=verified_rng_bytes()
        (directory/'presentation_bytes.h').write_text('static const uint8_t presentation_rom[8192]={\n'+','.join(str(v) for v in source)+'\n};\n')
        defines=[]
        if args.fragment:
            core=directory/'core.c'
            core.write_text((HERE.parent/'pacman_arcade.c').read_text()+'\n'+args.fragment.read_text())
            defines=['-DARCADE_PRESENTATION_CORE="'+str(core)+'"']
        configurations = [(Path(compiler).name, compiler, []) for compiler in compilers()]
        clang = shutil.which('clang')
        if clang:
            configurations.append(('sanitizer', clang, ['-fsanitize=address,undefined','-fno-omit-frame-pointer']))
        for name,compiler,flags in configurations:
            output=directory/name
            subprocess.run([compiler,'-std=c99','-O2','-Wall','-Wextra','-Werror',*flags,*defines,'-I',str(ROOT/'compiler/include'),'-I',str(directory),str(HERE/'test_presentation.c'),'-o',str(output)],check=True)
            subprocess.run([str(output)],check=True)
if __name__=='__main__':main()
