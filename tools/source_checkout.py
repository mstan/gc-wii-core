# SPDX-License-Identifier: MIT
"""Acquire exact source inputs without changing existing developer work."""
from pathlib import Path
import re,subprocess

def checkout_exact(destination,url,revision,submodules=()):
    destination=Path(destination)
    if not url.startswith('https://github.com/') or not re.fullmatch('[0-9a-f]{40}',revision):
        raise ValueError('Source input needs an exact HTTPS revision')
    if not (destination/'.git').exists():
        destination.parent.mkdir(parents=True,exist_ok=True)
        subprocess.run(['git','clone','--no-checkout',url,str(destination)],check=True)
        subprocess.run(['git','-C',str(destination),'checkout','--detach',revision],check=True)
    actual=subprocess.check_output(['git','-C',str(destination),'rev-parse','HEAD'],text=True).strip()
    dirty=subprocess.check_output(['git','-C',str(destination),'status','--porcelain','--untracked-files=no'],text=True).strip()
    if actual!=revision or dirty:raise ValueError('Preserve changed source checkout: '+str(destination))
    for value in submodules:
        path=Path(value)
        if path.is_absolute() or '..' in path.parts:raise ValueError('Invalid nested source path')
        subprocess.run(['git','-C',str(destination),'submodule','update','--init','--',str(path)],check=True)
    return destination.resolve()
