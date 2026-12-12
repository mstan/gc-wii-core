# SPDX-License-Identifier: MIT
# Related packaging-tool copy: mstan/x360llr tools/artifact_closure.py.
"""Source and payload rules shared by the GameCube and Wii packagers."""
import codecs,getpass,hashlib,io,re,sqlite3,stat,subprocess,tarfile,tempfile,zipfile
from pathlib import Path,PurePosixPath
PAYLOAD_POLICY_VERSION=4

# Release member classes, not a list of known game-image suffixes. In
# particular, arbitrary .bin/.app files and unknown formats are never payloads.
TEXT={'.json','.ini','.txt','.md','.py','._pth','.csv','.tsv','.xml','.plist','.cmd','.bat','.sh',
      '.rml','.rcss','.css','.html','.svg'}
SOURCE=TEXT|{'.c','.cc','.cpp','.cxx','.h','.hh','.hpp','.hxx','.inc','.cmake',
             '.in','.m','.mm','.s','.asm','.rc','.def','.sh','.bat','.ps1',
             '.yml','.yaml','.toml','.rst','.js','.ts','.patch','.diff'}
IMAGES={'.png':(b'\x89PNG\r\n\x1a\n',),'.jpg':(b'\xff\xd8\xff',),
        '.jpeg':(b'\xff\xd8\xff',),'.gif':(b'GIF87a',b'GIF89a'),
        '.ico':(b'\x00\x00\x01\x00',),'.bmp':(b'BM',),
        '.ttf':(b'\x00\x01\x00\x00',b'ttcf'),'.otf':(b'OTTO',),
        '.woff':(b'wOFF',),'.woff2':(b'wOF2',),'.spv':(b'\x03\x02\x23\x07',b'\x07\x23\x02\x03')}
NATIVE=(b'MZ',b'\x7fELF',b'\xfe\xed\xfa\xce',b'\xce\xfa\xed\xfe',
        b'\xfe\xed\xfa\xcf',b'\xcf\xfa\xed\xfe',b'\xca\xfe\xba\xbe',b'\xbe\xba\xfe\xca',
        b'\xca\xfe\xba\xbf',b'\xbf\xba\xfe\xca')
MACHINE_PATH=re.compile(r'(?<![A-Za-z0-9_])[A-Za-z]:[\\/]|/(?:Users|home)/',re.IGNORECASE)
# Search binary strings, not random glyph/opcode bytes. Include short NUL-
# terminated drive roots and longer embedded, unterminated strings.
BINARY_STRINGS=re.compile(r'[^\x00-\x1f\x7f-\x9f\ufffd]{8,}|[^\x00-\x1f\x7f-\x9f\ufffd]{3,}(?=\x00|$)')
# Aurora's bundled initial pipeline cache (schema 1): render-state rows only.
PIPELINE_CACHE='initial_pipeline_cache.db'
PIPELINE_CACHE_LIMIT=64*1024*1024
PIPELINE_CACHE_OBJECTS={('table','aurora_schema'),('table','pipeline_cache'),
    ('index','sqlite_autoindex_pipeline_cache_1'),('index','pipeline_cache_load_order_idx')}
PIPELINE_CACHE_COLUMNS=(('type','INTEGER'),('hash','INTEGER'),('config_version','INTEGER'),
    ('config_size','INTEGER'),('config','BLOB'),('first_frame_used','INTEGER'))
FORBIDDEN_DIRS={'nand','firmware','private','saves','users','.git','__pycache__'}
FORBIDDEN_NAMES={'config.ini','rom.cfg','boot.cfg','peripherals.cfg','game.log'}

def normalized_path(value):
    return re.sub(r'/+','/',str(value).replace('\\','/')).casefold()

class LocalPaths:
    """Specific packager-machine roots, including escaped slash spellings.

    A user name is private when used as a path component; a name in a licence
    or third-party author credit is not a machine path.
    """
    def __init__(self,roots=(),user_name=None):
        values={normalized_path(root).rstrip('/') for root in roots if root}
        self.roots=tuple(sorted(values,key=len,reverse=True))
        boundary=r'(?=$|[/\s\x00"\'<>;\[\](),])'
        self.patterns=tuple(re.compile(re.escape(root)+boundary) for root in self.roots)
        name=normalized_path(user_name or '').rsplit('/',1)[-1]
        self.user=re.compile('/'+re.escape(name)+boundary) if name else None
        self.overlap=max(4096,4*max((len(root) for root in self.roots),default=0)+8)

    def matches(self,value):
        value=normalized_path(value)
        return any(pattern.search(value) for pattern in self.patterns) or bool(self.user and self.user.search(value))

