# SPDX-License-Identifier: MIT
"""Read-only GC/Wii consolidation census. Runtime and owner acceptance stay separate.

Fetch default refs in the supplied isolated clones before running. This checker
does not build, launch, fetch, delete or change a checkout. Model: nesrecomp's
tools/title_done.py. Release rows inspect draft metadata, not archive contents.
"""
import argparse,json,re,subprocess,sys
from functools import cache
from pathlib import Path

def git(root,*args):
    result=subprocess.run(['git','-C',str(root),*args],capture_output=True,text=True)
    if result.returncode:raise ValueError(result.stderr.strip() or 'Git inspection failed')
    return result.stdout.strip()

def slug(root):
    remote=git(root,'remote','get-url','origin')
    match=re.search(r'[:/]([^/:]+/[^/]+?)(?:\.git)?$',remote)
    if not match or match[1].split('/')[0] not in ('mstan','RetroPortingToolKit'):raise ValueError('Not an owned repository')
    return match[1]

@cache
def default(root):
    value=git(root,'ls-remote','--symref','origin','HEAD')
    match=re.search(r'^ref: refs/heads/(\S+)\s+HEAD$',value,re.M)
    head=re.search(r'^([0-9a-f]{40})\s+HEAD$',value,re.M)
    if not match or not head:raise ValueError('Cannot resolve remote default branch')
    for ref in ('origin/'+match[1],match[1]):
        result=subprocess.run(['git','-C',str(root),'rev-parse','--verify',ref],capture_output=True,text=True)
        if result.returncode==0 and result.stdout.strip()==head[1]:return ref
    raise ValueError('Fetch the current remote default before checking '+str(root))

def ancestor(root,commit):
    return subprocess.run(['git','-C',str(root),'merge-base','--is-ancestor',commit,default(root)],capture_output=True).returncode==0

def link(root,commit,path):
    value=git(root,'ls-tree',commit,path)
    match=re.match('160000 commit ([0-9a-f]{40})',value)
    return match[1] if match else None

def show(root,commit,path):
    result=subprocess.run(['git','-C',str(root),'show',commit+':'+path],capture_output=True,text=True)
    return result.stdout if result.returncode==0 else ''

def github(repository,endpoint):
    result=subprocess.run(['gh','api',('repos/'+repository+'/'+endpoint).rstrip('/')],capture_output=True,text=True)
    if result.returncode:raise ValueError('GitHub metadata unavailable: '+repository)
    return json.loads(result.stdout)

def branches(root):
    repository=slug(root)
    pulls=github(repository,'pulls?state=open&per_page=100')
    allowed={default(root).removeprefix('origin/'),*[p['head']['ref'] for p in pulls]}
    heads={line.split('refs/heads/',1)[1] for line in git(root,'ls-remote','--heads','origin').splitlines()}
    return sorted(heads-allowed)

def title_engine(title):
    # Historical, unread product metadata is not an engine contract. The
    # actual engine gitlink determines which manifest and entry point apply.
    pins={name:link(title,'HEAD',name) for name in ('gcnllr','wiillr')}
    selected=[name for name,pin in pins.items() if pin]
    if len(selected)!=1:raise ValueError('Expected exactly one canonical engine gitlink: '+str(title))
    return selected[0],pins[selected[0]]

