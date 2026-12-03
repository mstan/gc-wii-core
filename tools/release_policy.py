# SPDX-License-Identifier: MIT
"""Source and payload rules shared by the GameCube and Wii packagers."""
import hashlib,subprocess,zipfile
from pathlib import Path

def default_source(root,*,detached=False):
    root=Path(root).resolve()
    def git(*args):return subprocess.check_output(['git','-C',str(root),*args],text=True).strip()
    if git('status','--porcelain','--untracked-files=all'):raise ValueError('Release source tree is dirty: '+str(root))
    remote=git('ls-remote','--symref','origin','HEAD').splitlines()
    reference=next((line.split()[1] for line in remote if line.startswith('ref: ')),None)
    revision=next((line.split()[0] for line in remote if line.endswith('\tHEAD') and not line.startswith('ref: ')),None)
    if not reference or not revision:raise ValueError('Cannot establish the remote default branch')
    branch=git('rev-parse','--abbrev-ref','HEAD')
    if branch!=reference.removeprefix('refs/heads/') and not(detached and branch=='HEAD'):
        raise ValueError('Release source must use its default branch: '+str(root))
    if subprocess.run(['git','-C',str(root),'merge-base','--is-ancestor','HEAD',revision],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL).returncode:
        raise ValueError('Release source is not on current default history; fetch its default branch: '+str(root))
    return git('rev-parse','HEAD')

def payload(root):
    root=Path(root);result={}
    forbidden={'nand','firmware','private','saves','users','.git','__pycache__'}
    filenames={'nand.bin','keys.bin','otp.bin','seeprom.bin','ipl.bin','dsp_rom.bin','dsp_coef.bin','config.ini','game.log'}
    extensions={'.iso','.gcm','.rvz','.wad','.dol','.elf','.gci','.raw','.sav','.dmp','.obj','.o'}
    for path in root.rglob('*'):
        if path.is_symlink() or (hasattr(path,'is_junction') and path.is_junction()):raise ValueError('Linked release member: '+str(path))
        if not path.is_file():continue
        relative=path.relative_to(root);name=relative.as_posix()
        if any(part.lower() in forbidden for part in relative.parts) or path.name.lower() in filenames or path.suffix.lower() in extensions:
            raise ValueError('Forbidden release payload: '+name)
        if path.suffix.lower() in {'.json','.ini','.txt','.md','._pth','.cmake'}:
            text=path.read_text(encoding='utf-8',errors='replace')
            if ':/Users/' in text.replace('\\','/') or ':\\Users\\' in text or 'F:/Projects/' in text.replace('\\','/') or 'G:/Temp/' in text.replace('\\','/'):
                raise ValueError('Build-machine path in release member: '+name)
        result[name]=hashlib.sha256(path.read_bytes()).hexdigest()
    if not result:raise ValueError('Empty release payload')
    return result

def verify_zip(archive,root,expected):
    prefix=Path(root).name+'/'
    with zipfile.ZipFile(archive) as package:
        if len(package.namelist())!=len(expected) or set(package.namelist())!={prefix+n for n in expected}:raise ValueError('ZIP member set differs')
        for name,digest in expected.items():
            if hashlib.sha256(package.read(prefix+name)).hexdigest()!=digest:raise ValueError('ZIP content differs: '+name)
    if payload(root)!=expected:raise ValueError('Release payload changed during packaging')