def local_paths(*,source_roots=(),build_roots=(),home=None,temp_roots=None,user_name=None):
    """The packager supplies all source/build roots; system roots stay local."""
    if home is None:home=Path.home()
    if temp_roots is None:temp_roots=(tempfile.gettempdir(),)
    if user_name is None:user_name=getpass.getuser()
    return LocalPaths((*source_roots,*build_roots,home,*temp_roots),user_name)

def member_path(name):
    path=PurePosixPath(name)
    if not name or '\\' in name or ':' in name or path.is_absolute() or '..' in path.parts or any(ord(c)<32 for c in name):
        raise ValueError('Non-portable release member: '+name)
    if any(part.lower() in FORBIDDEN_DIRS for part in path.parts) or path.name.lower() in FORBIDDEN_NAMES:
        raise ValueError('Forbidden release payload: '+name)
    return path

def member_kind(name,head,scope):
    path=member_path(name);suffix=path.suffix.lower();base=path.name.lower()
    if scope=='python':
        if suffix=='.pyc' and len(head)>=16 and head[2:4]==b'\r\n' and int.from_bytes(head[4:8],'little') in (0,1,3):return 'binary'
        if name in {'email/architecture.rst','lib2to3/Grammar.txt','lib2to3/PatternGrammar.txt',
                    'pydoc_data/_pydoc.css','site-packages/README.txt','ctypes/macholib/fetch_macholib',
                    'ctypes/macholib/fetch_macholib.bat','ctypes/macholib/README.ctypes'}:return 'text'
        if re.fullmatch(r'lib2to3/(?:PatternGrammar|Grammar)[0-9.]+\.final\.[0-9]+\.pickle',name) and head.startswith((b'\x80\x04',b'\x80\x05')):return 'binary'
        raise ValueError('Unexpected bundled Python member: '+name)
    if scope=='release' and path.parts[:2]==('engine','python') and re.fullmatch(r'python[0-9]+\.zip',base):return 'python'
    if scope=='source' or path.parts[0].lower()=='source':
        if base.endswith('.tar.gz'):return 'tar'
        if suffix=='.zip':return 'source'
    notice=not suffix and re.search(r'(^|[-_])(licen[cs]e|copying|notice|authors|readme|third[-_]party)([-_]|$)',base)
    source_scope=scope=='source' or path.parts[0].lower()=='source'
    if suffix in (SOURCE if source_scope else TEXT) or notice or base in {'makefile','cmakelists.txt','copying.lesser','version'}:
        return 'text'
    if path.parts[0]=='bin' and not suffix and head.startswith(b'#!'):return 'text'
    # Shared UI keeps the original image encoding when naming boxart.tga.
    if suffix in IMAGES or suffix=='.tga':
        if any(head.startswith(signatures) for signatures in IMAGES.values()):return 'binary'
    if suffix=='.tga' and len(head)>=18 and head[1] in (0,1) and head[2] in (1,2,3,9,10,11) and head[16] in (8,15,16,24,32) and int.from_bytes(head[12:14],'little') and int.from_bytes(head[14:16],'little'):return 'binary'
    if scope=='release' and base==PIPELINE_CACHE and head.startswith(b'SQLite format 3\x00'):return 'pipeline-cache'
    native_name=suffix in {'.exe','.dll','.pyd','.dylib'} or bool(re.search(r'\.so(?:\.[0-9]+)*$',base)) or not suffix
    if scope=='release' and native_name and head.startswith(NATIVE):return 'binary'
    raise ValueError('Unapproved release member type: '+name)

