# SPDX-License-Identifier: MIT
"""Shared native Windows compiler selection for GameCube and Wii builds."""
import os,shutil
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
