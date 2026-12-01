#!/usr/bin/env python3
"""Convert saved SPE v2 maps without executing or modifying game ROMs/images."""
import argparse,configparser,json,re
from pathlib import Path

def number(s):
    n=float(s)
    if not (n==n and abs(n)<1e10):raise ValueError('Non-finite/out-of-range coordinate')
    return int(n) if n.is_integer() else n

def convert(src):
    ini=configparser.ConfigParser(interpolation=None);ini.read(src,encoding='utf-8')
    pack=ini['pack'];sha=pack['rom_sha256'].lower()
    if not re.fullmatch('[a-f0-9]{64}',sha):raise ValueError('Invalid ROM hash')
    if pack.get('version')!='2' or pack.get('kind')!='zones':raise ValueError('Not a v2 zones pack')
    def bounds(section):return [number(section[k]) for k in ('raw_x_min','raw_y_min','raw_x_max','raw_y_max')]
    result={'version':1,'title':pack.get('title',sha),'rom_sha256':[sha],
      'coordinate_space':'raw-pen-10bit','coverage':{'empty_proven':'no-fixed-zones'}.get(pack.get('coverage'),pack.get('coverage','unknown')),
      'source':'SegaPicoEmu saved v2 page maps (2026-11-10)',
      'book':{'bounds':bounds(ini['book'])},'pages':[]}
    if 'last_page' in ini['book']:result['book']['last_page']=int(ini['book']['last_page'])
    pages={}
    for key in ini:
        if key.startswith('page.'):
            index=int(key[5:]);page=pages.setdefault(index,{'page':index,'rectangles':[]})
            section=ini[key]
            if 'raw_x_min' in section:page['bounds']=bounds(section)
            if 'hardware_page' in section:page['hardware_page']=int(section['hardware_page'])
    zonepath=(src.parent/pack['zone_map']).resolve()
    if zonepath.parent!=src.parent.resolve():raise ValueError('Zone map escapes pack')
    current=None
    for line in zonepath.read_text(encoding='utf-8').splitlines():
        parts=line.split()
        if not parts or parts[0].startswith('#'):continue
        if parts[0]=='SPE_BOOK_ZONES':
            if parts!=['SPE_BOOK_ZONES','2',sha]:raise ValueError('Zone identity mismatch')
        elif parts[0]=='page':current=pages.setdefault(int(parts[1]),{'page':int(parts[1]),'rectangles':[]})
        elif parts[0]=='rect':
            if current is None or len(parts)!=6:raise ValueError('Malformed rectangle')
            current['rectangles'].append({'id':int(parts[5]),'bounds':list(map(number,parts[1:5]))})
        elif parts[0]=='end':current=None
        else:raise ValueError('Unsupported zone line')
    result['pages']=[pages[k] for k in sorted(pages)]
    return result

def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('source',type=Path);ap.add_argument('destination',type=Path)
    args=ap.parse_args();args.destination.mkdir(parents=True,exist_ok=True)
    files=rectangles=0
    for src in sorted(args.source.glob('*/pack.ini')):
        obj=convert(src);title=re.sub(r'[<>:"/\\|?*\x00-\x1f]','_',obj['title']).rstrip(' .')[:130]
        name=title+' - '+obj['rom_sha256'][0][:12]+'.pico-zones.json'
        data=json.dumps(obj,ensure_ascii=False,indent=2)+'\n';out=args.destination/name
        if not out.exists() or out.read_text(encoding='utf-8')!=data:out.write_text(data,encoding='utf-8')
        files+=1;rectangles+=sum(len(p['rectangles']) for p in obj['pages'])
    print(json.dumps({'files':files,'rectangles':rectangles}))
if __name__=='__main__':main()