def scan(stream,label,kind,paths,*,own_text=False):
    """Scan every member, including native code and archive contents, bounded
    to one chunk. UTF-16 strings cover Windows executable/debug paths too.
    """
    digest=hashlib.sha256();tail=b'';decoder=None
    if kind=='text':
        prefix=stream.read(4);stream.seek(0)
        encoding='utf-16' if prefix.startswith((codecs.BOM_UTF16_LE,codecs.BOM_UTF16_BE)) else 'utf-8-sig'
        decoder=codecs.getincrementaldecoder(encoding)()
    while chunk:=stream.read(1024*1024):
        digest.update(chunk);data=tail+chunk
        # Compressed bytes are not path strings. Inspect each decompressed
        # archive member below; scanning the compressed stream creates random
        # byte matches and misses the actual contained paths.
        if kind in {'python','source','tar'}:continue
        views=(data.decode('utf-8',errors='replace'),*(data[offset:].decode(encoding,errors='replace')
            for encoding in ('utf-16-le','utf-16-be') for offset in (0,1)))
        if any(paths.matches(value) or (own_text and MACHINE_PATH.search(value.replace('\\/','/'))) for value in views):
            raise ValueError('Machine path in release member: '+label)
        if decoder:
            try:
                if '\x00' in decoder.decode(chunk):raise ValueError('Binary data in text release member: '+label)
            except UnicodeError as error:raise ValueError('Invalid text release member: '+label) from error
        tail=data[-paths.overlap:]
    if decoder:
        try:decoder.decode(b'',final=True)
        except UnicodeError as error:raise ValueError('Invalid text release member: '+label) from error
    return digest.hexdigest()

def check_pipeline_cache(stream,label):
    """Admit only Aurora's schema-1 tables and their fixed-size rows."""
    stream.seek(0);data=stream.read(PIPELINE_CACHE_LIMIT+1)
    if len(data)>PIPELINE_CACHE_LIMIT:raise ValueError('Pipeline cache is too large: '+label)
    def facts(db):
        objects={(kind,name) for kind,name in db.execute("SELECT type,name FROM sqlite_master")}
        columns=tuple((row[1],row[2].upper()) for row in db.execute('PRAGMA table_info(pipeline_cache)'))
        schema=[row[0] for row in db.execute('SELECT value FROM aurora_schema')]
        sizes=db.execute('SELECT COUNT(*) FROM pipeline_cache WHERE typeof(config)!=\'blob\' OR '
                         'length(config)!=config_size').fetchone()[0]
        return objects,columns,schema,sizes
    try:
        if hasattr(sqlite3.Connection,'deserialize'):
            db=sqlite3.connect(':memory:')
            try:
                db.deserialize(data);objects,columns,schema,sizes=facts(db)
            finally:db.close()
        else:
            # Python 3.10 lacks Connection.deserialize: inspect a private,
            # immutable copy of the same bytes instead.
            with tempfile.TemporaryDirectory(prefix='pipeline-cache-') as directory:
                copy=Path(directory)/'member.db';copy.write_bytes(data)
                db=sqlite3.connect(copy.resolve().as_uri()+'?mode=ro&immutable=1',uri=True)
                try:objects,columns,schema,sizes=facts(db)
                finally:db.close()
    except (sqlite3.Error,ValueError) as error:
        raise ValueError('Invalid pipeline cache: '+label) from error
    if objects!=PIPELINE_CACHE_OBJECTS or columns!=PIPELINE_CACHE_COLUMNS or schema!=[1] or sizes:
        raise ValueError('Pipeline cache holds other data: '+label)

