#!/usr/bin/env python3
"""Run the real reused bindfs vget with its synthetic mount-root correction."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent


def function(text, name):
    start = text.index('static int\n'+name+'(')
    opening = text.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]+'\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    before = args.source.read_text()
    if hashlib.sha256(before.encode()).hexdigest() != '1df1045bc4c9523d57658c9e67f1c630e43c5b490d4afad1e6d397c9baa099e8':
        raise ValueError('Expected the pinned K80 bindfs source with upstream vget')
    out = args.out.resolve()
    target = out/'bsd/miscfs/bindfs/bind_vfsops.c'
    target.parent.mkdir(parents=True)
    target.write_text(before)
    subprocess.run(['git','apply','--whitespace=error',HERE/'bindfs-root-vget.patch'],cwd=out,check=True)
    after = target.read_text()
    if hashlib.sha256(after.encode()).hexdigest() != '15facf68f1ccdd98e08f202b510c5f81baf2c2544bc8754c9a1e29c4a57edfca':
        raise ValueError('Patched bindfs source differs')
    template = (HERE/'check-bindfs-vget.c.in').read_text()
    results=[]
    for name,text,expected in [('baseline',before,0),('patched',after,1)]:
        source=out/(name+'.c')
        body=function(text,'bindfs_root')+function(text,'bindfs_vget')
        source.write_text(template.replace('/* XNU_BODY */',body))
        command=['xcrun','clang','-std=gnu17','-g','-O1','-fsanitize=address,undefined',
                 '-fno-omit-frame-pointer','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
                 '-Wno-unused-function',f'-DEXPECT_FIXED={expected}',str(source),'-o',str(out/name)]
        subprocess.run(command,check=True)
        result=subprocess.check_output([out/name],text=True)
        print(result,end='');results.append(dict(case=name,command=command,result=result,
            source_sha256=hashlib.sha256(source.read_bytes()).hexdigest()))
    (out/'results.json').write_text(json.dumps(results,indent=2)+'\n')


if __name__ == '__main__':
    main()
