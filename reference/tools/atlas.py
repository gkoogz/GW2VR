"""Derive a searchable symbol and dependency concordance. Never infer build membership from syntax."""
from __future__ import annotations
import ast
from collections import Counter, defaultdict
from dataclasses import dataclass
from functools import lru_cache
from pathlib import PurePosixPath
import posixpath
import re
from corpus import PINS, source, texts, tree, sha, jstr, link

CPP = {'.cpp','.h','.inl','.c','.hpp','.cc','.hxx'}
INTERFACE = {'NAT','OS','IO','OXR'}
ENVELOPE = {'ENV'}
SUPPORT = {'LAB','EXP','FAULT','NEXT','CASE','FAST'}
def layer(vol):
    if vol in INTERFACE:return 'endpoint'
    if vol in ENVELOPE:return 'environment'
    if vol in SUPPORT:return 'evidence'
    return 'delivery'
def side(vol):return 'outside' if vol in INTERFACE|ENVELOPE else 'inside'

def is_code(path):
    suffix=PurePosixPath(path).suffix.lower()
    return suffix in CPP|{'.py','.hlsl','.hlsli','.asm','.ps1','.js','.mjs','.cjs','.ts','.cxx','.cmake'} or path.endswith('CMakeLists.txt')

@lru_cache(None)
def cpp_engine():
    import tree_sitter as ts, tree_sitter_cpp
    return ts.Parser(ts.Language(tree_sitter_cpp.language()))

def cpp_nodes(data):
    root=cpp_engine().parse(data).root_node
    def value(node):
        return data[node.start_byte:node.end_byte].decode('utf-8','replace') if node is not None else ''
    def walk(node,parent):
        k=node.type
        scope=parent
        if k in ('namespace_definition','class_specifier','struct_specifier','union_specifier','enum_specifier'):
            name=value(node.child_by_field_name('name'))
            if name:
                scope=parent+[name]
                if k!='namespace_definition':
                    yield ('type','::'.join(scope),node.start_point.row+1,node.end_point.row+1)
        if k=='function_definition':
            n=node.child_by_field_name('declarator')
            while n and n.type in ('function_declarator','reference_declarator','pointer_declarator',
                                     'attributed_declarator','parenthesized_declarator'):
                n=n.child_by_field_name('declarator') or (n.named_children or [None])[0]
            name=value(n)
            if name and len(name)<150 and not any(x in name for x in ('\n','(',')','{',';')):
                yield ('function','::'.join(parent+[name]),node.start_point.row+1,node.end_point.row+1)
            return
        if k in ('raw_string_literal','string_literal','comment','compound_statement','declaration'):return
        for c in node.named_children:
            if c.named_child_count:yield from walk(c,scope)
    yield from walk(root,[])

def py_nodes(data):
    def walk(node,parent):
        for c in getattr(node,'body',[]):
            if isinstance(c,(ast.FunctionDef,ast.AsyncFunctionDef,ast.ClassDef)):
                path=parent+[c.name]
                yield ('type' if isinstance(c,ast.ClassDef) else 'function','.'.join(path),c.lineno,c.end_lineno)
                yield from walk(c,path)
    try: mod=ast.parse(data)
    except (SyntaxError,ValueError):return
    yield from walk(mod,[])

SHADER=re.compile(r'^\s*(?:precise\s+|static\s+|inline\s+)*(?:void|(?:float|bool|half|int|uint)(?:[1-4](?:x[1-4])?)?)\s+([A-Za-z_]\w*)\s*\([^;]*$')
def extra_nodes(path,seq):
    suffix=PurePosixPath(path).suffix.lower()
    raw=suffix in ('.hlsl','.hlsli')
    delim=None
    for i,s in enumerate(seq,1):
        if suffix in CPP:
            if delim is None and (opening:=re.search('R"([a-zA-Z_0-9]*)\\(',s)):
                delim=')'+opening[1]+'"'
                s=s[opening.end():]
            raw=delim is not None
        if raw and (m:=SHADER.match(s)):yield ('shader?',m[1],i,i)
        if delim and delim in s:delim=None
        if suffix in CPP|{'.hlsl','.hlsli'} and (m:=re.match(r'\s*#\s*define\s+(\w+)',s)):
            yield ('macro',m[1],i,i)
        if path.endswith('CMakeLists.txt') and (m:=re.search(r'(?i)^\s*(add_library|add_executable|function|add_test)\s*\(\s*(?:NAME\s+)?([\w.$\-{}]+)',s)):
            yield ('cmake',m[2],i,i)
        if path.endswith('.md') and (m:=re.match(r'^#{1,4} +(.+?)\s*$',s)):
            yield ('heading',m[1][:120],i,i)
        if path.endswith('.ps1') and (m:=re.match(r'(?i)^\s*function\s+([\w-]+)',s)):
            yield ('function?',m[1],i,i)