def check(title,args):
    repository=slug(title);engine_name,pin=title_engine(title);wii=engine_name=='wiillr'
    engine=args.wii if wii else args.gcn;engine_name='wiillr' if wii else 'gcnllr'
    data=json.loads(show(title,'HEAD','product.json' if wii else 'title.json'))
    files=git(title,'ls-tree','-r','--name-only','HEAD').splitlines()
    result={};notes=[]
    result['source-default']=ancestor(title,git(title,'rev-parse','HEAD'))
    result['pin']=bool(pin) and ancestor(engine,pin)
    if not result['pin']:notes.append('engine pin '+str(pin))
    result['shared']=bool(pin) and bool(show(engine,pin,'tools/title.py'))
    module=show(title,'HEAD','.gitmodules')
    urls=re.findall(r'^\s*url\s*=\s*(\S+)',module,re.M)
    result['https']=all(url.startswith('https://') for url in urls)
    private=[f for f in files if f.startswith('launcher/') or re.fullmatch(r'tools/(build[^/]*|package[^/]*|.*release[^/]*)\.(py|ps1|sh)',f)]
    result['data-only']=not private
    if private:notes.append('private pipeline: '+', '.join(private))
    result['generated']=not any(re.search(r'(^|/)(generated|build|dist)/',f) and f.endswith(('.c','.h','.cpp','.exe','.dll','.bin')) for f in files)
    cover=data.get('application',{}).get('cover',data.get('cover',''))
    result['art']=bool(cover) and cover in files
    result['cores']=bool(pin)
    paths={'gc-wii-core':'external/gc-wii-core' if wii else 'third_party/lle/runtime',
           'powerpc-recomp-core':'external/powerpc-recomp-core' if wii else 'third_party/lle/recompiler',
           'recomp-ui':'external/recomp-ui'}
    for name,path in paths.items():
        commit=link(engine,pin,path) if pin else None
        source={'gc-wii-core':args.core,'powerpc-recomp-core':args.powerpc,'recomp-ui':args.ui}[name]
        if not commit or not ancestor(source,commit):result['cores']=False;notes.append(name+' pin '+str(commit))
    if wii:
        arm=link(engine,pin,'external/arm-recomp-core') if pin else None
        if not arm or not ancestor(args.arm,arm):result['cores']=False;notes.append('ARM pin '+str(arm))
    other=args.gcn if wii else args.wii
    other_core=link(other,'HEAD','third_party/lle/runtime' if wii else 'external/gc-wii-core')
    own_core=link(engine,pin,paths['gc-wii-core']) if pin else None
    result['common-core']=bool(own_core) and own_core==other_core
    own_ppc=link(engine,pin,paths['powerpc-recomp-core']) if pin else None
    other_ppc=link(other,'HEAD','third_party/lle/recompiler' if wii else 'external/powerpc-recomp-core')
    # GameCube's function generator uses ABI 5; Wii's page generator retains
    # its existing FP guard on an earlier revision. Both must be commits of
    # the canonical shared PowerPC default history, not the same generator ABI.
    result['common-core']=result['common-core'] and bool(own_ppc) and bool(other_ppc) and \
        ancestor(args.powerpc,own_ppc) and ancestor(args.powerpc,other_ppc)
    if own_ppc and other_ppc and own_ppc!=other_ppc:
        notes.append('PowerPC generators differ on shared default history (function/page interfaces)')
    runtime_dsp=link(args.core,own_core,'dsp_lle') if own_core else None
    result['dsp']=bool(runtime_dsp) and ancestor(args.dsp,runtime_dsp)
    result['providers']=True
    for provider in data.get('source_providers',[]):
        repository_name=provider['repository'].removeprefix('https://github.com/').removesuffix('.git')
        source=args.provider_roots.get(repository_name)
        commit=provider.get('revision') or link(title,'HEAD',provider['path'])
        if not source or not commit or not ancestor(source,commit):
            result['providers']=False;notes.append('source provider '+repository_name+' pin '+str(commit))
    if pin:
        source=show(engine,pin,'src/discover.c' if wii else 'src/recompcore/machine.c')
        result['fallback-source']=('WIILLR_PPC_QA_STRICT' in source and 'gcn_interpreter_step' in source) if wii else ('gcn_native_fallback_step' in source and 'cpu_interpreter_instructions' in source)
    else:result['fallback-source']=False
    extra=branches(title);result['branches']=not extra
    if extra:notes.append(str(len(extra))+' refs await exact-list cleanup')
    metadata=github(repository,'');public=not metadata['private']
    if public:
        revision=git(title,'rev-parse','HEAD')
        releases=github(repository,'releases?per_page=100')
        matching=[r for r in releases if r['draft'] and r['target_commitish']==revision]
        result['draft']=len(matching)==1
        if matching:notes.append(matching[0]['html_url'])
    else:result['draft']=True;notes.append('private: source review')
    return repository,result,notes

def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('gcn','wii','core','powerpc','arm','dsp','ui'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--json',type=Path)
    parser.add_argument('titles',type=Path,nargs='+');args=parser.parse_args(argv)
    rows=[]
    args.provider_roots={slug(title):title for title in args.titles}
    for title in args.titles:
        repository,result,notes=check(title,args);rows.append({'repository':repository,'checks':result,'notes':notes})
    columns=['source-default','pin','shared','https','data-only','generated','art','cores','common-core','dsp','providers','fallback-source','branches','draft']
    print('| Title | '+' | '.join(columns)+' | Notes |\n|---|'+'---|'*(len(columns)+1))
    for row in rows:print('| '+row['repository']+' | '+' | '.join('ok' if row['checks'][key] else 'OPEN' for key in columns)+' | '+'; '.join(row['notes'])+' |')
    print('\nStatic census only. Gameplay, forced-miss continuation, archive contents and owner Passes require their recorded evidence.')
    if args.json:args.json.write_text(json.dumps(rows,indent=2)+'\n',encoding='utf-8')
    return 0 if all(all(row['checks'].values()) for row in rows) else 1

if __name__=='__main__':raise SystemExit(main())
