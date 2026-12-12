# SPDX-License-Identifier: MIT
"""Shared native Windows compiler selection for GameCube and Wii builds."""
import os,shutil,subprocess
from pathlib import Path

def select(environment):
    env=dict(environment)
    if os.name!='nt':return env,[]
    prefix=Path(env.get('MINGW_PREFIX','C:/msys64/mingw64'))/'bin'
    env['PATH']=str(prefix)+os.pathsep+env.get('PATH','')
    compilers=[shutil.which(env.get(name,default),path=env['PATH']) for name,default in (('CC','gcc'),('CXX','g++'))]
    if not all(compilers):raise RuntimeError('Install MinGW-w64 C/C++ tools or set MINGW_PREFIX, CC and CXX')
    for name in ('INCLUDE','LIB','LIBPATH','VCINSTALLDIR','VSINSTALLDIR','WindowsSdkDir'):
        env.pop(name,None)
    env['CC'],env['CXX']=compilers
    return env,['-DCMAKE_C_COMPILER='+compilers[0],'-DCMAKE_CXX_COMPILER='+compilers[1]]

def cmake_compilers(cache):
    """The C/C++ compilers a configured CMake build tree recorded."""
    path=Path(cache)
    if path.is_dir():path=path/'CMakeCache.txt'
    if not path.is_file():return []
    found=[]
    for line in path.read_text(encoding='utf-8',errors='replace').splitlines():
        for name in ('CMAKE_C_COMPILER','CMAKE_CXX_COMPILER'):
            if line.startswith(name+':'):
                value=line.split('=',1)[1].strip() if '=' in line else ''
                if value:found.append(Path(value))
    return found

def toolchain_directories(compilers):
    """The directories holding the given compilers: a MinGW compiler's own
    runtime DLLs (libwinpthread-1, libstdc++-6, libgcc_s_seh-1) live beside it
    and are the exact versions its objects were linked against."""
    values=[]
    for compiler in compilers:
        path=Path(compiler)
        if not path.is_absolute():
            located=shutil.which(str(path))
            if not located:continue
            path=Path(located)
        if path.is_file():values.append(path.resolve().parent)
    return list(dict.fromkeys(values))

def runtime_directories(environment=None,compilers=()):
    """Declared compiler/runtime SDKs, including Dawn's licensed VC runtime.

    The directories of the compilers that built the artifact come first, so a
    toolchain runtime library resolves to the compiler's own copy whatever
    order the host PATH lists other MinGW installations (Git for Windows ships
    an older libwinpthread-1.dll without nanosleep64)."""
    env=dict(os.environ if environment is None else environment)
    values=[*toolchain_directories(compilers),
            *(Path(value) for value in env.get('PATH','').split(os.pathsep) if value)]
    for name in ('NATIVE_REDIST_DIR','WIILLR_REDIST_DIR'):
        if env.get(name):values.insert(0,Path(env[name]))
    if os.name=='nt':
        installer=Path(env.get('ProgramFiles(x86)','C:/Program Files (x86)'))/'Microsoft Visual Studio/Installer/vswhere.exe'
        if installer.is_file():
            query=subprocess.run([str(installer),'-latest','-products','*','-requires',
                'Microsoft.VisualStudio.Component.VC.Tools.x86.x64','-property','installationPath'],
                capture_output=True,text=True,env=env,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
            if query.returncode==0 and query.stdout.strip():
                redist=Path(query.stdout.strip())/'VC/Redist/MSVC'
                if redist.is_dir():
                    for version in sorted(redist.iterdir(),reverse=True):
                        if version.is_dir():values.extend(sorted((version/'x64').glob('Microsoft.VC*.CRT')))
    return list(dict.fromkeys(path.resolve() for path in values if path.is_dir()))
