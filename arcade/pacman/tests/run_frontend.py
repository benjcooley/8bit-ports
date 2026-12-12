#!/usr/bin/env python3
"""Original coin/DIP/start instructions versus the actual C frontend."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
from run import compilers
from verified_reference import ROOT, reference_image
HERE=Path(__file__).resolve().parent

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--sanitize',action='store_true');args=parser.parse_args()
    image=reference_image([(0,0x4000)])
    with tempfile.TemporaryDirectory(prefix='pacman-frontend-') as tmp:
        directory=Path(tmp)
        (directory/'runtime_reference.h').write_text('static const uint8_t reference[16384]={\n'+','.join(str(v) for v in image)+'\n};\nstatic const uint16_t code_ranges[][2]={{0,0x3000}};\n')
        configs=[(cc,[]) for cc in compilers()]
        if args.sanitize:configs.append((shutil.which('clang'),['-fsanitize=address,undefined','-fno-omit-frame-pointer']))
        for i,(cc,flags) in enumerate(configs):
            output=directory/f'host-{i}'
            subprocess.run([cc,'-std=c99','-O2','-Wall','-Wextra','-Werror','-pedantic',*flags,'-I',str(ROOT/'compiler/include'),'-I',str(directory),str(HERE/'test_frontend.c'),'-o',str(output)],check=True)
            subprocess.run([str(output)],check=True)
if __name__=='__main__':main()