@lru_cache(None)
def symbols(pin,path):
    suffix=PurePosixPath(path).suffix.lower()
    data=texts(pin)[path]
    out=list(extra_nodes(path,source(pin,path)))
    if suffix in CPP:out.extend(cpp_nodes(data))
    if suffix=='.py':out.extend(py_nodes(data))
    return sorted(set(out),key=lambda x:(x[2],x[3],x[1]))

def includes(path,seq,paths):
    for i,s in enumerate(seq,1):
        m=re.match(r'^\s*#\s*include\s*([<"])([^">\s]+)[>"]',s)
        if not m:continue
        name=m[2].replace('\\','/')
        roots=[posixpath.dirname(path),'src','tests','tools','installer','.']
        candidates=list(dict.fromkeys(norm for root in roots if (norm:=posixpath.normpath(posixpath.join(root,name))) in paths))
        if len(candidates)==1 and m[1]=='"':
            yield i,name,candidates[0]
        else:
            yield i,name,''

def map_player():
    files=[]
    for path,data in sorted(texts('P').items()):
        if path.startswith('third_party/') or not (is_code(path) or path.endswith('.md')):continue
        seq=source('P',path)
        files.append(dict(path=path,blob=tree('P')[path],lines=len(seq),length=len(data),
                   symbols=symbols('P',path),includes=list(includes(path,seq,tree('P')))))
    return files

def annotate(ref):
    if 'spans' not in ref:return
    pin,path=ref['pin'],ref['path']
    seq=source(pin,path)
    hits=symbols(pin,path)
    tags=[]
    for sp in ref['spans']:
        a,b=sp['first'],sp['last']
        # Include the tightest enclosing subroutine and definitions starting here.
        contained=[h for h in hits if a<=h[2]<=b]
        outer=sorted((h for h in hits if h[2]<a<=h[3]),key=lambda h:-h[2])
        order=outer[:1]+contained+outer[1:]
        if order and 'third_party/' not in path:
            sp['symbols']=list(dict.fromkeys(t[1] for t in order))[:12]
            tags.extend(sp['symbols'])
        else:sp['symbols']=[]
        # One short, exact local locator per interval, with an exact line.
        # Third-party text and data remain by reference.
        if path.startswith('third_party/') or not is_code(path):continue
        choices=[]
        defs={h[2] for h in contained}
        for i in range(a,b+1):
            s=seq[i-1].strip()
            if (len(s)<8 or len(s)>148 or s.startswith(('//','/*','*','"""','R"','#include','#pragma','}')) or
                re.search(r'(?i)(?:[a-z]:[\\/]|@[^ ]+\.\w+|https?://|[a-z]+token\s*=\s*"|password|\.pem|"[0-9a-f]{50,}")',s)):continue
            score=int(i in defs)*6+int('(' in s and ')' in s)*2+int('=' in s)+int(24<=len(s)<=96)
            choices.append((-score,i,s))
        if choices:
            _,i,s=min(choices)
            sp.update(at=i,sample=s)
    ref['symbols']=list(dict.fromkeys(tags))

def anatomy(doc):
    for p in doc['pages'].values():
        v=p['volume']
        p['side']=side(v)
        p['layer']=layer(v)
        for ref in p['anchors'].values():annotate(ref)
        for c in p['claims']:
            c['topic']=p['id']
    return doc