def inspect_member(stream,name,scope='release',depth=0,label=None,*,path_policy=None):
    if depth>4:raise ValueError('Release archive nesting is too deep: '+name)
    label=label or name;head=stream.read(32);stream.seek(0)
    paths=path_policy or local_paths()
    path=PurePosixPath(name)
    own_text=scope=='release' and path.parts[:2]!=('engine','python') and path.parts[0].lower() not in {'source','licenses'}
    kind=member_kind(name,head,scope);digest=scan(stream,label,kind,paths,own_text=own_text and kind=='text')
    if kind=='pipeline-cache':check_pipeline_cache(stream,label)
    if kind in {'python','source','tar'}:
        stream.seek(0);seen=set()
        if kind=='tar':
            with tarfile.open(fileobj=stream,mode='r:gz') as archive:
                for item in archive:
                    member_path(item.name)
                    if item.name in seen:raise ValueError('Duplicate source archive member: '+label)
                    seen.add(item.name)
                    if item.isdir():continue
                    if not item.isfile():raise ValueError('Linked/special source archive member: '+label+'!'+item.name)
                    with archive.extractfile(item) as child:inspect_member(child,item.name,'source',depth+1,label+'!'+item.name,path_policy=paths)
        else:
            with zipfile.ZipFile(stream) as archive:
                scan(io.BytesIO(archive.comment),label+' comment','binary',paths)
                for item in archive.infolist():
                    member_path(item.filename)
                    if item.filename in seen:raise ValueError('Duplicate embedded archive member: '+label)
                    seen.add(item.filename)
                    mode=stat.S_IFMT(item.external_attr>>16)
                    if mode not in (0,stat.S_IFREG,stat.S_IFDIR) or item.flag_bits&1:
                        raise ValueError('Linked/encrypted embedded archive member: '+label+'!'+item.filename)
                    scan(io.BytesIO(item.comment),label+'!'+item.filename+' comment','binary',paths)
                    if item.is_dir():continue
                    with archive.open(item) as child:inspect_member(child,item.filename,kind,depth+1,label+'!'+item.filename,path_policy=paths)
    return digest

def source_identity(root,*,detached=False,purpose='release'):
    """Identify exact clean review sources; releases keep default-history policy."""
    if purpose not in ('release','review'):raise ValueError('Unknown packaging purpose')
    root=Path(root).resolve()
    def git(*args):return subprocess.check_output(['git','-C',str(root),*args],text=True).strip()
    if git('status','--porcelain','--untracked-files=all'):raise ValueError('Package source tree is dirty: '+str(root))
    remote=git('ls-remote','--symref','origin','HEAD').splitlines()
    reference=next((line.split()[1] for line in remote if line.startswith('ref: ')),None)
    default_revision=next((line.split()[0] for line in remote if line.endswith('\tHEAD') and not line.startswith('ref: ')),None)
    if not reference or not default_revision:raise ValueError('Cannot establish the remote default branch')
    branch=git('rev-parse','--abbrev-ref','HEAD');revision=git('rev-parse','HEAD')
    on_default=subprocess.run(['git','-C',str(root),'merge-base','--is-ancestor',revision,default_revision],
        stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL).returncode==0
    if purpose=='release':
        if branch!=reference.removeprefix('refs/heads/') and not(detached and branch=='HEAD'):
            raise ValueError('Release source must use its default branch: '+str(root))
        if not on_default:raise ValueError('Release source is not on current default history; fetch its default branch: '+str(root))
    return {'commit':revision,'tree':git('rev-parse','HEAD^{tree}'),'branch':branch,
            'default_branch':reference.removeprefix('refs/heads/'),'default_revision':default_revision,
            'on_default_history':on_default,'purpose':purpose,'publishable':purpose=='release'}

def default_source(root,*,detached=False):
    return source_identity(root,detached=detached)['commit']


def payload(root,*,path_policy=None):
    root=Path(root);result={};paths=path_policy or local_paths()
    if root.is_symlink() or (hasattr(root,'is_junction') and root.is_junction()):raise ValueError('Linked release root: '+str(root))
    for path in root.rglob('*'):
        if path.is_symlink() or (hasattr(path,'is_junction') and path.is_junction()):raise ValueError('Linked release member: '+str(path))
        if not path.is_file():continue
        relative=path.relative_to(root);name=relative.as_posix()
        with path.open('rb') as stream:result[name]=inspect_member(stream,name,path_policy=paths)
    if not result:raise ValueError('Empty release payload')
    return result

def verify_zip(archive,root,expected,*,path_policy=None):
    prefix=Path(root).name+'/'
    with zipfile.ZipFile(archive) as package:
        if len(package.namelist())!=len(expected) or set(package.namelist())!={prefix+n for n in expected}:raise ValueError('ZIP member set differs')
        for name,digest in expected.items():
            actual=hashlib.sha256()
            with package.open(prefix+name) as stream:
                while chunk:=stream.read(1024*1024):actual.update(chunk)
            if actual.hexdigest()!=digest:raise ValueError('ZIP content differs: '+name)
    if payload(root,path_policy=path_policy)!=expected:raise ValueError('Release payload changed during packaging')
