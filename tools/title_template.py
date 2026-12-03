# SPDX-License-Identifier: MIT
"""Create a title's data shell from an engine template."""
import json,subprocess
from pathlib import Path

def create(profile,output,console):
    value=json.loads(Path(profile).read_text(encoding='utf-8'))
    if console not in ('gamecube','wii'):raise ValueError('Unsupported engine template')
    output=Path(output).resolve()
    if output.exists():raise ValueError('Select a new title directory')
    output.mkdir(parents=True)
    engine='gcnllr' if console=='gamecube' else 'wiillr'
    filename='title.json' if console=='gamecube' else 'product.json'
    (output/filename).write_text(json.dumps(value,indent=2)+'\n',encoding='utf-8')
    if console=='gamecube':
        cmake='include("${CMAKE_CURRENT_SOURCE_DIR}/gcnllr/cmake/Title.cmake")\ngcnllr_add_title("${CMAKE_CURRENT_SOURCE_DIR}")\n'
    else:
        cmake='set(WIILLR_PRODUCT_CMAKE "${CMAKE_CURRENT_SOURCE_DIR}/product.cmake")\nadd_subdirectory(wiillr engine)\n'
    (output/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(NativeTitle LANGUAGES C CXX)\n'+cmake)
    (output/'.gitignore').write_text('/build/\n/dist/\n/runtime/generated/\n__pycache__/\n')
    (output/'README.md').write_text('# '+value['name']+'\n\nInitialize submodules recursively. Build and package through '+engine+'/tools/title.py with this '+filename+'. Supply the original supported image. Title data and hook bodies belong here; shared mechanisms belong in the engine.\n')
    subprocess.run(['git','init',str(output)],check=True)
    subprocess.run(['git','-C',str(output),'submodule','add','https://github.com/mstan/'+engine+'.git',engine],check=True)
    return output
